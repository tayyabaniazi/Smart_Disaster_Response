#include "../fleet/dispatch_manager.h"
#include "../fleet/fleet.h"
#include "../fleet/round_robin.h"
#include "../fleet/sjf.h"

#include <cstdio>
#include <fcntl.h>
#include <iostream>
#include <string>
#include <sys/stat.h>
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

int testVehicleCRUDAndGuards() {
    const std::string tmpFile = "tests/tmp_vehicles.txt";
    std::remove(tmpFile.c_str());
    setVehiclesDataFile(tmpFile);
    clearVehiclesInMemory();

    std::string err;
    CHECK(!validateVehicleInput("", "Islamabad", 5.0, err), "Reject empty vehicle type");
    CHECK(!validateVehicleInput("Ambulance", "", 5.0, err), "Reject empty location");
    CHECK(!validateVehicleInput("Ambulance", "Islamabad", 0.0, err), "Reject invalid response time");

    Vehicle v1, v2;
    v1.type = "Ambulance"; v1.location = "Islamabad"; v1.estimatedResponseMin = 5.0;
    v2.type = "Fire Truck"; v2.location = "Rawalpindi"; v2.estimatedResponseMin = 7.0;

    int id1 = 0, id2 = 0;
    CHECK(addVehicleRecord(v1, &id1) && id1 == 1, "Add vehicle 1");
    CHECK(addVehicleRecord(v2, &id2) && id2 == 2, "Add vehicle 2");

    CHECK(assignVehicleRecord(id1, 101, true), "Assign vehicle 1 to incident 101");
    CHECK(!assignVehicleRecord(id1, 102, true), "Prevent assigning one vehicle to multiple incidents");
    CHECK(releaseVehicleRecord(id1), "Release vehicle 1");
    CHECK(!releaseVehicleRecord(id1), "Prevent releasing already available vehicle");

    Vehicle fetched;
    CHECK(getVehicleById(id1, fetched) && fetched.completedDispatches == 1,
          "Completed dispatches incremented on release");

    // Persistence check
    clearVehiclesInMemory();
    loadVehicles();
    CHECK(getVehicleCount() == 2, "Reloaded 2 vehicles from disk");
    CHECK(getVehicleById(id1, fetched) && fetched.completedDispatches == 1,
          "Completed dispatch count persisted");

    std::remove(tmpFile.c_str());
    std::cout << "[PASS] Vehicle CRUD, double-assignment guard & persistence\n";
    return 0;
}

int testRoundRobinScheduling() {
    std::vector<FleetDispatchJob> jobs = {
        {1, 10, "Fire A", "Sec F", "Fire Truck", 0, 5, 1},
        {2, 11, "Med B", "Sec G", "Ambulance", 1, 3, 2},
        {3, 12, "Flood C", "Sec H", "Rescue Vehicle", 2, 6, 3}
    };

    auto res = runFleetRoundRobin(jobs, 2);
    CHECK(res.completedJobs.size() == 3, "All 3 jobs completed in Round Robin");
    CHECK(res.slices.size() >= 6, "Jobs rotated in quantum=2 slices");
    CHECK(res.totalServiceTime == 14, "Total service time == 5+3+6 = 14");
    CHECK(res.averageWaitingTime > 0.0 && res.averageTurnaroundTime > res.averageWaitingTime,
          "Valid RR wait & turnaround averages");

    std::cout << "[PASS] Round Robin scheduling (quantum rotation, execution order, metrics)\n";
    return 0;
}

int testSJFScheduling() {
    std::vector<FleetDispatchJob> jobs = {
        {1, 21, "Flood", "Zone 1", "Rescue Vehicle", 0, 10, 3},
        {2, 22, "Medical", "Zone 2", "Ambulance", 0, 3, 2},
        {3, 23, "Fire", "Zone 3", "Fire Truck", 0, 5, 1}
    };

    auto res = runFleetSJF(jobs);
    CHECK(res.schedule.size() == 3, "All 3 jobs scheduled in SJF");
    CHECK(res.schedule[0].incidentId == 22, "Shortest job (3m) selected first");
    CHECK(res.schedule[1].incidentId == 23, "Second shortest job (5m) selected second");
    CHECK(res.schedule[2].incidentId == 21, "Longest job (10m) selected last");
    // Waiting times: 0, 3, 8 -> avg = 11/3 = 3.6667
    CHECK(res.averageWaitingTime > 3.6 && res.averageWaitingTime < 3.7, "Exact SJF avg waiting time");

    std::cout << "[PASS] Non-preemptive Shortest Job First (SJF) scheduling\n";
    return 0;
}

