#include "../common/communication/fifo_protocol.h"
#include "../common/logging/event_logger.h"
#include "../incident/fifo_manager.h"
#include "../incident/incident.h"
#include "../incident/incident_manager.h"
#include "../incident/process_manager.h"
#include "../incident/scheduler.h"
#include "../incident/signal_manager.h"
#include "../incident/thread_manager.h"

#include <atomic>
#include <cassert>
#include <csignal>
#include <cstdio>
#include <fcntl.h>
#include <iostream>
#include <string>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

#define CHECK(cond, msg)                                                                  \
    do {                                                                                  \
        if (!(cond)) {                                                                    \
            std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << " -> " << (msg)      \
                      << "\n";                                                            \
            return 1;                                                                     \
        }                                                                                 \
    } while (0)

int testIncidentValidationAndPersistence() {
    const std::string tmpFile = "tests/tmp_incidents.txt";
    std::remove(tmpFile.c_str());

    setIncidentsDataFile(tmpFile);
    clearIncidentsInMemory();

    std::string err;
    CHECK(!validateIncidentInput("", "Islamabad", "Desc", 1, err), "Empty type should fail");
    CHECK(!validateIncidentInput("Fire", "", "Desc", 1, err), "Empty location should fail");
    CHECK(!validateIncidentInput("Fire", "Lahore", "", 1, err), "Empty description should fail");
    CHECK(!validateIncidentInput("Fire", "Lahore", "Desc", 9, err), "Out-of-range priority should fail");

    Incident i1;
    i1.type = "Fire";
    i1.location = "Sector F-10";
    i1.description = "Commercial plaza fire";
    i1.priority = HIGH;
    int id1 = 0;
    CHECK(addIncidentRecord(i1, &id1), "Add valid incident 1");
    CHECK(id1 == 1, "First ID should be 1");

    Incident i2;
    i2.type = "Earthquake";
    i2.location = "Rawalpindi";
    i2.description = "Structural collapse";
    i2.priority = CRITICAL;
    int id2 = 0;
    CHECK(addIncidentRecord(i2, &id2), "Add valid incident 2");
    CHECK(id2 == 2, "Second ID should be 2");

    std::string compErr;
    CHECK(!completeIncidentById(id2, &compErr), "Pending incident cannot be completed directly");
    CHECK(updateIncidentStatusById(id2, IN_PROGRESS), "Move incident 2 to In Progress");
    CHECK(completeIncidentById(id2, &compErr), "In Progress incident can be completed");

    Incident fetched;
    CHECK(getIncidentById(id2, fetched), "Fetch incident 2");
    CHECK(fetched.status == RESOLVED, "Incident 2 status should be RESOLVED");

    // Reload from disk and verify persistence
    clearIncidentsInMemory();
    CHECK(getIncidentCount() == 0, "Cleared in-memory list");
    loadIncidents();
    CHECK(getIncidentCount() == 2, "Reloaded 2 incidents from disk");
    CHECK(getIncidentById(id2, fetched) && fetched.status == RESOLVED, "Persisted status preserved");

    std::remove(tmpFile.c_str());
    std::cout << "[PASS] Incident validation, completion & persistence\n";
    return 0;
}

