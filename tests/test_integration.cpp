#include "../common/communication/fifo_protocol.h"
#include "../common/logging/event_logger.h"
#include "../fleet/dispatch_manager.h"
#include "../fleet/fleet.h"
#include "../incident/fifo_manager.h"
#include "../incident/incident.h"
#include "../incident/incident_manager.h"
#include "../incident/process_manager.h"
#include "../incident/scheduler.h"
#include "../incident/signal_manager.h"

#include <cstdio>
#include <iostream>
#include <string>
#include <unistd.h>

#define CHECK(cond, msg)                                                                  \
    do {                                                                                  \
        if (!(cond)) {                                                                    \
            std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << " -> " << (msg)      \
                      << "\n";                                                            \
            return 1;                                                                     \
        }                                                                                 \
    } while (0)

int main() {
    EventLogger::instance().setLogFile("");
    const std::string incFile = "tests/tmp_int_incidents.txt";
    const std::string vehFile = "tests/tmp_int_vehicles.txt";
    const char* intFifo = "/tmp/test_integration_disaster_fifo";

    std::remove(incFile.c_str());
    std::remove(vehFile.c_str());
    ::unlink(intFifo);

    setIncidentsDataFile(incFile);
    clearIncidentsInMemory();
    setVehiclesDataFile(vehFile);
    clearVehiclesInMemory();
    setupSignalHandlers();

    // 1. Register vehicles in Natasha's Fleet module
    Vehicle v1, v2;
    v1.type = "Fire Truck"; v1.location = "Islamabad"; v1.estimatedResponseMin = 6.0;
    v2.type = "Ambulance"; v2.location = "Rawalpindi"; v2.estimatedResponseMin = 5.0;
    CHECK(addVehicleRecord(v1) && addVehicleRecord(v2), "Seed fleet vehicles");

    // 2. Start Natasha's FleetDispatchManager live FIFO receiver
    FleetDispatchManager fleetMgr;
    fleetMgr.setPolicy(DISPATCH_SJF);
    std::string err;
    CHECK(fleetMgr.startFifoReceiver(intFifo, &err), ("Start FIFO receiver: " + err).c_str());

    // 3. Register Critical & High incidents via Tayyaba's IncidentManager (triggers SIGUSR1)
    Incident fireInc;
    fireInc.type = "Fire";
    fireInc.location = "Islamabad";
    fireInc.description = "Industrial warehouse fire";
    fireInc.priority = CRITICAL;

    int fireId = 0;
    bool sigSent = false;
    CHECK(registerIncidentWithAlerts(fireInc, &fireId, &sigSent, &err), "Register Critical fire incident");
    CHECK(sigSent, "SIGUSR1 raised for Critical incident");
    ::usleep(10000);
    CHECK(consumePriorityAlertFlag(), "SIGUSR1 handler recorded priority alert");

    // 4. Priority schedule & process via fork/exec/pipe/waitpid
    Incident scheduled;
    std::string reason;
    CHECK(processNextPriority(scheduled, &reason) && scheduled.id == fireId, "Priority scheduler picked Critical fire");

    auto workerRes = runIncidentWorkerDetailed(scheduled);
    CHECK(workerRes.success, ("Incident worker succeeded: " + workerRes.errorMessage).c_str());

    // 5. Send structured message over real Linux Named FIFO from Incident Manager -> Fleet Dispatcher
    auto fifoRes = sendIncidentToFleetDetailed(scheduled, intFifo);
    CHECK(fifoRes.success, ("FIFO send succeeded: " + fifoRes.errorMessage).c_str());

    for (int i = 0; i < 40 && fleetMgr.getStatistics().totalFifoMessagesReceived < 1; i++) {
        ::usleep(25000);
    }

    auto stats = fleetMgr.getStatistics();
    CHECK(stats.totalFifoMessagesReceived == 1, "Fleet Dispatcher received FIFO message");
    CHECK(stats.assignedVehicles == 1, "Fire Truck assigned automatically via FIFO");

    Vehicle assignedTruck;
    CHECK(getVehicleById(1, assignedTruck) && assignedTruck.status == ASSIGNED &&
              assignedTruck.incidentId == fireId,
          "Fire Truck #1 assigned specifically to Fire Incident");

    // 6. Complete incident and release vehicle
    CHECK(completeIncidentById(fireId, &err), "Complete fire incident");
    CHECK(fleetMgr.releaseVehicleAndRetry(1), "Release Fire Truck #1");

    stats = fleetMgr.getStatistics();
    CHECK(stats.availableVehicles == 2 && stats.completedDispatches == 1,
          "Statistics updated accurately from real records");

    fleetMgr.stopFifoReceiver();
    cleanupSignalManager();
    ::unlink(intFifo);
    std::remove(incFile.c_str());
    std::remove(vehFile.c_str());

    std::cout << "[PASS] End-to-End Integration (Incident -> Signal -> Scheduler -> Worker Pipe -> Named FIFO -> Fleet Dispatch)\n";
    return 0;
}
