#include "coordination/agency_coordinator.h"
#include "copilot/emergency_copilot.h"
#include "fleet/dispatch_manager.h"
#include "gui/command_map_panel.h"
#include "notifications/notification_center.h"
#include "resources/manager.h"
#include "security/auth_manager.h"
#include <QCoreApplication>
#include <QProcess>
#include <QTemporaryDir>
#include <cassert>
#include <thread>
using namespace relief;
template <class F> void reject(F f) {
    try {
        f();
        assert(false);
    } catch (const std::runtime_error &e) {
        assert(*e.what());
    }
}
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    if (argc == 3 && QString(argv[1]) == "--arrive") {
        auto &session = AuthManager::instance();
        std::string error;
        assert(session.initialize(argv[2]) && session.login("shelter_test", "Test@1234", error));
        int result = 0;
        try {
            Manager::move("", "A", 2);
        } catch (const std::runtime_error &e) {
            assert(QString(e.what()).contains("insufficient space"));
            result = 1;
        }
        session.close();
        return result;
    }
    QTemporaryDir tmp;
    auto &auth = AuthManager::instance();
    auto file = tmp.filePath("test.db").toStdString();
    assert(tmp.isValid() && auth.initialize(file));
    Manager::initialize();
    setIncidentsDataFile(tmp.filePath("incidents").toStdString());
    setVehiclesDataFile(tmp.filePath("fleet").toStdString());
    std::string err;
    auto login = [&](std::string name, std::string password) {
        assert(auth.login(name, password, err));
    };
    login("admin", "Admin@1234");
    assert(auth.createUser("stock_test", "test1@example.org", "Test@1234", "Test@1234",
                           UserRole::RESOURCE_MANAGER, "EOC_CENTRAL", err));
    assert(auth.createUser("shelter_test", "test2@example.org", "Test@1234", "Test@1234",
                           UserRole::SHELTER_MANAGER, "EOC_CENTRAL", err));
    login("stock_test", "Test@1234");
    Stock a;
    a.id = "W";
    a.name = "Water";
    a.location = "Hub";
    a.agency = "EOC_CENTRAL";
    a.category = "Drinks";
    a.unit = "bottles";
    a.total = 10;
    a.minimum = 4;
    Manager::save(a);
    reject([&] { Manager::save(a); });
    a.total = -1;
    reject([&] { Manager::save(a, true); });
    a.total = 12;
    Manager::save(a, true);
    a.total = 10;
    Manager::save(a, true);
    a.expiry = "bad";
    reject([&] { Manager::save(a, true); });
    a.expiry.clear();
    Stock b = a;
    b.id = "F";
    b.name = "Food";
    b.unit = "boxes";
    Manager::save(b);
    Shelter s;
    s.id = "A";
    s.name = "Hall";
    s.agency = a.agency;
    s.location = "East";
    s.capacity = 20;
    s.contact = "Desk";
    s.type = "School";
    s.lat = "33.4";
    s.lon = "73";
    reject([&] { Manager::save(s); });
    login("shelter_test", "Test@1234");
    reject([&] { Manager::save(a, true); });
    Manager::save(s);
    reject([&] { Manager::save(s); });
    s.id = "B";
    s.lat = "91";
    reject([&] { Manager::save(s); });
    s.lat.clear();
    s.lon.clear();
    s.limit = 9;
    Manager::save(s);
    Manager::move("", "A", 20);
    reject([] { Manager::move("", "A", 1); });
    Manager::move("A", "B", 3);
    s.capacity = 2;
    reject([&] { Manager::save(s, true); });
    s.capacity = 20;
    s.mode = "Temporarily closed";
    Manager::save(s, true);
    reject([] { Manager::move("A", "B", 1); });
    assert(Manager::read().shelters["A"].occupied == 17);
    Manager::move("B", "", 1);
    s.mode = "Open";
    Manager::save(s, true);
    auto markers = InteractiveMapCanvas::reliefLocations();
    assert(markers.size() == 1 && markers[0].category.find("17/20") != std::string::npos);
    std::thread other([] { reject([] { Manager::move("", "A", 1); }); });
    other.join();
    Incident inc;
    inc.type = "Flood";
    inc.location = "East";
    inc.description = "Flooding near school building";
    int incident;
    assert(addIncidentRecord(inc, &incident));
    ResourceAllocationRequest req;
    req.incidentId = incident;
    req.shelterId = "A";
    req.supplies = {{"W", 6, 9}, {"F", 1, 1}};
    auto first = Manager::submit(req);
    reject([&] { Manager::submit(req); });
    assert(Manager::read().stock["W"].available() == 10);
    assert(analyze(Manager::read().state).edges.size() == 2);
    reject([&] { Manager::change(first, "Approved"); });
    login("commander", "Cmdr@1234");
    Manager::change(first, "Approved");
    reject([&] { Manager::change(first, "Approved"); });
    auto d = Manager::read();
    assert(d.stock["W"].held == 6 && d.stock["F"].held == 1 &&
           d.incidentSummary(incident).contains("Approved"));
    assert(!AgencyCoordinator::instance().getTimelineForIncident(incident).empty());
    Manager::refreshAlerts();
    Manager::refreshAlerts();
    assert(NotificationCenter::instance().listNotifications().size() == 1);
    assert(EmergencyCopilot::instance().ask("Which resources are low?").answerText.find("Water") !=
           std::string::npos);
    req.supplies = {{"W", 4, 9}};
    reject([&] { Manager::submit(req); });
    req.shelterId = "B";
    req.supplies = {{"W", 2, 9}, {"F", 1, 2}};
    reject([&] { Manager::submit(req); });
    req.supplies = {{"W", 2, 9}};
    auto second = Manager::submit(req);
    assert(!Manager::read().proposal(second).safe);
    reject([&] { Manager::change(second, "Approved"); });
    assert(Manager::read().stock["W"].available() == 4);
    Manager::change(second, "Rejected");
    req.supplies = {{"W", 1, 4}};
    int third = Manager::submit(req);
    Manager::change(third, "Cancelled");
    assert(analyze(Manager::read().state).edges.size() == 2);
    FleetDispatchManager fleet;
    Manager::dispatch(first, fleet);
    assert(Manager::read().orders[first].delivery == "Queued");
    reject([&] { Manager::dispatch(first, fleet); });
    assert(fleet.getPendingQueue().size() == 1);
    Vehicle v;
    v.type = "Rescue";
    v.location = "East";
    assert(addVehicleRecord(v));
    assert(fleet.retryWaitingRequests() == 1);
    Manager::syncFleet(fleet);
    assert(Manager::read().orders[first].vehicle > 0);
    reject([&] { Manager::dispatch(first, fleet); });
    Manager::change(first, "Delivered");
    login("rescue_op", "Rescue@123");
    for (auto &item : auth.getAuditLogs())
        assert(item.action.rfind("RELIEF_", 0) != 0);
    assert(NotificationCenter::instance().listNotifications().empty());
    assert(Manager::read(true).history.empty() && InteractiveMapCanvas::reliefLocations().empty());
    assert(EmergencyCopilot::instance().ask("Which resources are low?").answerText.find("Water") ==
           std::string::npos);
    reject([&] { Manager::submit(req); });
    login("viewer", "Viewer@123");
    reject([&] { Manager::move("A", "", 1); });
    reject([&] { Manager::submit(req); });
    login("stock_test", "Test@1234");
    a.total = 5;
    reject([&] { Manager::save(a, true); });
    Manager::change(first, "Released");
    reject([&] { Manager::change(first, "Released"); });
    assert(analyze(Manager::read().state).edges.empty());
    b.expiry = QDate::currentDate().addDays(-1).toString(Qt::ISODate);
    Manager::save(b, true);
    assert(Manager::read().stock["F"].available() == 0);
    req.supplies = {{"F", 1, 1}};
    reject([&] { Manager::submit(req); });
    b.expiry = QDate::currentDate().addDays(10).toString(Qt::ISODate);
    Manager::save(b, true);
    assert(Manager::read().stock["F"].warnings().first().startsWith("Expiring"));
    b.active = false;
    Manager::save(b, true);
    assert(!Manager::read().stock["F"].active);
    auth.close();
    assert(auth.initialize(file));
    Manager::initialize();
    login("admin", "Admin@1234");
    d = Manager::read(true);
    assert(d.stock["W"].available() == 10 && d.shelters["B"].occupied == 2 && d.history.size() > 10);
    // Three open beds. Only one of two competing groups of two can enter.
    QProcess left, right;
    for (QProcess *child : {&left, &right})
        child->start(app.applicationFilePath(), {"--arrive", QString::fromStdString(file)});
    for (QProcess *child : {&left, &right})
        assert(child->waitForFinished() && child->exitStatus() == QProcess::NormalExit);
    assert(left.exitCode() + right.exitCode() == 1 && Manager::read().shelters["A"].occupied == 19);
    auth.close();
    cout
        << "[PASS] Inventory, occupancy, requests, agency isolation, incident, map, Copilot and Fleet\n";
}
