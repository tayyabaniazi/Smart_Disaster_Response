#include "../coordination/agency_coordinator.h"
#include "../copilot/emergency_copilot.h"
#include "../fleet/fleet.h"
#include "../incident/incident.h"
#include "../notifications/notification_center.h"
#include "../security/auth_manager.h"

#include <QCoreApplication>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>

#define CHECK(cond, msg)                                                                  \
    do {                                                                                  \
        if (!(cond)) {                                                                    \
            std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << " -> " << (msg)      \
                      << "\n";                                                            \
            return 1;                                                                     \
        }                                                                                 \
    } while (0)

int testSecurityAndRbac() {
    const std::string dbFile = "tests/tmp_natasha_sec.db";
    std::remove(dbFile.c_str());

    CHECK(AuthManager::instance().initialize(dbFile), "Initialize AuthManager DB");

    std::string err;
    CHECK(!AuthManager::instance().login("admin", "wrong", err), "Reject invalid password");
    CHECK(AuthManager::instance().login("admin", "Admin@1234", err), "Login seeded SUPER_ADMIN");
    CHECK(AuthManager::instance().hasPermission("manage_users"), "SUPER_ADMIN has manage_users");

    // Password & validation checks
    CHECK(!AuthManager::instance().createUser("x", "bad", "weak", "weak", UserRole::VIEWER, "EOC_CENTRAL", err),
          "Reject short username / bad email / weak password");
    CHECK(AuthManager::instance().createUser(
              "fire_op1", "fire_op1@eoc.local", "FireOps@99", "FireOps@99",
              UserRole::AGENCY_OPERATOR, "FIRE_DEPT", err),
          ("Create valid agency operator: " + err).c_str());

    // Viewer permissions check
    CHECK(AuthManager::instance().login("viewer", "Viewer@123", err), "Login as VIEWER");
    CHECK(!AuthManager::instance().hasPermission("create_incident"), "VIEWER cannot create incidents");
    CHECK(!AuthManager::instance().hasPermission("dispatch_vehicle"), "VIEWER cannot dispatch vehicles");
    CHECK(!AuthManager::instance().hasPermission("manage_users"), "VIEWER cannot manage users");
    CHECK(!AuthManager::instance().hasPermission("view_audit_logs"), "VIEWER cannot view audit logs");

    // Disabled user test
    CHECK(AuthManager::instance().login("admin", "Admin@1234", err), "Re-login as admin");
    auto users = AuthManager::instance().listUsers();
    int fireOpId = 0;
    for (const auto& u : users) {
        if (u.username == "fire_op1") fireOpId = u.id;
    }
    CHECK(fireOpId > 0, "Found fire_op1 user ID");
    CHECK(AuthManager::instance().setUserActive(fireOpId, false, err), "Disable fire_op1");
    CHECK(!AuthManager::instance().login("fire_op1", "FireOps@99", err), "Disabled account cannot log in");

    // Audit log recorded
    auto logs = AuthManager::instance().getAuditLogs(50);
    CHECK(!logs.empty(), "Immutable audit logs recorded");

    AuthManager::instance().close();
    std::remove(dbFile.c_str());
    std::cout << "[PASS] Security, Salted Password Hashing, RBAC & Disabled Account Enforcement\n";
    return 0;
}

