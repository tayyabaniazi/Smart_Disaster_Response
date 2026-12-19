#include "../ai/incident_intelligence.h"
#include "../common/config/env_config.h"
#include "../common/database/eoc_database.h"
#include "../coordination/agency_coordinator.h"
#include "../copilot/emergency_copilot.h"
#include "../fleet/dispatch_manager.h"
#include "../fleet/fleet.h"
#include "../incident/fifo_manager.h"
#include "../incident/incident.h"
#include "../incident/incident_manager.h"
#include "../incident/process_manager.h"
#include "../incident/signal_manager.h"
#include "../integrations/external_data_service.h"
#include "../notifications/notification_center.h"
#include "../security/auth_manager.h"

#include <QCoreApplication>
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

int main(int argc, char* argv[]) {
    QCoreApplication app(argc, argv);

    const std::string dbFile = "tests/tmp_eoc_workflows.db";
    const std::string incFile = "tests/tmp_wf_incidents.txt";
    const std::string vehFile = "tests/tmp_wf_vehicles.txt";
    const char* fifoPath = "/tmp/test_eoc_wf_fifo";

    std::remove(dbFile.c_str());
    std::remove(incFile.c_str());
    std::remove(vehFile.c_str());
    ::unlink(fifoPath);

    CHECK(EocDatabase::instance().initialize(dbFile), "Init shared EOC SQLite DB");
    CHECK(AuthManager::instance().initialize(dbFile), "Init AuthManager");
    setIncidentsDataFile(incFile);
    clearIncidentsInMemory();
    setVehiclesDataFile(vehFile);
    clearVehiclesInMemory();
    setupSignalHandlers();

    // Seed fleet
    Vehicle v1;
    v1.type = "Disaster Response Unit";
    v1.location = "Rawalpindi";
    v1.estimatedResponseMin = 6.0;
    CHECK(addVehicleRecord(v1), "Seed rescue unit");

    FleetDispatchManager fleetMgr;
    std::string err;
    CHECK(fleetMgr.startFifoReceiver(fifoPath, &err), "Start Fleet FIFO Receiver");

    // WORKFLOW A: New Emergency -> Validate -> Save -> AI Analysis -> Human Approval -> Notification -> Map Coords
    CHECK(AuthManager::instance().login("tayyaba", "Tayyaba@123", err), "Login Incident Manager");
    Incident inc;
    inc.type = "Emergency";
    inc.location = "Rawalpindi";
    inc.description = "Heavy rainfall has caused flooding near a residential area. Several families are trapped, and the water level is increasing.";
    inc.priority = MEDIUM;
    inc.latitude = 33.5651;
    inc.longitude = 73.0169;
    inc.hasCoordinates = true;

    int incId = 0;
    bool sigSent = false;
    CHECK(registerIncidentWithAlerts(inc, &incId, &sigSent, &err), "Workflow A: Register incident");

    Incident savedInc;
    CHECK(getIncidentById(incId, savedInc), "Fetch registered incident");
    auto ai = IncidentIntelligenceEngine::instance().analyzeIncident(savedInc, getVehiclesSnapshot());
    CHECK(ai.recommendedSeverity == CRITICAL, "Workflow A: AI recommends Critical");
    CHECK(IncidentIntelligenceEngine::instance().saveAssessment(ai), "Workflow A: Save AI assessment");
    CHECK(NotificationCenter::instance().pushNotification(
              "wf_a_" + std::to_string(incId), "Critical", "INCIDENT",
              "Critical Flood Assessment", ai.whatDetected, "ALL", incId),
          "Workflow A: Notification pushed");

    Priority approved = ai.recommendedSeverity;
    CHECK(IncidentIntelligenceEngine::instance().recordHumanDecision(incId, "Accepted", "tayyaba", &approved),
          "Workflow A: Human approves AI Critical severity");

    // WORKFLOW B: External Alert -> Parse/Validate -> AI Implications -> Notification -> Link/Create
    ExternalDataService extSvc;
    std::vector<ExternalIntelEvent> extOut;
    QByteArray floodJson = R"({"daily":{"time":["2026-12-18"],"river_discharge":[610.0]}})";
    CHECK(extSvc.parseOpenMeteoFloodJson(floodJson, 33.5651, 73.0169, extOut, err), "Workflow B: Parse flood feed");
    CHECK(extOut.size() == 1 && extOut[0].severity == "Critical", "Workflow B: Critical river discharge parsed");

    // WORKFLOW D: Multi-Agency Coordination -> Share -> Notification -> Acknowledge -> Timeline
    CHECK(AgencyCoordinator::instance().shareIncidentWithAgency(
              incId, "EOC_CENTRAL", "RESCUE_1122", "Boat & swift-water rescue needed", err),
          "Workflow D: Share incident with RESCUE_1122");
    CHECK(AuthManager::instance().login("rescue_op", "Rescue@123", err), "Login RESCUE_1122 operator");
    CHECK(AgencyCoordinator::instance().acknowledgeShare(incId, "RESCUE_1122", "Team dispatched", err),
          "Workflow D: Acknowledge share");
    CHECK(AgencyCoordinator::instance().getTimelineForIncident(incId).size() >= 2,
          "Workflow D: Timeline persisted");

    // WORKFLOW C: AI Copilot -> Permission-checked query -> Safe Prepared Dispatch -> Confirmation -> Audit
    CHECK(AuthManager::instance().login("natasha", "Natasha@123", err), "Login Fleet Dispatcher");
    auto cop = EmergencyCopilot::instance().ask("Which incidents have not been assigned a vehicle?", incId);
    CHECK(cop.authorized && cop.preparedAction.available && cop.preparedAction.userHasPermission,
          "Workflow C: Copilot prepares safe vehicle dispatch");
    std::string copExec;
    CHECK(EmergencyCopilot::instance().executePreparedAction(cop.preparedAction, copExec),
          "Workflow C: Execute confirmed action");

    // OS Integration verification (Worker Pipe + Named FIFO)
    CHECK(runIncidentWorkerDetailed(savedInc).success, "OS: Worker fork/exec/pipe/waitpid succeeded");
    CHECK(sendIncidentToFleetDetailed(savedInc, fifoPath).success, "OS: Named FIFO send succeeded");
    for (int i = 0; i < 40 && fleetMgr.getStatistics().totalFifoMessagesReceived < 1; i++) ::usleep(20000);
    CHECK(fleetMgr.getStatistics().totalFifoMessagesReceived == 1, "OS: Fleet FIFO receiver processed message");

    auto audits = AuthManager::instance().getAuditLogs(50);
    CHECK(audits.size() >= 4, "Audit log recorded workflow actions");

    fleetMgr.stopFifoReceiver();
    cleanupSignalManager();
    AuthManager::instance().close();
    EocDatabase::instance().close();
    ::unlink(fifoPath);
    std::remove(dbFile.c_str());
    std::remove(incFile.c_str());
    std::remove(vehFile.c_str());

    std::cout << "[PASS] All End-to-End EOC Workflows (A, B, C, D, Map/OS IPC) Verified!\n";
    return 0;
}