int testFCFSPriorityAndExperiments() {
    const std::string tmpFile = "tests/tmp_sched_incidents.txt";
    std::remove(tmpFile.c_str());
    setIncidentsDataFile(tmpFile);
    clearIncidentsInMemory();

    Incident a, b, c;
    a.type = "Minor Flood"; a.location = "Zone A"; a.description = "Drain blocked"; a.priority = LOW;
    b.type = "Fire"; b.location = "Zone B"; b.description = "Factory fire"; b.priority = CRITICAL;
    c.type = "Accident"; c.location = "Zone C"; c.description = "Highway collision"; c.priority = HIGH;

    CHECK(addIncidentRecord(a), "Add a");
    CHECK(addIncidentRecord(b), "Add b");
    CHECK(addIncidentRecord(c), "Add c");

    std::string reason;
    Incident chosen;
    CHECK(processNextPriority(chosen, &reason), "Priority picks first pending");
    CHECK(chosen.id == 2 && chosen.priority == CRITICAL, "Priority must select Critical incident #2 first");

    CHECK(processNextFCFS(chosen, &reason), "FCFS picks earliest remaining pending");
    CHECK(chosen.id == 1 && chosen.priority == LOW, "FCFS must select earliest arrival incident #1");

    auto workload = generateExperimentWorkload(8, 123);
    auto fcfsRes = simulateFCFSSchedule(workload);
    auto prioRes = simulatePrioritySchedule(workload);
    auto rrRes = simulateRoundRobinSchedule(workload, 4);
    auto sjfRes = simulateSJFSchedule(workload);

    CHECK(fcfsRes.steps.size() == 8, "FCFS scheduled all 8");
    CHECK(prioRes.steps.size() == 8, "Priority scheduled all 8");
    CHECK(rrRes.steps.size() == 8, "RR scheduled all 8");
    CHECK(sjfRes.steps.size() == 8, "SJF scheduled all 8");
    CHECK(sjfRes.averageWaitingTime <= fcfsRes.averageWaitingTime + 0.001,
          "SJF average waiting time should be <= FCFS for same batch");

    auto report = runSchedulingComparisonExperiment({5, 10, 20}, 4);
    CHECK(report.points.size() == 3, "Experiment generated 3 data points");
    CHECK(!report.bestAlgorithm.empty() && !report.analysisExplanation.empty(),
          "Experiment includes best algorithm & explanation");

    std::remove(tmpFile.c_str());
    std::cout << "[PASS] FCFS, Priority & X-vs-Y Scheduling Experiments\n";
    return 0;
}

int testProcessManagementAndPipe() {
    Incident inc;
    inc.id = 42;
    inc.type = "Fire";
    inc.location = "Islamabad";
    inc.priority = CRITICAL;

    auto okRes = runIncidentWorkerDetailed(inc);
    CHECK(okRes.success, ("Worker should succeed: " + okRes.errorMessage).c_str());
    CHECK(okRes.childPid > 0 && okRes.parentPid == ::getpid(), "Valid parent & child PIDs");
    CHECK(okRes.exitCode == 0, "Worker exited with 0");
    CHECK(okRes.workerOutput.find("WORKER_OK|ID=42") != std::string::npos, "Pipe carried structured worker output");

    // Deliberately test exec failure handling
    setWorkerExecutablePath("/nonexistent/path/incident_worker_missing");
    auto failRes = runIncidentWorkerDetailed(inc);
    setWorkerExecutablePath("");
    CHECK(!failRes.success, "Missing worker binary must fail gracefully");
    CHECK(failRes.childPid > 0 && failRes.exitCode == 127, "Child exit code 127 reaped via waitpid()");

    std::cout << "[PASS] Process management (fork/exec/pipe/waitpid + failure handling)\n";
    return 0;
}

int testNamedFifoCommunication() {
    const char* testFifo = "/tmp/test_disaster_incident_fifo";
    ::unlink(testFifo);

    Incident inc;
    inc.id = 77;
    inc.type = "Medical Emergency";
    inc.location = "Rawalpindi";
    inc.priority = CRITICAL;

    // 1. Offline receiver check (ENXIO)
    auto offlineRes = sendIncidentToFleetDetailed(inc, testFifo);
    CHECK(!offlineRes.success, "Send with no reader must report offline error without hanging");
    CHECK(offlineRes.errorMessage.find("offline") != std::string::npos, "Offline message clear");

    // 2. Real cross-process FIFO transfer via fork()
    pid_t readerPid = ::fork();
    CHECK(readerPid >= 0, "Fork FIFO reader");
    if (readerPid == 0) {
        int fd = ::open(testFifo, O_RDONLY);
        if (fd == -1) ::_exit(2);
        char buf[512] {};
        ssize_t n = ::read(fd, buf, sizeof(buf) - 1);
        ::close(fd);
        if (n <= 0) ::_exit(3);
        FifoIncidentMessage parsed;
        std::string err;
        if (!parseFifoMessage(std::string(buf, static_cast<size_t>(n)), parsed, err)) ::_exit(4);
        if (parsed.incidentId != 77 || parsed.requirement != "Ambulance") ::_exit(5);
        ::_exit(0);
    }

    // Give child brief moment to open O_RDONLY on FIFO
    ::usleep(50000);
    auto onlineRes = sendIncidentToFleetDetailed(inc, testFifo);
    CHECK(onlineRes.success, ("Send with active reader must succeed: " + onlineRes.errorMessage).c_str());

    int status = 0;
    ::waitpid(readerPid, &status, 0);
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0, "Forked FIFO reader parsed & validated payload");

    ::unlink(testFifo);
    std::cout << "[PASS] Named FIFO IPC (creation, ENXIO handling, real cross-process transfer)\n";
    return 0;
}