int testMultiAgencyNotificationsAndCopilot() {
    const std::string dbFile = "tests/tmp_natasha_coord.db";
    const std::string vehFile = "tests/tmp_natasha_veh.txt";
    std::remove(dbFile.c_str());
    std::remove(vehFile.c_str());

    // Preserve data/incidents.txt around test
    std::string origIncidentsContent;
    {
        std::ifstream in("data/incidents.txt");
        if (in.is_open()) {
            origIncidentsContent.assign((std::istreambuf_iterator<char>(in)),
                                        std::istreambuf_iterator<char>());
        }
    }

    CHECK(AuthManager::instance().initialize(dbFile), "Init DB");
    loadIncidents();
    setVehiclesDataFile(vehFile);
    clearVehiclesInMemory();

    Incident inc;
    inc.type = "Fire";
    inc.location = "Islamabad";
    inc.description = "Warehouse fire requiring multi-agency response";
    inc.priority = CRITICAL;
    int incId = 0;
    CHECK(addIncidentRecord(inc), "Seed incident");
    incId = getIncidents()[getIncidentCount() - 1].id;

    Vehicle v;
    v.type = "Fire Truck";
    v.location = "Islamabad";
    CHECK(addVehicleRecord(v), "Seed available fire truck");

    std::string err;
    CHECK(AuthManager::instance().login("tayyaba", "Tayyaba@123", err), "Login Incident Manager");
    CHECK(AgencyCoordinator::instance().shareIncidentWithAgency(
              incId, "EOC_CENTRAL", "RESCUE_1122", "Send heavy ladder & rescue squad", err),
          ("Share incident with RESCUE_1122: " + err).c_str());

    // Notification deduplication check
    CHECK(!NotificationCenter::instance().pushNotification(
              "share_" + std::to_string(incId) + "_RESCUE_1122", "High", "AGENCY", "Dup", "Dup"),
          "Duplicate notification suppressed by dedup_key");
    CHECK(NotificationCenter::instance().unreadCount("RESCUE_1122") >= 1, "RESCUE_1122 received notification");

    // Cross-agency restriction check: rescue_op cannot acknowledge a share meant for FIRE_DEPT
    CHECK(AuthManager::instance().login("rescue_op", "Rescue@123", err), "Login RESCUE_1122 operator");
    CHECK(!AgencyCoordinator::instance().acknowledgeShare(incId, "FIRE_DEPT", "wrong agency", err),
          "Cross-agency acknowledgement blocked");
    CHECK(AgencyCoordinator::instance().acknowledgeShare(incId, "RESCUE_1122", "Rescue team en route", err),
          ("RESCUE_1122 acknowledged share: " + err).c_str());

    // Copilot grounded query & safe prepared action
    auto copResp = EmergencyCopilot::instance().ask("Which incidents have not been assigned a vehicle?");
    CHECK(copResp.authorized, "Authenticated operator can query Copilot");
    CHECK(copResp.answerText.find("Fire") != std::string::npos, "Copilot grounded in actual Fire incident");
    CHECK(copResp.preparedAction.available && !copResp.preparedAction.userHasPermission,
          "AGENCY_OPERATOR cannot execute dispatch_vehicle prepared action");

    // Switch to FLEET_DISPATCHER and confirm prepared action
    CHECK(AuthManager::instance().login("natasha", "Natasha@123", err), "Login FLEET_DISPATCHER");
    copResp = EmergencyCopilot::instance().ask("Which incidents have not been assigned a vehicle?");
    CHECK(copResp.preparedAction.available && copResp.preparedAction.userHasPermission,
          "FLEET_DISPATCHER authorized for prepared vehicle dispatch");
    std::string execOut;
    CHECK(EmergencyCopilot::instance().executePreparedAction(copResp.preparedAction, execOut),
          ("Execute confirmed Copilot dispatch: " + execOut).c_str());

    auto timeline = AgencyCoordinator::instance().getTimelineForIncident(incId);
    CHECK(timeline.size() >= 2, "Coordination timeline recorded share & acknowledgement");

    AuthManager::instance().close();
    std::remove(dbFile.c_str());
    std::remove(vehFile.c_str());
    {
        std::ofstream out("data/incidents.txt", std::ios::trunc);
        out << origIncidentsContent;
    }
    loadIncidents();
    std::cout << "[PASS] Multi-Agency Coordination, Notification Dedup & Grounded Copilot\n";
    return 0;
}

int main(int argc, char* argv[]) {
    QCoreApplication app(argc, argv);
    int rc = 0;
    rc |= testSecurityAndRbac();
    rc |= testMultiAgencyNotificationsAndCopilot();
    if (rc == 0) {
        std::cout << "\nALL NATASHA PLATFORM TESTS PASSED!\n";
    }
    return rc;
}
