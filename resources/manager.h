#pragma once
#include "banker.h"
#include "common/shared_interfaces/resource_shelter_interface.h"
#include <QDate>
#include <QMap>
#include <QStringList>
class FleetDispatchManager;
namespace relief {
struct Site {
    QString id, name, agency, location, lat, lon;
};
struct Stock : Site {
    QString category, unit, description, expiry;
    int total = 0, minimum = 0, held = 0;
    bool active = true;
    bool expired() const;
    int available() const;
    QStringList warnings() const;
};
struct Shelter : Site {
    QString type, facilities, contact, mode = "Open";
    int capacity = 0, limit = 10000, occupied = 0;
    QString status() const;
    int space() const;
};
struct Request {
    int id = 0, incident = 0, vehicle = 0;
    QString shelter, status, delivery, destination, author;
    std::vector<SupplyLine> lines;
    QString manifest() const;
    bool held() const { return status == "Approved"; }
};
struct Snapshot {
    QMap<QString, Stock> stock;
    QMap<QString, Shelter> shelters;
    QMap<int, Request> orders;
    QList<QStringList> history;
    State state;
    QStringList clients, items;
    Verdict proposal(int order) const;
    QString explain(const Verdict &) const;
    QString incidentSummary(int id) const;
};
class Manager final : public IResourceShelterModule {
  public:
    static void initialize();
    static Snapshot read(bool history = false);
    static void save(const Stock &, bool edit = false);
    static void save(const Shelter &, bool edit = false);
    static void move(const QString &from, const QString &to, int people);
    static int submit(const ResourceAllocationRequest &);
    static void change(int id, const QString &action);
    static void dispatch(int id, FleetDispatchManager &);
    static void syncFleet(FleetDispatchManager &);
    static void refreshAlerts();
    static QString report(const QString &prompt, int incident = 0);
    bool requestShelterAndSupplies(const ResourceAllocationRequest &, std::string &status) override;
    std::string moduleName() const override { return "Resource & Shelter Management"; }
};
} // namespace relief
