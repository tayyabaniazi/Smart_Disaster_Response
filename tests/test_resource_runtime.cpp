// Tests for the Module 3 OS runtime. Run from the project root after
// `make allocation_worker resource_manager` (make test does this).
#include "common/communication/fifo_io.h"
#include "common/communication/fifo_protocol.h"
#include "resources/allocation_protocol.h"
#include "resources/experiment.h"
#include "resources/manager_link.h"
#include "resources/resource_runtime.h"
#include "resources/resource_signals.h"
#include "resources/worker_runner.h"
#include <cassert>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <iostream>
#include <poll.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

using namespace relief;

namespace {
const char *kDispatch = "/tmp/test_resource_dispatch_fifo";
const char *kStatus = "/tmp/test_resource_status_fifo";

RuntimeConfig testConfig(bool listen = false) {
    RuntimeConfig c;
    c.dispatchFifo = kDispatch;
    c.statusFifo = kStatus;
    c.listenForDispatches = listen;
    c.inventoryScanMs = 100;
    return c;
}

AllocationRequest request(int id, const std::string &severity, const std::string &needs, const std::string &max = "") {
    AllocationRequest r;
    std::string err;
    r.incidentId = id;
    r.severity = severity;
    assert(parseResourceNeeds(needs, r.needs, err));
    assert(parseResourceNeeds(max.empty() ? needs : max, r.maximum, err));
    return r;
}

int available(const ResourceRuntime &rt, const std::string &name) {
    for (auto &s : rt.stock())
        if (s.name == name) return s.available;
    return -1;
}

// Latest outcome for an incident, returned by value (the list is a copy).
AllocationOutcome outcomeFor(const ResourceRuntime &rt, int incident) {
    AllocationOutcome last;
    for (auto &o : rt.outcomes())
        if (o.incidentId == incident) last = o;
    return last;
}

bool exists(const char *path) {
    struct stat st {};
    return ::lstat(path, &st) == 0;
}

template <class F> bool eventually(F condition, int ms = 3000) {
    for (int waited = 0; waited < ms; waited += 20) {
        if (condition()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return condition();
}

void pass(const char *name) { std::cout << "PASS " << name << std::endl; }

void testProtocol() {
    DispatchNeedsMessage d{42, 7, "Critical", "G|9", {{"water", 40}, {"food", 20}}, {{"water", 80}}};
    std::string line = serializeDispatchNeeds(d), err;
    DispatchNeedsMessage back;
    assert(parseDispatchNeeds(line, back, err));
    assert(back.incidentId == 42 && back.teamId == 7 && back.location == "G 9");
    assert(unitsOf(back.needs, "food") == 20 && unitsOf(back.maximum, "water") == 80);
    assert(unitsOf(back.maximum, "food") == 20);  // maximum is never below needs
    assert(!parseDispatchNeeds("INCIDENT:5|NEEDS:water=abc", back, err));
    assert(!parseDispatchNeeds("TEAM:5|NEEDS:water=1", back, err));

    ResourceStatusMessage s{42, "ALLOCATED", "S1", "water 40"}, sb;
    assert(parseResourceStatus(serializeResourceStatus(s), sb, err));
    assert(sb.incidentId == 42 && sb.status == "ALLOCATED" && sb.shelter == "S1" && sb.detail == "water 40");

    AllocationJob job{{{1, 1}, {{3, 2}, {2, 2}}, {{2, 1}, {0, 1}}, {}}, 1, {1, 0}}, decoded;
    assert(decodeJob(encodeJob(job), decoded, err));
    assert(decoded.state.maximum == job.state.maximum && decoded.client == 1 && decoded.request == job.request);
    pass("FIFO and worker message formats round-trip");
}

void testWorker() {
    // README example: B's request is unsafe, A's is safe.
    AllocationJob job{{{1, 1}, {{3, 2}, {2, 2}}, {{2, 1}, {0, 1}}, {}}, 1, {1, 0}};
    WorkerRun run = runAllocationWorker(encodeJob(job));
    WorkerVerdict v;
    assert(run.ok() && run.pid > 0 && run.pid != getpid());
    assert(parseVerdict(run.output, v) && v.parsed && !v.safe);
    job.client = 0;
    job.request = {1, 1};
    run = runAllocationWorker(encodeJob(job));
    assert(run.ok() && parseVerdict(run.output, v) && v.safe && v.sequence == "0,1");
    pass("worker: fork + exec + pipe + waitpid, Banker verdicts");

    ::setenv("RESOURCE_WORKER_DELAY_MS", "3000", 1);
    run = runAllocationWorker(encodeJob(job), [](pid_t pid) { ::kill(pid, SIGKILL); });
    ::unsetenv("RESOURCE_WORKER_DELAY_MS");
    assert(!run.ok() && run.termSignal == SIGKILL);
    assert(::kill(run.pid, 0) == -1 && errno == ESRCH);  // reaped: no zombie left
    pass("worker killed with kill -9: reaped, error reported, no zombie");
}

void testOverStock() {
    ResourceRuntime rt(testConfig());
    rt.addStock({"water", 10, 0, true});
    std::string err;
    assert(rt.start(err));
    int before = lowStockSignalCount();
    rt.submit(request(1, "High", "water=25"));
    assert(rt.waitIdle(5000));
    auto o = outcomeFor(rt, 1);
    assert(o.status == "UNAVAILABLE" && o.workerPid == 0);
    assert(available(rt, "water") == 10);
    assert(eventually([&] { return lowStockSignalCount() > before; }));
    rt.stop();
    assert(!exists(kStatus));
    pass("spec: request more than in stock -> denied, stock unchanged, SIGUSR1 raised");
}

void testConcurrency() {
    ::setenv("RESOURCE_WORKER_DELAY_MS", "150", 1);
    ResourceRuntime rt(testConfig());
    rt.addStock({"water", 10, 0, false});
    std::string err;
    assert(rt.start(err));
    for (int id = 1; id <= 8; ++id) rt.submit(request(id, "Medium", "water=2"));
    assert(rt.waitIdle(10000));
    ::unsetenv("RESOURCE_WORKER_DELAY_MS");
    int granted = 0;
    for (auto &o : rt.outcomes()) granted += o.status == "ALLOCATED";
    auto t = rt.telemetry();
    assert(granted == 5 && available(rt, "water") == 0);
    assert(t.maxConcurrentWorkers == 3);  // 4 threads, 3 semaphore slots
    bool explicitSched = false;
    for (auto &th : t.threads)
        if (th.role.rfind("allocation-update", 0) == 0)
            explicitSched = th.policy.find("SCHED_BATCH") != std::string::npos ||
                            th.policy.find("SCHED_RR") != std::string::npos;
    assert(explicitSched);
    rt.stop();
    pass("8 requests for 10 units: exactly 5 granted, stock 0, at most 3 workers at once");
    pass("allocation threads run with a non-default scheduling policy");
}

void testBanker() {
    ResourceRuntime rt(testConfig());
    rt.addStock({"blankets", 80, 0, false});
    std::string err;
    assert(rt.start(err));
    rt.submit(request(1, "Medium", "blankets=30", "blankets=80"));
    assert(rt.waitIdle(5000));
    rt.submit(request(2, "Medium", "blankets=30", "blankets=80"));
    assert(rt.waitIdle(5000));
    assert(outcomeFor(rt, 2).status == "DEFERRED");
    assert(available(rt, "blankets") == 50);  // the tentative reservation was returned
    assert(rt.release(1) && available(rt, "blankets") == 80);
    rt.submit(request(2, "Medium", "blankets=30", "blankets=80"));
    assert(rt.waitIdle(5000));
    assert(outcomeFor(rt, 2).status == "ALLOCATED");
    rt.stop();
    pass("Banker: unsafe grant deferred and rolled back, granted after a release");
}

void testFifos() {
    ResourceRuntime rt(testConfig(true));
    rt.addStock({"water", 100, 0, true});
    std::string err;
    assert(rt.start(err));
    int reader = ::open(kStatus, O_RDONLY | O_NONBLOCK);  // play the Incident Manager
    assert(reader != -1);
    std::string line = serializeDispatchNeeds({301, 4, "High", "Sector 5", {{"water", 20}}, {}});
    assert(eventually([&] { return writeFifoLine(kDispatch, line, err); }));  // play Fleet
    std::string buffer, got;
    assert(eventually([&] {
        std::vector<std::string> lines;
        readFifoLines(reader, buffer, lines);
        for (auto &l : lines)
            if (l.find("INCIDENT:301|STATUS:ALLOCATED") == 0) got = l;
        return !got.empty();
    }));
    ::close(reader);
    assert(available(rt, "water") == 80 && rt.telemetry().fifoReceived == 1);
    rt.stop();
    assert(!exists(kDispatch) && !exists(kStatus));
    pass("FIFO round trip: Fleet line in, Incident status line out, FIFOs removed");
}

void testEmergency() {
    ResourceRuntime rt(testConfig());
    rt.addStock({"food", 100, 0, true});
    std::string err;
    assert(rt.start(err));
    ::kill(getpid(), SIGUSR2);  // what killpg() delivers to every module
    assert(eventually([&] { return rt.telemetry().emergency; }));
    rt.submit(request(1, "Medium", "food=80"));  // 30 of 100 reserved -> only 70 usable
    assert(rt.waitIdle(5000));
    assert(outcomeFor(rt, 1).status == "UNAVAILABLE");
    rt.submit(request(2, "Critical", "food=80"));
    assert(rt.waitIdle(5000));
    assert(outcomeFor(rt, 2).status == "ALLOCATED" && available(rt, "food") == 20);
    rt.stop();
    pass("emergency (SIGUSR2): essentials reserved, only Critical may use them");
}

void testSigintShutdown() {
    int control[2];
    assert(::pipe(control) == 0);
    pid_t pid = ::fork();
    if (pid == 0) {
        ::dup2(control[0], STDIN_FILENO);
        ::close(control[0]);
        ::close(control[1]);
        int devnull = ::open("/dev/null", O_WRONLY);
        ::dup2(devnull, STDOUT_FILENO);
        ::setenv("RESOURCE_WORKER_DELAY_MS", "5000", 1);  // keep a worker busy
        ::execl("./resource_manager", "resource_manager", "--machine", "--dispatch-fifo", kDispatch,
                "--status-fifo", kStatus, static_cast<char *>(nullptr));
        ::_exit(127);
    }
    ::close(control[0]);
    std::string commands = "STOCK water 50 0 1\nREQUEST 9 High water=5\n";
    assert(::write(control[1], commands.data(), commands.size()) == ssize_t(commands.size()));
    assert(eventually([] { return exists(kDispatch); }));
    std::this_thread::sleep_for(std::chrono::milliseconds(500));  // worker is now running
    auto start = std::chrono::steady_clock::now();
    ::kill(pid, SIGINT);  // Ctrl+C during an allocation
    int status = 0;
    assert(::waitpid(pid, &status, 0) == pid);
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
    ::close(control[1]);
    assert(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    assert(ms < 3000);  // did not wait for the 5 s worker
    assert(!exists(kDispatch) && !exists(kStatus));
    pass("spec: Ctrl+C during an allocation -> worker stopped and reaped, FIFOs removed, exit 0");
}
bool waitEvent(ResourceManagerProcess &rm, const std::string &kind, const std::string &needle) {
    return eventually([&] {
        for (auto &e : rm.readEvents())
            if (e.kind == kind && e.text.find(needle) != std::string::npos) return true;
        return false;
    }, 5000);
}

// The GUI's handle: fork + exec in a new process group, control/status pipes,
// killpg emergency, crash detection, clean stop.
void testManagerProcess() {
    ResourceManagerProcess rm;
    rm.setFifoPaths({kDispatch, kStatus});
    std::string err;
    assert(rm.start("./resource_manager", {"--machine", "--dispatch-fifo", kDispatch, "--status-fifo", kStatus}, err));
    assert(rm.running() && rm.processGroup() == rm.pid() && getpgid(rm.pid()) == rm.pid());
    assert(getpgid(rm.pid()) != getpgrp());  // its own module group, not ours
    assert(rm.send("STOCK water 100 10 1") && rm.send("REQUEST 5 High water=20"));
    assert(waitEvent(rm, "ALLOCATED", "incident 5: water 20"));
    pass("GUI link: fork + exec into a new process group, commands in, events out");

    assert(rm.activateEmergency());  // killpg(group, SIGUSR2)
    assert(waitEvent(rm, "EMERGENCY", "mode ON"));
    assert(rm.send("REQUEST 6 Medium water=70"));  // 80 free, 24 reserved -> refused
    assert(waitEvent(rm, "UNAVAILABLE", "reserved for Critical"));
    pass("Coordinated Emergency Mode: killpg(SIGUSR2) reaches the module process");

    ::kill(rm.pid(), SIGKILL);  // spec: kill one module during emergency mode
    assert(eventually([&] { return rm.checkExited(); }));
    assert(!rm.running() && rm.exitDescription().find("signal 9") != std::string::npos);
    assert(!exists(kDispatch) && !exists(kStatus));
    pass("module killed with kill -9: detected, reaped, its FIFOs removed");

    assert(rm.start("./resource_manager", {"--machine", "--dispatch-fifo", kDispatch, "--status-fifo", kStatus}, err));
    assert(waitEvent(rm, "START", "allocation threads"));
    rm.stop();
    assert(!rm.running() && rm.exitDescription() == "exited with code 0");
    assert(!exists(kDispatch) && !exists(kStatus));
    pass("GUI stop: QUIT -> exit 0, FIFOs removed");
}

void testExperiment() {
    auto rows = runAllocationExperiment({10, 40}, 1, true);
    assert(rows.size() == 2 && rows[0].requests == 10 && rows[1].requests == 40);
    for (auto &r : rows) assert(r.bankerMs > 0 && r.graphMs > 0 && r.runtimeMs > 0);
    assert(rows[1].bankerMs > rows[0].bankerMs);  // more requests take longer
    std::string err, path = "/tmp/test_resource_experiment.csv";
    std::vector<ExperimentRow> back;
    assert(writeExperimentCsv(path, rows, err) && readExperimentCsv(path, back, err) && back.size() == 2);
    ::unlink(path.c_str());
    pass("M6 experiment: Banker, graph and runtime timings for each request count");
}
} // namespace

int main() {
    setAllocationWorkerPath("./allocation_worker");
    ::unlink(kDispatch);
    ::unlink(kStatus);
    testProtocol();
    testWorker();
    testOverStock();
    testConcurrency();
    testBanker();
    testFifos();
    testEmergency();
    testSigintShutdown();
    testManagerProcess();
    testExperiment();
    std::cout << "All resource runtime tests passed." << std::endl;
    return 0;
}
