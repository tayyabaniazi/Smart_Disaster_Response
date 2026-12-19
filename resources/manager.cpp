#include "manager.h"
#include "coordination/agency_coordinator.h"
#include "fleet/dispatch_manager.h"
#include "incident/incident.h"
#include "notifications/notification_center.h"
#include "security/auth_manager.h"
#include <QCoreApplication>
#include <QRegularExpression>
#include <QSqlError>
#include <QSqlQuery>
#include <QThread>
#include <cmath>
#include <stdexcept>
namespace relief {
namespace {
QString str(const std::string &s) { return QString::fromStdString(s); }
QString num(int x) { return QString::number(x); }
void check(bool ok, const QString &message) {
    if (!ok)
        throw std::runtime_error(message.toStdString());
}
AuthManager &auth() {
    check(QCoreApplication::instance() &&
              QThread::currentThread() == QCoreApplication::instance()->thread(),
          "Use the database owner thread.");
    return AuthManager::instance();
}
QSqlQuery sql(const QString &statement, QVariantList values = {}) {
    QSqlQuery q(auth().database());
    if (!q.prepare(statement))
        throw std::runtime_error(q.lastError().text().toStdString());
    for (auto &v : values)
        q.addBindValue(v);
    if (!q.exec())
        throw std::runtime_error(q.lastError().text().toStdString());
    return q;
}
// Keep permission checks, state reconstruction, writes and audit in one SQLite snapshot.
struct Transaction {
    bool done = false;
    explicit Transaction(bool write = true) { sql(write ? "BEGIN IMMEDIATE" : "BEGIN"); }
    void commit() {
        sql("COMMIT");
        done = true;
    }
    ~Transaction() {
        if (!done)
            auth().database().rollback();
    }
};
void permit(const char *key) {
    check(auth().hasPermission(key), "Your session or role does not permit this action.");
    auto u = auth().currentUser();
    check(sql("SELECT 1 FROM users WHERE id=? AND active=1 AND role=? AND agency_id=?",
              {u.id, str(AuthManager::roleToString(u.role)), str(u.agencyId)})
              .next(),
          "Account changed. Sign in again.");
}
bool visible(const QString &agency) { return auth().canAccessAgencyRecord(agency.toStdString()); }
void audit(QString agency, QString action, QString target, QString detail, int incident = 0) {
    auto u = auth().currentUser();
    sql("INSERT INTO rs_history(agency,actor,action,target,detail,incident) VALUES(?,?,?,?,?,?)",
        {agency, str(u.username), action, target, detail, incident});
    // Central timeline carries the reference only. Scoped views resolve the manifest.
    auth().recordAudit("RELIEF_" + action.toStdString(), target.toStdString(), "", agency.toStdString(),
                       "SUCCESS");
    if (incident)
        sql("INSERT INTO "
            "coordination_timeline(incident_id,actor_username,actor_role,actor_agency,event_type,"
            "details,timestamp) VALUES(?,?,?,?,?,?,datetime('now'))",
            {incident, str(u.username), str(AuthManager::roleToString(u.role)), str(u.agencyId),
             "Supplies", target + " " + action});
}
void validate(const Site &site) {
    check(QRegularExpression("^[A-Za-z0-9_-]{1,32}\\z").match(site.id).hasMatch(),
          "Use 1–32 letters, digits, hyphens or underscores for ID.");
    check(!site.name.trimmed().isEmpty() && !site.location.trimmed().isEmpty(),
          "Name and location are required.");
    check(visible(site.agency) &&
              sql("SELECT 1 FROM agencies WHERE agency_id=? AND active=1", {site.agency}).next(),
          "Choose an active, permitted agency.");
    if (!site.lat.isEmpty() || !site.lon.isEmpty()) {
        bool a, b;
        double lat = site.lat.toDouble(&a), lon = site.lon.toDouble(&b);
        check(a && b && std::abs(lat) <= 90 && std::abs(lon) <= 180,
              "Provide both coordinates in range or leave both blank.");
    }
}
bool allowed(const Incident &i) {
    return auth().canAccessAgencyRecord(i.agencyId,
                                        AgencyCoordinator::instance().getSharedAgencyIds(i.id));
}
Incident incidentFor(int id) {
    Incident i;
    check(id > 0 && getIncidentById(id, i) && allowed(i) && i.status != RESOLVED,
          "Select an accessible unresolved incident.");
    return i;
}
} // namespace
void Manager::initialize() {
    sql("PRAGMA foreign_keys=ON");
    Transaction tx;
    sql("CREATE TABLE IF NOT EXISTS rs_stock(id TEXT PRIMARY KEY,name TEXT NOT NULL,agency TEXT "
        "REFERENCES agencies(agency_id),location TEXT,lat TEXT,lon TEXT,category TEXT,unit "
        "TEXT,description TEXT,expiry TEXT,total INTEGER CHECK(total>=0),minimum INTEGER "
        "CHECK(minimum>=0),active INTEGER CHECK(active IN(0,1)))");
    sql("CREATE TABLE IF NOT EXISTS rs_shelters(id TEXT PRIMARY KEY,name TEXT NOT NULL,agency TEXT "
        "REFERENCES agencies(agency_id),location TEXT,lat TEXT,lon TEXT,type TEXT,facilities "
        "TEXT,contact TEXT,mode TEXT CHECK(mode IN('Open','Temporarily closed','Under "
        "maintenance')),capacity INTEGER CHECK(capacity>0),quota INTEGER CHECK(quota>0),occupied "
        "INTEGER DEFAULT 0 CHECK(occupied BETWEEN 0 AND capacity))");
    sql("CREATE TABLE IF NOT EXISTS rs_requests(id INTEGER PRIMARY KEY AUTOINCREMENT,shelter TEXT "
        "REFERENCES rs_shelters(id),incident INTEGER CHECK(incident>=0),author TEXT,status TEXT DEFAULT "
        "'Pending' CHECK(status IN('Pending','Approved','Cancelled','Rejected','Released')),delivery "
        "TEXT DEFAULT 'None',vehicle INTEGER DEFAULT 0,destination TEXT)");
    sql("CREATE UNIQUE INDEX IF NOT EXISTS rs_pending ON rs_requests(shelter) WHERE status='Pending'");
    sql("CREATE TABLE IF NOT EXISTS rs_lines(request INTEGER REFERENCES rs_requests(id),resource TEXT "
        "REFERENCES rs_stock(id),units INTEGER CHECK(units>=0),maximum INTEGER CHECK(maximum>0 AND "
        "maximum>=units),PRIMARY KEY(request,resource))");
    sql("CREATE TABLE IF NOT EXISTS rs_history(id INTEGER PRIMARY KEY,at TEXT DEFAULT "
        "CURRENT_TIMESTAMP,agency TEXT,actor TEXT,action TEXT,target TEXT,detail TEXT,incident "
        "INTEGER)");
    tx.commit();
}
bool Stock::expired() const {
    return !expiry.isEmpty() && QDate::fromString(expiry, Qt::ISODate) < QDate::currentDate();
}
int Stock::available() const { return active && !expired() ? total - held : 0; }
QStringList Stock::warnings() const {
    QStringList out;
    if (!active)
        return out;
    if (expired())
        out << "Expired • replace stock";
    else {
        if (!available())
            out << "Out of stock • restock";
        else if (available() <= minimum)
            out << "Low stock • restock";
        if (!expiry.isEmpty() &&
            QDate::fromString(expiry, Qt::ISODate) <= QDate::currentDate().addDays(30))
            out << "Expiring • rotate stock";
    }
    return out;
}
QString Shelter::status() const {
    return mode != "Open"         ? mode
           : occupied == capacity ? "Full"
           : occupied             ? "Partially occupied"
                                  : "Available";
}
int Shelter::space() const { return mode == "Open" ? capacity - occupied : 0; }
QString Request::manifest() const {
    QStringList parts;
    for (auto &l : lines)
        parts << str(l.resourceId) + " × " + num(l.units) + " (max " + num(l.maximum) + ")";
    return parts.join(", ");
}
QString Snapshot::incidentSummary(int id) const {
    QStringList rows;
    for (auto &r : orders)
        if (r.incident == id)
            rows << "#" + num(r.id) + " " + r.shelter + " • " + r.status + " • " + r.manifest() + " • " +
                        r.delivery;
    return rows.join("\n");
}
namespace {
Site site(QSqlQuery &q) {
    return {q.value(0).toString(), q.value(1).toString(), q.value(2).toString(),
            q.value(3).toString(), q.value(4).toString(), q.value(5).toString()};
}
// Only current reservations count against inventory. Claims remain constant
// across installments until the last active line for that resource closes.
void build(Snapshot &d) {
    for (const auto &r : d.orders)
        if ((r.held() || r.status == "Pending") && !d.clients.contains(r.shelter))
            d.clients << r.shelter;
    d.clients.sort();
    d.items = d.stock.keys();
    State &s = d.state;
    s.maximum = s.allocation = s.pending = Matrix(d.clients.size(), Units(d.items.size()));
    for (auto &r : d.orders) {
        if (!r.held() && r.status != "Pending")
            continue;
        int i = d.clients.indexOf(r.shelter);
        for (auto &l : r.lines) {
            QString key = str(l.resourceId);
            int j = d.items.indexOf(key);
            check(j >= 0 && d.stock[key].agency == d.shelters[r.shelter].agency,
                  "Invalid resource link.");
            int &m = s.maximum[i][j];
            check(m == 0 || m == l.maximum, "Keep the existing maximum claim until release.");
            m = l.maximum;
            if (r.held()) {
                auto &a = d.stock[key];
                check(l.units <= a.total - a.held, "Allocated stock exceeds inventory.");
                a.held += l.units;
                s.allocation[i][j] += l.units;
            } else
                s.pending[i][j] = l.units;
        }
    }
    for (auto &a : d.stock)
        s.available.push_back(a.available());
    for (int i = 0; i < d.clients.size(); i++) {
        long long sum = 0;
        for (int j = 0; j < d.items.size(); j++) {
            sum += s.maximum[i][j];
            check(s.pending[i][j] <= s.maximum[i][j] - s.allocation[i][j],
                  "Request exceeds remaining need for " + d.items[j]);
        }
        check(sum <= d.shelters[d.clients[i]].limit,
              "Combined maximum claims exceed the shelter limit.");
    }
}
Snapshot load(bool history = false) {
    permit("view_dashboard");
    Snapshot d;
    auto q = sql("SELECT * FROM rs_stock ORDER BY id");
    while (q.next()) {
        Stock a;
        static_cast<Site &>(a) = site(q);
        if (!visible(a.agency))
            continue;
        a.category = q.value(6).toString();
        a.unit = q.value(7).toString();
        a.description = q.value(8).toString();
        a.expiry = q.value(9).toString();
        a.total = q.value(10).toInt();
        a.minimum = q.value(11).toInt();
        a.active = q.value(12).toBool();
        d.stock.insert(a.id, a);
    }
    q = sql("SELECT * FROM rs_shelters ORDER BY id");
    while (q.next()) {
        Shelter a;
        static_cast<Site &>(a) = site(q);
        if (!visible(a.agency))
            continue;
        a.type = q.value(6).toString();
        a.facilities = q.value(7).toString();
        a.contact = q.value(8).toString();
        a.mode = q.value(9).toString();
        a.capacity = q.value(10).toInt();
        a.limit = q.value(11).toInt();
        a.occupied = q.value(12).toInt();
        d.shelters.insert(a.id, a);
    }
    q = sql(
        "SELECT "
        "r.id,r.incident,r.vehicle,r.shelter,r.status,r.delivery,r.destination,r.author,l.resource,l."
        "units,l.maximum FROM rs_requests r JOIN rs_lines l ON r.id=l.request ORDER BY r.id,l.resource");
    while (q.next()) {
        if (!d.shelters.contains(q.value(3).toString()))
            continue;
        int id = q.value(0).toInt();
        if (!d.orders.contains(id))
            d.orders.insert(id, {id,
                                 q.value(1).toInt(),
                                 q.value(2).toInt(),
                                 q.value(3).toString(),
                                 q.value(4).toString(),
                                 q.value(5).toString(),
                                 q.value(6).toString(),
                                 q.value(7).toString(),
                                 {}});
        d.orders[id].lines.push_back(
            {q.value(8).toString().toStdString(), q.value(9).toInt(), q.value(10).toInt()});
    }
    if (history) {
        q = sql("SELECT at,actor,agency,action,target,detail,incident FROM rs_history ORDER BY id DESC");
        while (q.next())
            if (visible(q.value(2).toString())) {
                QStringList row;
                for (int i = 0; i < 7; i++)
                    row << q.value(i).toString();
                d.history << row;
            }
    }
    build(d);
    return d;
}
void alerts(const Snapshot &d) {
    for (const auto &a : d.stock) {
        auto warnings = a.warnings();
        for (QString kind : QStringList{"Expired", "Expiring", "Low", "Out"}) {
            QString key = "rs/" + a.id + "/" + kind;
            QString message = warnings.filter(kind).value(0);
            if (message.isEmpty()) {
                sql("UPDATE notifications SET dedup_key=NULL,is_read=1 WHERE dedup_key=?", {key});
            } else if (!sql("SELECT 1 FROM notifications WHERE dedup_key=?", {key}).next()) {
                check(NotificationCenter::instance().pushNotification(
                          key.toStdString(), "Warning", "RESOURCES",
                          kind.toStdString() + " inventory alert",
                          (a.id + " • " + a.name + " • " + message).toStdString(),
                          a.agency.toStdString()),
                      "Could not record stock alert.");
            }
        }
    }
}
} // namespace
Snapshot Manager::read(bool history) {
    Transaction tx(false);
    auto d = load(history);
    tx.commit();
    return d;
}
void Manager::refreshAlerts() {
    Transaction tx;
    alerts(load());
    tx.commit();
}
void Manager::save(const Stock &a, bool edit) {
    Transaction tx;
    permit("manage_stock");
    validate(a);
    check(!a.category.trimmed().isEmpty() && !a.unit.trimmed().isEmpty(),
          "Category and unit are required.");
    check(a.total >= 0 && a.minimum >= 0, "Stock and threshold cannot be negative.");
    check(a.expiry.isEmpty() ||
              QDate::fromString(a.expiry, Qt::ISODate).toString(Qt::ISODate) == a.expiry,
          "Use YYYY-MM-DD for expiry.");
    auto before = load();
    auto old = before.stock.value(a.id);
    QVariantList args{a.name,        a.agency, a.location, a.lat,     a.lon,         a.category, a.unit,
                      a.description, a.expiry, a.total,    a.minimum, int(a.active), a.id};
    if (edit) {
        check(old.agency == a.agency, "Unknown resource or agency change.");
        check(a.total >= old.held, "Return allocations before reducing stock.");
        int j = before.items.indexOf(a.id);
        for (auto &m : before.state.maximum)
            if (m[j]) {
                check(a.active && a.unit == old.unit && a.total >= m[j] && a.expiry == old.expiry,
                      "Keep active claims covered and preserve unit and expiry.");
            }
        sql("UPDATE rs_stock SET "
            "name=?,agency=?,location=?,lat=?,lon=?,category=?,unit=?,description=?,expiry=?,total=?,"
            "minimum=?,active=? WHERE id=?",
            args);
    } else {
        check(!sql("SELECT 1 FROM rs_stock WHERE id=?", {a.id}).next(), "Resource ID already used.");
        sql("INSERT INTO "
            "rs_stock(name,agency,location,lat,lon,category,unit,description,expiry,total,minimum,"
            "active,id) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?)",
            args);
    }
    auto after = load();
    if (edit && a.total < old.total)
        check(safety(after.state).safe, "Stock decrease would be unsafe.");
    audit(a.agency, edit ? "Update stock" : "Register stock", a.id,
          a.name + " • " + num(old.total) + " → " + num(a.total) + " " + a.unit + " • " + a.location +
              (a.active ? "" : " • inactive"));
    alerts(after);
    tx.commit();
}
void Manager::save(const Shelter &a, bool edit) {
    Transaction tx;
    permit("manage_shelters");
    validate(a);
    check(!a.type.trimmed().isEmpty() && !a.contact.trimmed().isEmpty(),
          "Type and contact are required.");
    check(a.capacity > 0 && a.limit > 0 && a.occupied >= 0 && a.occupied <= a.capacity,
          "Invalid occupancy, capacity or claim limit.");
    check(QStringList{"Open", "Temporarily closed", "Under maintenance"}.contains(a.mode),
          "Invalid shelter status.");
    QVariantList args{a.name,       a.agency,  a.location, a.lat,      a.lon,   a.type,
                      a.facilities, a.contact, a.mode,     a.capacity, a.limit, a.id};
    if (edit) {
        auto old = load().shelters.value(a.id);
        check(old.agency == a.agency && old.occupied <= a.capacity,
              "Invalid agency or capacity below occupancy.");
        sql("UPDATE rs_shelters SET "
            "name=?,agency=?,location=?,lat=?,lon=?,type=?,facilities=?,contact=?,mode=?,capacity=?,"
            "quota=? WHERE id=?",
            args);
        load();
    } else {
        check(!sql("SELECT 1 FROM rs_shelters WHERE id=?", {a.id}).next(), "Shelter ID already used.");
        check(a.occupied == 0 || a.mode == "Open", "Closed shelters cannot admit groups.");
        args << a.occupied;
        sql("INSERT INTO "
            "rs_shelters(name,agency,location,lat,lon,type,facilities,contact,mode,capacity,quota,id,"
            "occupied) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?)",
            args);
    }
    audit(a.agency, edit ? "Update shelter" : "Register shelter", a.id,
          a.name + " • " + a.mode + " • capacity " + num(a.capacity) + " • limit " + num(a.limit) +
              (edit ? "" : " • present " + num(a.occupied)));
    tx.commit();
}
void Manager::move(const QString &from, const QString &to, int people) {
    Transaction tx;
    permit("manage_shelters");
    check(people > 0 && from != to, "Select distinct locations and a positive group size.");
    auto d = load();
    auto a = d.shelters.value(from), b = d.shelters.value(to);
    if (!from.isEmpty()) {
        check(a.occupied >= people, "Departure exceeds current occupancy.");
        sql("UPDATE rs_shelters SET occupied=occupied-? WHERE id=?", {people, from});
        audit(a.agency, "Departure", from, num(people) + " → " + (to.isEmpty() ? "Outside" : to));
    }
    if (!to.isEmpty()) {
        check(b.space() >= people, "Shelter closed or insufficient space.");
        check(from.isEmpty() || a.agency == b.agency, "Transfer within one agency.");
        sql("UPDATE rs_shelters SET occupied=occupied+? WHERE id=?", {people, to});
        audit(b.agency, "Arrival", to, num(people) + " from " + (from.isEmpty() ? "Outside" : from));
    }
    tx.commit();
}
QString Snapshot::explain(const Verdict &v) const {
    QStringList names;
    for (int i : v.sequence)
        names << clients.at(i);
    return str(v.reason) + (names.isEmpty() ? QString() : " • " + names.join(" → "));
}
Verdict Snapshot::proposal(int id) const {
    auto r = orders.value(id);
    check(r.status == "Pending", "Select a pending request.");
    Incident incident;
    if (r.incident && (!getIncidentById(r.incident, incident) || incident.status == RESOLVED))
        return {false, {}, "Incident unavailable or resolved"};
    if (shelters.value(r.shelter).mode != "Open")
        return {false, {}, "Shelter closed"};
    int i = clients.indexOf(r.shelter);
    return simulate(state, i, state.pending.at(i));
}
int Manager::submit(const ResourceAllocationRequest &input) {
    Transaction tx;
    permit("request_supplies");
    auto d = load();
    auto s = d.shelters.value(str(input.shelterId));
    check(!s.id.isEmpty() && s.mode == "Open", "Select an accessible open shelter.");
    if (input.incidentId) {
        auto incident = incidentFor(input.incidentId);
        auto shared = AgencyCoordinator::instance().getSharedAgencyIds(incident.id);
        check(str(incident.agencyId) == s.agency ||
                  std::find(shared.begin(), shared.end(), s.agency.toStdString()) != shared.end(),
              "Share the incident with the shelter agency first.");
    }
    for (auto &r : d.orders)
        check(r.shelter != s.id || r.status != "Pending", "Review or cancel the pending request first.");
    int id = sql("INSERT INTO rs_requests(shelter,incident,author) VALUES(?,?,?)",
                 {s.id, input.incidentId, str(auth().currentUser().username)})
                 .lastInsertId()
                 .toInt();
    bool positive = false;
    QStringList seen;
    for (auto &l : input.supplies) {
        check(!seen.contains(str(l.resourceId)), "Enter one line per resource.");
        seen << str(l.resourceId);
        auto a = d.stock.value(str(l.resourceId));
        check(a.agency == s.agency && a.active && !a.expired(),
              "Choose active, unexpired stock from the shelter agency.");
        check(l.units >= 0 && l.maximum > 0 && l.maximum <= a.total && l.units <= l.maximum,
              "Maximum must cover units and fit total inventory.");
        positive |= l.units > 0;
        sql("INSERT INTO rs_lines VALUES(?,?,?,?)", {id, a.id, l.units, l.maximum});
    }
    check(positive, "Request at least one unit.");
    auto after = load();
    audit(s.agency, "Pending", "Request #" + num(id),
          s.id + " • " + after.orders[id].manifest() + " • " + str(after.proposal(id).reason),
          input.incidentId);
    tx.commit();
    return id;
}
bool Manager::requestShelterAndSupplies(const ResourceAllocationRequest &input, std::string &status) {
    try {
        int id = submit(input);
        status = "Pending request #" + std::to_string(id);
        return true;
    } catch (const std::exception &e) {
        status = e.what();
        return false;
    }
}
void Manager::change(int id, const QString &action) {
    Transaction tx;
    auto d = load();
    auto r = d.orders.value(id);
    check(r.id > 0, "Unknown request.");
    QString info = r.shelter + " • " + r.manifest();
    if (action == "Delivered") {
        permit("receive_supplies");
        check(r.held() && r.delivery == "In transit", "This order is not in transit.");
        sql("UPDATE rs_requests SET delivery='Delivered' WHERE id=?", {id});
    } else {
        if (action == "Released") {
            permit("manage_stock");
            check(r.held() && (r.delivery == "None" || r.delivery == "Delivered"),
                  "Only approved stock outside transit can be returned.");
        } else {
            check(r.status == "Pending", "This request has already been reviewed.");
            if (action == "Cancelled") {
                permit("request_supplies");
                check(r.author == str(auth().currentUser().username) ||
                          auth().hasPermission("approve_supplies"),
                      "Only the requester or commander may cancel.");
            } else {
                permit("approve_supplies");
                check(action == "Approved" || action == "Rejected", "Unknown decision.");
                auto result = d.proposal(id);
                info += " • " + str(result.reason);
                if (action == "Approved") {
                    if (r.incident)
                        incidentFor(r.incident);
                    check(result.safe, d.explain(result));
                }
            }
        }
        sql("UPDATE rs_requests SET status=? WHERE id=?", {action, id});
        alerts(load());
    }
    audit(d.shelters[r.shelter].agency, action, "Request #" + num(id), info, r.incident);
    tx.commit();
}
namespace {
std::string ticket(int id) { return "Supply delivery #" + std::to_string(id); }
void assigned(const Request &r, QString agency, int vehicle, QString destination) {
    QString state = vehicle ? "In transit" : "Queued";
    sql("UPDATE rs_requests SET vehicle=?,delivery=?,destination=? WHERE id=?",
        {vehicle, state, destination, r.id});
    audit(agency, state, "Request #" + num(r.id),
          destination + " • vehicle " + num(vehicle) + " • " + r.manifest(), r.incident);
}
} // namespace
void Manager::dispatch(int id, FleetDispatchManager &fleet) {
    Transaction tx;
    permit("dispatch_vehicle");
    auto d = load();
    auto r = d.orders.value(id);
    check(r.held() && (r.delivery == "None" || r.delivery == "Queued"),
          "Select an approved, undispatched request.");
    // Fleet queues are process-local. A dispatcher can explicitly requeue an
    // orphan after restart, but cannot submit a second live ticket.
    for (auto &h : fleet.getDispatchHistory())
        check(h.incidentType != ticket(id), "Already sent to Fleet. Refresh or retry in Fleet.");
    for (auto &h : fleet.getPendingQueue())
        check(h.incidentType != ticket(id), "Already in Fleet's waiting queue.");
    auto inc = incidentFor(r.incident);
    auto s = d.shelters[r.shelter];
    check(s.mode == "Open", "Shelter closed.");
    IncomingDispatchRequest result;
    fleet.dispatchIncidentRequest(inc.id, ticket(id), s.location.toStdString(),
                                  getPriorityName(inc.priority), "Rescue", result);
    assigned(r, s.agency, result.assignedVehicleId, s.location);
    tx.commit();
}
void Manager::syncFleet(FleetDispatchManager &fleet) {
    // Retry dispatches receive a new Fleet ID. Our ticket remains stable.
    auto history = fleet.getDispatchHistory();
    if (history.empty())
        return;
    Transaction tx;
    auto d = load();
    for (auto &r : d.orders)
        if (r.delivery == "Queued") {
            for (auto &h : history)
                if (h.assignedVehicleId && h.incidentId == r.incident &&
                    h.incidentType == ticket(r.id) && str(h.location) == r.destination) {
                    assigned(r, d.shelters[r.shelter].agency, h.assignedVehicleId, r.destination);
                    break;
                }
        }
    tx.commit();
}
QString Manager::report(const QString &prompt, int incident) {
    auto d = read();
    auto p = prompt.toLower();
    QStringList out;
    if (p.contains("safe") || p.contains("banker"))
        out << d.explain(safety(d.state));
    if (p.contains("request") || p.contains("pending")) {
        for (auto &r : d.orders)
            if (r.status == "Pending" && (!incident || incident == r.incident))
                out << "#" + num(r.id) + " • " + r.shelter + " • " + r.manifest() + " • " +
                           d.explain(d.proposal(r.id));
        if (out.empty())
            out << "No pending requests in scope.";
    }
    if (p.contains("shelter") || p.contains("capacity") || p.contains("people")) {
        auto count = QRegularExpression("(?:another|receive|for|accept)\\s+(\\d+)").match(p);
        bool water = p.contains("water");
        for (auto &s : d.shelters) {
            if (water) {
                for (auto &r : d.orders)
                    if (r.shelter == s.id && r.status == "Pending")
                        for (auto &l : r.lines)
                            if (l.units > 0 &&
                                d.stock[str(l.resourceId)].name.contains("water", Qt::CaseInsensitive))
                                out << s.name + " • " + num(l.units) + " water units requested";
            } else {
                QString answer = s.name + " (" + s.id + ") • " + s.status() + " • " + num(s.space()) +
                                 " places available";
                if (count.hasMatch())
                    answer += s.space() >= count.captured(1).toLongLong() ? " • Yes" : " • No";
                out << answer;
            }
        }
        if (water)
            out << "Only pending water requests are known. Consumption is not tracked.";
    }
    if (p.contains("stock") || p.contains("low") || p.contains("resource") || p.contains("supplies")) {
        for (auto &a : d.stock)
            if (a.active && (!(p.contains("low") || p.contains("running out")) || !a.warnings().empty()))
                out << a.name + " (" + a.id + ") • " + num(a.available()) + " " + a.unit +
                           " available " + a.warnings().join(", ");
    }
    return out.empty() ? "No matching records in your agency scope." : out.join("\n");
}
} // namespace relief
