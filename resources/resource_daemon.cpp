// resource_manager: the Module 3 process (Resource & Shelter Manager).
//
//   ./resource_manager --demo          scripted walk-through of M1-M5, then keeps
//                                      running until Ctrl+C
//   ./resource_manager                 waits for commands on stdin (used by the GUI)
//   ./resource_manager --experiment [--out FILE] [--repeats N]
//                                      M6: Banker vs allocation graph vs full runtime
//
// Options: --exit-after-demo, --slow-workers MS (each worker waits MS before
// answering, so you can watch the semaphore limit), --machine (EVENT|kind|text
// lines for the GUI), --dispatch-fifo PATH, --status-fifo PATH, --worker PATH.
//
// stdin commands, one per line:
//   STOCK <name> <available> <minimum> [essential 0|1]
//   SHELTER <id> <capacity> <occupied>
//   REQUEST <incident> <severity> <needs e.g. water=10,food=5> [max e.g. water=20]
//   RELEASE <incident>
//   EMERGENCY on|off
//   STATUS
//   QUIT
#include "experiment.h"
#include "resource_runtime.h"
#include "worker_runner.h"
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <iomanip>
#include <iostream>
#include <poll.h>
#include <sstream>
#include <thread>
#include <unistd.h>

using namespace relief;

namespace {
bool gMachine = false;

std::string clock() {
    std::time_t t = std::time(nullptr);
    std::tm tm{};
    localtime_r(&t, &tm);
    std::ostringstream o;
    o << std::put_time(&tm, "%H:%M:%S");
    return o.str();
}

void print(const std::string &kind, const std::string &text) {
    if (gMachine)
        std::cout << "EVENT|" << kind << "|" << text << std::endl;
    else
        std::cout << "[" << clock() << "] " << std::left << std::setw(14) << kind << text << std::endl;
}

void heading(const std::string &text) {
    if (!gMachine) std::cout << "\n=== " << text << " ===" << std::endl;
}

void pause(ResourceRuntime &rt, int ms = 400) {
    rt.waitIdle(10000);
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));  // let signal output appear
}

void showStatus(ResourceRuntime &rt) {
    auto t = rt.telemetry();
    print("STATUS", "pid " + std::to_string(t.pid) + ", process group " + std::to_string(t.pgid) +
                        ", free slots " + std::to_string(t.freeSlots) + ", workers now " +
                        std::to_string(t.activeWorkers) + ", most at once " +
                        std::to_string(t.maxConcurrentWorkers) + ", emergency " + (t.emergency ? "ON" : "off"));
    print("STATUS", "granted " + std::to_string(t.granted) + ", refused " + std::to_string(t.refused) +
                        ", worker runs " + std::to_string(t.workerRuns) + " (failed " +
                        std::to_string(t.workerFailures) + "), FIFO in " + std::to_string(t.fifoReceived) +
                        ", FIFO out " + std::to_string(t.fifoDelivered) + " delivered / " +
                        std::to_string(t.fifoUndelivered) + " no reader");
    print("STATUS", "signals: SIGUSR1 " + std::to_string(t.lowStockSignals) + ", SIGINT " +
                        std::to_string(t.shutdownSignals) + ", SIGUSR2 " + std::to_string(t.emergencySignals));
    for (auto &th : t.threads) print("THREAD", th.role + ": " + th.policy + " [" + th.attribute + "]");
    for (auto &s : rt.stock())
        print("STOCK", s.name + " " + std::to_string(s.available) + " free, minimum " + std::to_string(s.minimum) +
                           (s.reserved ? ", reserved " + std::to_string(s.reserved) : ""));
    for (auto &s : rt.shelters())
        print("SHELTER", s.id + " " + std::to_string(s.occupied) + "/" + std::to_string(s.capacity));
}

AllocationRequest makeRequest(int incident, const std::string &severity, const std::string &needs,
                              const std::string &maximum = "") {
    AllocationRequest r;
    std::string error;
    r.incidentId = incident;
    r.severity = severity;
    parseResourceNeeds(needs, r.needs, error);
    parseResourceNeeds(maximum.empty() ? needs : maximum, r.maximum, error);
    return r;
}