int testSignalHandling() {
    setupSignalHandlers();
    int beforeUsr1 = getSigusr1Count();
    CHECK(sendPriorityAlert(), "Raise SIGUSR1 via kill()");
    ::usleep(10000);
    CHECK(getSigusr1Count() == beforeUsr1 + 1, "SIGUSR1 handler incremented counter");
    CHECK(consumePriorityAlertFlag(), "Priority alert flag set");
    int sigOut = 0;
    CHECK(readPendingSignalByte(sigOut) && sigOut == SIGUSR1, "Self-pipe delivered SIGUSR1 byte");

    CHECK(!isShutdownRequested(), "Shutdown initially false");
    CHECK(requestGracefulShutdown(), "Raise SIGINT via kill()");
    ::usleep(10000);
    CHECK(isShutdownRequested(), "SIGINT handler set shutdown flag");
    CHECK(readPendingSignalByte(sigOut) && sigOut == SIGINT, "Self-pipe delivered SIGINT byte");

    cleanupSignalManager();
    std::cout << "[PASS] Linux signal handling (sigaction, SIGUSR1, SIGINT, async-safe self-pipe)\n";
    return 0;
}

int testMultithreadingAndSync() {
    const std::string tmpFile = "tests/tmp_thread_incidents.txt";
    std::remove(tmpFile.c_str());
    setIncidentsDataFile(tmpFile);
    clearIncidentsInMemory();

    std::vector<int> ids;
    for (int i = 0; i < 16; i++) {
        Incident inc;
        inc.type = (i % 2 == 0) ? "Fire" : "Flood";
        inc.location = "Sector " + std::to_string(i + 1);
        inc.description = "Concurrent load test";
        inc.priority = (i % 3 == 0) ? CRITICAL : MEDIUM;
        int id = 0;
        CHECK(addIncidentRecord(inc, &id), "Seed incident for thread test");
        ids.push_back(id);
    }

    IncidentThreadManager tm;
    std::atomic<int> callbackCount{0};
    tm.setPriorityMode(true);
    tm.setRunWorkerProcess(false);
    tm.setProcessedCallback([&](int, bool, const std::string&) {
        callbackCount.fetch_add(1);
    });

    std::string err;
    CHECK(tm.start(&err), ("Start thread manager: " + err).c_str());

    auto tel0 = tm.getTelemetry();
    CHECK(tel0.intakeStackSizeBytes == IncidentThreadManager::CUSTOM_STACK_SIZE,
          "Intake thread must have configured 2MB non-default stack size");

    for (int id : ids) {
        CHECK(tm.submitIncidentForProcessing(id, &err), "Submit incident to intake thread");
    }

    for (int tries = 0; tries < 100 && callbackCount.load() < 16; tries++) {
        ::usleep(30000);
    }

    auto tel1 = tm.getTelemetry();
    CHECK(callbackCount.load() == 16, "All 16 incidents processed concurrently");
    CHECK(tel1.processedTotal == 16, "Telemetry processedTotal == 16");
    CHECK(tel1.emptySlotsCount == IncidentThreadManager::QUEUE_CAPACITY,
          "All semaphore emptySlots released after drain");
    CHECK(tel1.filledSlotsCount == 0, "Zero filledSlots after drain");

    tm.stop();
    std::remove(tmpFile.c_str());
    std::cout << "[PASS] Multithreading & Synchronization (pthread 2MB stack, mutex, semaphores)\n";
    return 0;
}

int main() {
    EventLogger::instance().setLogFile("");  // keep test logs in-memory only
    int rc = 0;
    rc |= testIncidentValidationAndPersistence();
    rc |= testFCFSPriorityAndExperiments();
    rc |= testProcessManagementAndPipe();
    rc |= testNamedFifoCommunication();
    rc |= testSignalHandling();
    rc |= testMultithreadingAndSync();

    if (rc == 0) {
        std::cout << "\nALL TAYYABA MODULE TESTS PASSED!\n";
    }
    return rc;
}
