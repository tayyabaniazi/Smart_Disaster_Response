#include "agency_coordinator.h"
#include "../incident/incident.h"
#include "../notifications/notification_center.h"
#include "../security/auth_manager.h"

#include <QDateTime>
#include <QSqlError>
#include <QSqlQuery>
#include <QVariant>

namespace {
std::string trimCoord(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}
}  // namespace

AgencyCoordinator& AgencyCoordinator::instance() {
    static AgencyCoordinator inst;
    return inst;
}

bool AgencyCoordinator::createAgency(const std::string& agencyId,
                                     const std::string& name,
                                     const std::string& agencyType,
                                     const std::string& contactInfo,
                                     std::string& errOut) {
    if (!AuthManager::instance().hasPermission("manage_agencies")) {
        errOut = "Permission denied: SUPER_ADMIN required to configure agencies.";
        AuthManager::instance().recordAudit("CREATE_AGENCY", "agency:" + agencyId, "", "", "DENIED");
        return false;
    }
    std::string id = trimCoord(agencyId);
    std::string nm = trimCoord(name);
    std::string tp = trimCoord(agencyType);
    if (id.empty() || nm.empty() || tp.empty()) {
        errOut = "Agency ID, name, and type are required.";
        return false;
    }

    QSqlQuery q(AuthManager::instance().database());
    q.prepare("INSERT INTO agencies (agency_id, name, agency_type, contact_info, active, created_at) VALUES (?, ?, ?, ?, 1, ?)");
    q.addBindValue(QString::fromStdString(id));
    q.addBindValue(QString::fromStdString(nm));
    q.addBindValue(QString::fromStdString(tp));
    q.addBindValue(QString::fromStdString(trimCoord(contactInfo)));
    q.addBindValue(QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss"));

    if (!q.exec()) {
        errOut = "Unable to add agency (ID may already exist): " + q.lastError().text().toStdString();
        return false;
    }
    AuthManager::instance().recordAudit("CREATE_AGENCY", "agency:" + id, "", nm + " (" + tp + ")", "SUCCESS");
    return true;
}

std::vector<AgencyRecord> AgencyCoordinator::listAgencies() const {
    std::vector<AgencyRecord> list;
    if (!AuthManager::instance().isInitialized()) return list;
    QSqlQuery q(AuthManager::instance().database());
    if (!q.exec("SELECT agency_id, name, agency_type, contact_info, active, created_at FROM agencies ORDER BY agency_id ASC")) {
        return list;
    }
    while (q.next()) {
        AgencyRecord a;
        a.agencyId = q.value(0).toString().toStdString();
        a.name = q.value(1).toString().toStdString();
        a.agencyType = q.value(2).toString().toStdString();
        a.contactInfo = q.value(3).toString().toStdString();
        a.active = q.value(4).toInt() != 0;
        a.createdAt = q.value(5).toString().toStdString();
        list.push_back(a);
    }
    return list;
}

void AgencyCoordinator::appendTimelineInternal(int incidentId,
                                               const std::string& eventType,
                                               const std::string& details) {
    if (!AuthManager::instance().isInitialized()) return;
    UserAccount u = AuthManager::instance().currentUser();
    QSqlQuery q(AuthManager::instance().database());
    q.prepare(
        "INSERT INTO coordination_timeline (incident_id, actor_username, actor_role, actor_agency, event_type, details, timestamp) "
        "VALUES (?, ?, ?, ?, ?, ?, ?)"
    );
    q.addBindValue(incidentId);
    q.addBindValue(QString::fromStdString(u.username.empty() ? "system" : u.username));
    q.addBindValue(QString::fromStdString(u.username.empty() ? "SYSTEM" : AuthManager::roleToString(u.role)));
    q.addBindValue(QString::fromStdString(u.agencyId.empty() ? "EOC_CENTRAL" : u.agencyId));
    q.addBindValue(QString::fromStdString(eventType));
    q.addBindValue(QString::fromStdString(details));
    q.addBindValue(QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss"));
    q.exec();
}

bool AgencyCoordinator::shareIncidentWithAgency(int incidentId,
                                                const std::string& ownerAgency,
                                                const std::string& targetAgency,
                                                const std::string& assistanceRequest,
                                                std::string& errOut) {
    if (!AuthManager::instance().hasPermission("share_incident")) {
        errOut = "Permission denied: your role cannot share incidents between agencies.";
        AuthManager::instance().recordAudit("SHARE_INCIDENT", "incident:" + std::to_string(incidentId), "", targetAgency, "DENIED");
        return false;
    }

    const Incident* all = getIncidents();
    int cnt = getIncidentCount();
    bool exists = false;
    for (int i = 0; i < cnt; i++) {
        if (all[i].id == incidentId) { exists = true; break; }
    }
    if (!exists) {
        errOut = "Incident #" + std::to_string(incidentId) + " does not exist.";
        return false;
    }
    if (trimCoord(targetAgency).empty()) {
        errOut = "Target agency is required.";
        return false;
    }

    UserAccount u = AuthManager::instance().currentUser();
    std::string nowStr = QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss").toStdString();
    std::string req = trimCoord(assistanceRequest).empty() ? "Operational coordination requested" : trimCoord(assistanceRequest);

    QSqlQuery q(AuthManager::instance().database());
    q.prepare(
        "INSERT INTO incident_shares (incident_id, owner_agency, target_agency, status, assistance_request, shared_by, created_at) "
        "VALUES (?, ?, ?, 'Shared', ?, ?, ?) "
        "ON CONFLICT(incident_id, target_agency) DO UPDATE SET assistance_request=excluded.assistance_request"
    );
    q.addBindValue(incidentId);
    q.addBindValue(QString::fromStdString(ownerAgency.empty() ? "EOC_CENTRAL" : ownerAgency));
    q.addBindValue(QString::fromStdString(targetAgency));
    q.addBindValue(QString::fromStdString(req));
    q.addBindValue(QString::fromStdString(u.username));
    q.addBindValue(QString::fromStdString(nowStr));

    if (!q.exec()) {
        errOut = "Failed to share incident: " + q.lastError().text().toStdString();
        return false;
    }

    appendTimelineInternal(incidentId, "AGENCY_SHARED",
                           "Shared Incident #" + std::to_string(incidentId) + " (Owner: " + ownerAgency +
                               ") with " + targetAgency + " — Request: " + req);

    NotificationCenter::instance().pushNotification(
        "share_" + std::to_string(incidentId) + "_" + targetAgency,
        "High",
        "AGENCY",
        "Incident #" + std::to_string(incidentId) + " Shared with " + targetAgency,
        "Assistance Request: " + req + " (shared by " + u.username + ")",
        targetAgency,
        incidentId
    );

    AuthManager::instance().recordAudit("SHARE_INCIDENT", "incident:" + std::to_string(incidentId),
                                        ownerAgency, targetAgency, "SUCCESS");
    return true;
}

bool AgencyCoordinator::acknowledgeShare(int incidentId,
                                         const std::string& targetAgency,
                                         const std::string& note,
                                         std::string& errOut) {
    if (!AuthManager::instance().hasPermission("acknowledge_share")) {
        errOut = "Permission denied: cannot acknowledge shared incident.";
        return false;
    }

    UserAccount u = AuthManager::instance().currentUser();
    if (u.role == UserRole::AGENCY_OPERATOR && u.agencyId != targetAgency) {
        errOut = "Agency Operators may only acknowledge requests addressed to their own agency (" + u.agencyId + ").";
        AuthManager::instance().recordAudit("ACK_SHARE", "incident:" + std::to_string(incidentId), targetAgency, u.agencyId, "DENIED");
        return false;
    }

    QSqlQuery q(AuthManager::instance().database());
    q.prepare("UPDATE incident_shares SET status = 'Acknowledged', acknowledged_by = ?, acknowledged_at = ? "
              "WHERE incident_id = ? AND target_agency = ?");
    q.addBindValue(QString::fromStdString(u.username));
    q.addBindValue(QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss"));
    q.addBindValue(incidentId);
    q.addBindValue(QString::fromStdString(targetAgency));

    if (!q.exec() || q.numRowsAffected() == 0) {
        errOut = "No matching shared incident found for agency " + targetAgency;
        return false;
    }

    appendTimelineInternal(incidentId, "AGENCY_ACKNOWLEDGED",
                           targetAgency + " acknowledged Incident #" + std::to_string(incidentId) +
                               (note.empty() ? "" : (": " + note)));
    AuthManager::instance().recordAudit("ACK_SHARE", "incident:" + std::to_string(incidentId), "Shared", "Acknowledged by " + u.username, "SUCCESS");
    return true;
}

bool AgencyCoordinator::addCoordinationUpdate(int incidentId,
                                              const std::string& eventType,
                                              const std::string& details,
                                              std::string& errOut) {
    if (!AuthManager::instance().hasPermission("add_coordination_note")) {
        errOut = "Permission denied.";
        return false;
    }
    if (trimCoord(details).empty()) {
        errOut = "Coordination update note cannot be empty.";
        return false;
    }

    UserAccount u = AuthManager::instance().currentUser();
    auto shared = getSharedAgencyIds(incidentId);
    if (!AuthManager::instance().canAccessAgencyRecord("EOC_CENTRAL", shared) &&
        std::find(shared.begin(), shared.end(), u.agencyId) == shared.end()) {
        errOut = "Access denied: incident has not been shared with agency " + u.agencyId;
        return false;
    }

    appendTimelineInternal(incidentId, eventType.empty() ? "COORDINATION_NOTE" : eventType, details);
    AuthManager::instance().recordAudit("COORD_UPDATE", "incident:" + std::to_string(incidentId), "", details, "SUCCESS");
    return true;
}

bool AgencyCoordinator::escalateIncident(int incidentId, const std::string& reason, std::string& errOut) {
    if (!AuthManager::instance().hasPermission("approve_escalation")) {
        errOut = "Permission denied: Emergency Commander or Incident Manager role required for escalation.";
        AuthManager::instance().recordAudit("ESCALATE_INCIDENT", "incident:" + std::to_string(incidentId), "", reason, "DENIED");
        return false;
    }
    if (trimCoord(reason).empty()) {
        errOut = "Escalation justification is required.";
        return false;
    }

    appendTimelineInternal(incidentId, "ESCALATION", "Incident escalated: " + reason);
    NotificationCenter::instance().pushNotification(
        "esc_" + std::to_string(incidentId),
        "Critical",
        "AGENCY",
        "Incident #" + std::to_string(incidentId) + " Escalated",
        reason,
        "ALL",
        incidentId
    );
    AuthManager::instance().recordAudit("ESCALATE_INCIDENT", "incident:" + std::to_string(incidentId), "", reason, "SUCCESS");
    return true;
}

std::vector<IncidentShareRecord> AgencyCoordinator::getSharesForIncident(int incidentId) const {
    std::vector<IncidentShareRecord> out;
    if (!AuthManager::instance().isInitialized()) return out;
    QSqlQuery q(AuthManager::instance().database());
    q.prepare("SELECT id, incident_id, owner_agency, target_agency, status, assistance_request, "
              "shared_by, acknowledged_by, acknowledged_at, created_at FROM incident_shares WHERE incident_id = ? ORDER BY id ASC");
    q.addBindValue(incidentId);
    if (!q.exec()) return out;
    while (q.next()) {
        IncidentShareRecord r;
        r.id = q.value(0).toInt();
        r.incidentId = q.value(1).toInt();
        r.ownerAgency = q.value(2).toString().toStdString();
        r.targetAgency = q.value(3).toString().toStdString();
        r.status = q.value(4).toString().toStdString();
        r.assistanceRequest = q.value(5).toString().toStdString();
        r.sharedBy = q.value(6).toString().toStdString();
        r.acknowledgedBy = q.value(7).toString().toStdString();
        r.acknowledgedAt = q.value(8).toString().toStdString();
        r.createdAt = q.value(9).toString().toStdString();
        out.push_back(r);
    }
    return out;
}

std::vector<IncidentShareRecord> AgencyCoordinator::getAllShares() const {
    std::vector<IncidentShareRecord> out;
    if (!AuthManager::instance().isInitialized()) return out;
    QSqlQuery q(AuthManager::instance().database());
    if (!q.exec("SELECT id, incident_id, owner_agency, target_agency, status, assistance_request, "
                "shared_by, acknowledged_by, acknowledged_at, created_at FROM incident_shares ORDER BY id DESC")) {
        return out;
    }
    while (q.next()) {
        IncidentShareRecord r;
        r.id = q.value(0).toInt();
        r.incidentId = q.value(1).toInt();
        r.ownerAgency = q.value(2).toString().toStdString();
        r.targetAgency = q.value(3).toString().toStdString();
        r.status = q.value(4).toString().toStdString();
        r.assistanceRequest = q.value(5).toString().toStdString();
        r.sharedBy = q.value(6).toString().toStdString();
        r.acknowledgedBy = q.value(7).toString().toStdString();
        r.acknowledgedAt = q.value(8).toString().toStdString();
        r.createdAt = q.value(9).toString().toStdString();
        out.push_back(r);
    }
    return out;
}

std::vector<std::string> AgencyCoordinator::getSharedAgencyIds(int incidentId) const {
    std::vector<std::string> ids;
    for (const auto& s : getSharesForIncident(incidentId)) {
        ids.push_back(s.targetAgency);
    }
    return ids;
}

std::vector<CoordinationTimelineEvent> AgencyCoordinator::getTimelineForIncident(int incidentId) const {
    std::vector<CoordinationTimelineEvent> out;
    if (!AuthManager::instance().isInitialized()) return out;
    QSqlQuery q(AuthManager::instance().database());
    if (incidentId > 0) {
        q.prepare("SELECT id, incident_id, actor_username, actor_role, actor_agency, event_type, details, timestamp "
                  "FROM coordination_timeline WHERE incident_id = ? ORDER BY id DESC");
        q.addBindValue(incidentId);
    } else {
        q.prepare("SELECT id, incident_id, actor_username, actor_role, actor_agency, event_type, details, timestamp "
                  "FROM coordination_timeline ORDER BY id DESC LIMIT 200");
    }
    if (!q.exec()) return out;
    while (q.next()) {
        CoordinationTimelineEvent e;
        e.id = q.value(0).toLongLong();
        e.incidentId = q.value(1).toInt();
        e.actorUsername = q.value(2).toString().toStdString();
        e.actorRole = q.value(3).toString().toStdString();
        e.actorAgency = q.value(4).toString().toStdString();
        e.eventType = q.value(5).toString().toStdString();
        e.details = q.value(6).toString().toStdString();
        e.timestamp = q.value(7).toString().toStdString();
        out.push_back(e);
    }
    return out;
}