// Returns false on QUIT.
bool command(ResourceRuntime &rt, const std::string &line) {
    std::istringstream in(line);
    std::string verb;
    in >> verb;
    for (auto &c : verb) c = char(std::toupper(static_cast<unsigned char>(c)));
    if (verb.empty()) return true;
    if (verb == "QUIT") return false;
    if (verb == "STATUS") return showStatus(rt), true;
    if (verb == "STOCK") {
        StockItem s;
        int essential = 0;
        if (in >> s.name >> s.available >> s.minimum) {
            in >> essential;
            s.essential = essential != 0;
            rt.addStock(s);
            return true;
        }
    } else if (verb == "SHELTER") {
        ShelterSpace s;
        if (in >> s.id >> s.capacity >> s.occupied) return rt.addShelter(s), true;
    } else if (verb == "REQUEST") {
        int incident = 0;
        std::string severity, needs, maximum;
        if (in >> incident >> severity >> needs) {
            in >> maximum;
            AllocationRequest r = makeRequest(incident, severity, needs, maximum);
            if (!r.needs.empty()) return rt.submit(r), true;
        }
    } else if (verb == "RELEASE") {
        int incident = 0;
        if (in >> incident) {
            if (!rt.release(incident)) print("ERROR", "incident " + std::to_string(incident) + " holds nothing");
            return true;
        }
    } else if (verb == "EMERGENCY") {
        std::string mode;
        in >> mode;
        rt.setEmergency(mode != "off" && mode != "OFF");
        return true;
    }
    print("ERROR", "could not read command: " + line);
    return true;
}

void demo(ResourceRuntime &rt, int slowMs) {
    heading("1. Process, threads and scheduling attribute (M4)");
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    showStatus(rt);

    heading("2. Flood, Critical: one request -> one allocation_worker (fork + exec + pipe + waitpid)");
    rt.submit(makeRequest(101, "Critical", "water=40,food=30,medical=10,shelter=25", "water=80,food=60,medical=20"));
    pause(rt);

    heading("3. Five requests at once: 4 allocation threads, but the semaphore lets only 3 workers run (M5)");
    if (slowMs) print("NOTE", "each worker waits " + std::to_string(slowMs) + " ms (--slow-workers) so the limit is visible");
    for (int id = 102; id <= 106; ++id) rt.submit(makeRequest(id, "Medium", "water=10"));
    pause(rt);
    print("STATUS", "most workers running at the same time: " + std::to_string(rt.telemetry().maxConcurrentWorkers));

    heading("4. More than in stock: denied, stock never negative, SIGUSR1 raised (M3)");
    rt.submit(makeRequest(107, "High", "medical=500"));
    pause(rt);

    heading("5. Banker's algorithm refuses an unsafe grant (M6, Algorithm A)");
    rt.submit(makeRequest(108, "Medium", "blankets=30", "blankets=80"));
    pause(rt, 100);
    rt.submit(makeRequest(109, "Medium", "blankets=30", "blankets=80"));
    pause(rt);

    heading("6. Incident 108 is finished: release, then 109 succeeds");
    rt.release(108);
    rt.submit(makeRequest(109, "Medium", "blankets=30", "blankets=80"));
    pause(rt);

    heading("7. Water drops to its minimum: the inventory thread raises SIGUSR1");
    rt.submit(makeRequest(110, "High", "water=75"));
    pause(rt, 1500);

    heading("8. Coordinated emergency: SIGUSR2 (the group signal) reserves essentials for Critical");
    ::kill(::getpid(), SIGUSR2);
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    rt.submit(makeRequest(111, "Medium", "food=100"));
    pause(rt, 100);
    rt.submit(makeRequest(112, "Critical", "food=90"));
    pause(rt);

    heading("9. Summary");
    showStatus(rt);
}
} // namespace