int testDispatchAndFifoReceiver() {
    const std::string tmpFile = "tests/tmp_dispatch_vehicles.txt";
    const char* testFifo = "/tmp/test_natasha_fleet_fifo";
    std::remove(tmpFile.c_str());
    ::unlink(testFifo);

    setVehiclesDataFile(tmpFile);
    clearVehiclesInMemory();

    Vehicle amb;
    amb.type = "Ambulance"; amb.location = "Islamabad"; amb.estimatedResponseMin = 5.0;
    CHECK(addVehicleRecord(amb), "Seed 1 Ambulance");

    FleetDispatchManager mgr;
    mgr.setPolicy(DISPATCH_SJF);

    std::string err;
    CHECK(mgr.startFifoReceiver(testFifo, &err), ("Start FIFO receiver: " + err).c_str());

    // Invalid message rejection test
    IncomingDispatchRequest badRec;
    CHECK(!mgr.processRawFifoMessage("CORRUPT_MESSAGE", badRec, err), "Reject malformed FIFO message");

    // Real write over named FIFO to receiver thread
    int wfd = ::open(testFifo, O_WRONLY);
    CHECK(wfd >= 0, "Open FIFO for writing");
    std::string msg1 = "ID:101|TYPE:Medical Emergency|LOCATION:Islamabad|SEVERITY:Critical|REQUIREMENT:Ambulance\n";
    std::string msg2 = "ID:102|TYPE:Fire|LOCATION:Rawalpindi|SEVERITY:High|REQUIREMENT:Fire Truck\n";
    CHECK(::write(wfd, msg1.c_str(), msg1.size()) > 0, "Write message 1 to FIFO");
    CHECK(::write(wfd, msg2.c_str(), msg2.size()) > 0, "Write message 2 to FIFO");
    ::close(wfd);

    for (int i = 0; i < 40 && mgr.getStatistics().totalFifoMessagesReceived < 2; i++) {
        ::usleep(25000);
    }

    auto stats = mgr.getStatistics();
    CHECK(stats.totalFifoMessagesReceived == 2, "Receiver thread processed both FIFO messages");
    CHECK(stats.assignedVehicles == 1, "1 vehicle assigned to #101");
    CHECK(stats.pendingRequests == 1, "Incident #102 queued as Waiting for Resources");

    // Release vehicle #1 -> should automatically retry and dispatch #102!
    CHECK(mgr.releaseVehicleAndRetry(1), "Release vehicle 1 and retry pending queue");
    stats = mgr.getStatistics();
    CHECK(stats.pendingRequests == 0, "Waiting request #102 dispatched after release");
    CHECK(stats.assignedVehicles == 1, "Vehicle 1 reassigned to #102");
    CHECK(stats.completedDispatches == 1, "1 completed dispatch recorded");

    mgr.stopFifoReceiver();
    ::unlink(testFifo);
    std::remove(tmpFile.c_str());
    std::cout << "[PASS] Fleet Dispatch Manager & live Named FIFO receiver\n";
    return 0;
}

int testDispatchWorkerAndOsPrimitives() {
    FleetDispatchManager mgr;

    CHECK(mgr.getAvailableDispatchSlots() == 8, "Initial dispatch capacity semaphore == 8");
    CHECK(mgr.startTeamMonitorThread(), "Detached team-monitoring pthread started");

    auto res = mgr.runDispatchWorker(55, 1, "Ambulance", "Islamabad", "Critical");
    CHECK(res.success, ("Dispatch worker should succeed: " + res.errorMessage).c_str());
    CHECK(res.childPid > 0 && res.parentPid == ::getpid(), "Valid parent/child PIDs");
    CHECK(res.exitCode == 0, "Dispatch worker exited 0");
    CHECK(res.pipeOutput.find("DISPATCH_OK|INC=55|VEH=1") != std::string::npos,
          "Anonymous pipe returned validated dispatch worker output");
    CHECK(mgr.getAvailableDispatchSlots() == 8, "Dispatch semaphore released back to 8");

    mgr.setWorkerExecutablePath("/nonexistent/dispatch_worker_missing");
    auto failRes = mgr.runDispatchWorker(55, 1, "Ambulance", "Islamabad", "Critical");
    mgr.setWorkerExecutablePath("");
    CHECK(!failRes.success && failRes.exitCode == 127, "Missing worker binary fails cleanly with exit 127");
    CHECK(mgr.getAvailableDispatchSlots() == 8, "Dispatch semaphore released even on failure");

    std::cout << "[PASS] Fleet Dispatch Worker (fork/exec/pipe/waitpid), Semaphore & Detached Thread\n";
    return 0;
}

int testMissingSpecFeatures() {
    const std::string tmpFile = "tests/tmp_spec_vehicles.txt";
    const char* resFifo = "/tmp/test_fleet_to_resource_fifo";
    std::remove(tmpFile.c_str());
    ::unlink(resFifo);
    ::mkfifo(resFifo, 0666);

    setVehiclesDataFile(tmpFile);
    clearVehiclesInMemory();

    Vehicle v;
    v.type = "Ambulance"; v.location = "Islamabad"; v.estimatedResponseMin = 5.0;
    CHECK(addVehicleRecord(v), "Seed vehicle for spec tests");

    FleetDispatchManager mgr;

    // 1. M2: Fleet -> Resource Manager named FIFO
    int rfd = ::open(resFifo, O_RDONLY | O_NONBLOCK);
    CHECK(rfd >= 0, "Open Resource FIFO reader");
    CHECK(mgr.sendResourceRequestFifo(77, 1, "Medical Kits, Stretcher", resFifo),
          "Send Fleet -> Resource FIFO message");
    char buf[256] {};
    ssize_t n = ::read(rfd, buf, sizeof(buf) - 1);
    ::close(rfd);
    ::unlink(resFifo);
    std::string out(buf, n > 0 ? static_cast<size_t>(n) : 0);
    CHECK(out.find("INCIDENT:77|TEAM:1|RESOURCES:Medical Kits, Stretcher") != std::string::npos,
          "Resource FIFO payload matches expected format");

    // 2. Group Extra Feature (Member 2): Emergency Mode pauses Low/Medium, dispatches Critical
    mgr.setEmergencyMode(true);
    CHECK(mgr.isEmergencyMode(), "Emergency Mode enabled");
    IncomingDispatchRequest lowRec, critRec;
    CHECK(!mgr.dispatchIncidentRequest(201, "Debris", "Sector F", "Low", "Ambulance", lowRec),
          "Low-priority dispatch paused in Emergency Mode");
    CHECK(lowRec.status == "Paused (Emergency Mode)", "Low-priority status marked paused");
    CHECK(mgr.dispatchIncidentRequest(202, "Collapse", "Sector G", "Critical", "Ambulance", critRec),
          "Critical dispatch prioritized in Emergency Mode");
    CHECK(critRec.status == "Dispatched", "Critical incident dispatched");
    mgr.setEmergencyMode(false);

    // 3. M6 Experiment: request count vs average completion time
    auto exp = mgr.runDispatchExperiment({4, 8, 12});
    CHECK(exp.size() == 3, "Experiment returned 3 data points");
    CHECK(exp[0].requestCount == 4 && exp[0].rrAvgCompletionMin > 0.0 && exp[0].sjfAvgCompletionMin > 0.0,
          "Valid RR and SJF completion times for n=4");
    CHECK(exp[2].requestCount == 12 && exp[2].rrAvgCompletionMin > exp[0].rrAvgCompletionMin,
          "Average completion time scales with request count");

    std::remove(tmpFile.c_str());
    std::cout << "[PASS] Fleet->Resource FIFO, Emergency Mode pause/prioritize, and M6 Experiment\n";
    return 0;
}

int main() {
    int rc = 0;
    rc |= testVehicleCRUDAndGuards();
    rc |= testRoundRobinScheduling();
    rc |= testSJFScheduling();
    rc |= testDispatchAndFifoReceiver();
    rc |= testDispatchWorkerAndOsPrimitives();
    rc |= testMissingSpecFeatures();

    if (rc == 0) {
        std::cout << "\nALL NATASHA FLEET DISPATCHER TESTS PASSED!\n";
    }
    return rc;
}