int main(int argc, char **argv) {
    RuntimeConfig cfg;
    bool runDemo = false, exitAfterDemo = false, experiment = false;
    int slowMs = 0, repeats = 3;
    std::string out = "data/resource_experiment.csv";
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
        if (a == "--demo") runDemo = true;
        else if (a == "--exit-after-demo") runDemo = exitAfterDemo = true;
        else if (a == "--machine") gMachine = true;
        else if (a == "--experiment") experiment = true;
        else if (a == "--out") out = next();
        else if (a == "--repeats") repeats = std::atoi(next().c_str());
        else if (a == "--slow-workers") slowMs = std::atoi(next().c_str());
        else if (a == "--dispatch-fifo") cfg.dispatchFifo = next();
        else if (a == "--status-fifo") cfg.statusFifo = next();
        else if (a == "--worker") setAllocationWorkerPath(next());
        else {
            std::cerr << "usage: resource_manager [--demo] [--exit-after-demo] [--slow-workers MS] [--machine]\n"
                         "                        [--dispatch-fifo PATH] [--status-fifo PATH] [--worker PATH]\n"
                         "       resource_manager --experiment [--out FILE] [--repeats N]\n";
            return 2;
        }
    }
    if (experiment) {
        std::vector<int> counts{10, 25, 50, 100, 200, 400};
        std::cout << "M6 experiment: allocation processing time vs number of requests (" << repeats
                  << " runs averaged)\n"
                  << std::setw(9) << "requests" << std::setw(14) << "banker ms" << std::setw(14) << "graph ms"
                  << std::setw(16) << "runtime ms" << std::endl;
        auto rows = runAllocationExperiment(counts, repeats, true);
        for (auto &r : rows)
            std::cout << std::setw(9) << r.requests << std::fixed << std::setprecision(3) << std::setw(14)
                      << r.bankerMs << std::setw(14) << r.graphMs << std::setw(16) << r.runtimeMs << std::endl;
        std::string error;
        if (!writeExperimentCsv(out, rows, error)) {
            std::cerr << error << "\n";
            return 1;
        }
        std::cout << "Saved " << out << std::endl;
        return 0;
    }
    if (runDemo && slowMs == 0) slowMs = 300;
    if (slowMs) ::setenv("RESOURCE_WORKER_DELAY_MS", std::to_string(slowMs).c_str(), 1);

    ResourceRuntime rt(cfg);
    rt.setEventSink(print);
    if (runDemo) {
        rt.addStock({"water", 200, 40, true});
        rt.addStock({"food", 150, 30, true});
        rt.addStock({"medical", 60, 15, true});
        rt.addStock({"blankets", 80, 10, false});
        rt.addShelter({"S1", 120, 70});
        rt.addShelter({"S2", 80, 20});
    }
    std::string error;
    if (!rt.start(error)) {
        std::cerr << "resource_manager: " << error << "\n";
        return 1;
    }
    if (!gMachine)
        std::cout << "Resource Manager pid " << getpid() << ", allocation worker: " << allocationWorkerPath()
                  << "\nFIFO in  (from Fleet):    " << cfg.dispatchFifo
                  << "\nFIFO out (to Incident):   " << cfg.statusFifo << std::endl;

    if (runDemo) {
        demo(rt, slowMs);
        if (!exitAfterDemo && !gMachine)
            std::cout << "\nStill running. Try in another terminal:\n"
                      << "  cat " << cfg.statusFifo << "\n"
                      << "  echo 'INCIDENT:201|TEAM:3|SEVERITY:High|NEEDS:water=20' > " << cfg.dispatchFifo << "\n"
                      << "  kill -USR2 " << getpid() << "     (emergency mode)\n"
                      << "Type STATUS here, or press Ctrl+C to stop." << std::endl;
    }

    bool readStdin = !exitAfterDemo;
    std::string buffer;
    while (!exitAfterDemo && !rt.shutdownRequested()) {
        pollfd pfd{STDIN_FILENO, POLLIN, 0};
        int ready = ::poll(&pfd, readStdin ? 1 : 0, 200);
        if (ready <= 0) continue;
        char chunk[256];
        ssize_t n = ::read(STDIN_FILENO, chunk, sizeof chunk);
        if (n <= 0) {
            if (!runDemo) break;  // the GUI closed the control pipe: stop
            readStdin = false;    // demo: keep running until Ctrl+C
            continue;
        }
        buffer.append(chunk, size_t(n));
        bool quit = false;
        for (size_t nl; !quit && (nl = buffer.find('\n')) != std::string::npos;) {
            std::string line = buffer.substr(0, nl);
            buffer.erase(0, nl + 1);
            quit = !command(rt, line);
        }
        if (quit) break;
    }
    rt.stop();
    return 0;
}
