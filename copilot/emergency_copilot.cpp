#include "emergency_copilot.h"
#include "../resources/manager.h"
#include "../coordination/agency_coordinator.h"
#include "../notifications/notification_center.h"
#include "../security/auth_manager.h"

#include <QDateTime>
#include <QSqlQuery>
#include <algorithm>
#include <cctype>
#include <sstream>

namespace {
std::vector<Incident> readAllIncidents() {
    const Incident* arr = getIncidents();
    int n = getIncidentCount();
    return (arr && n > 0) ? std::vector<Incident>(arr, arr + n) : std::vector<Incident>{};
}

std::string lowStr(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

int copilotEditDist(const std::string& a, const std::string& b) {
    const size_t m = a.size(), n = b.size();
    std::vector<int> prev(n + 1), cur(n + 1);
    for (size_t j = 0; j <= n; j++) prev[j] = static_cast<int>(j);
    for (size_t i = 1; i <= m; i++) {
        cur[0] = static_cast<int>(i);
        for (size_t j = 1; j <= n; j++) {
            int cost = (a[i - 1] == b[j - 1]) ? 0 : 1;
            cur[j] = std::min({prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + cost});
        }
        prev.swap(cur);
    }
    return prev[n];
}

bool hasWord(const std::string& text, const std::string& phrase) {
    if (text.find(phrase) != std::string::npos) return true;
    if (phrase.find(' ') != std::string::npos || phrase.size() < 4) return false;
    int maxEdits = (phrase.size() >= 7) ? 2 : 1;
    std::string cur;
    for (unsigned char c : text) {
        if (std::isalnum(c)) cur.push_back(static_cast<char>(std::tolower(c)));
        else if (!cur.empty()) {
            if (std::abs(static_cast<int>(cur.size()) - static_cast<int>(phrase.size())) <= maxEdits &&
                copilotEditDist(cur, phrase) <= maxEdits) return true;
            cur.clear();
        }
    }
    return !cur.empty() &&
           std::abs(static_cast<int>(cur.size()) - static_cast<int>(phrase.size())) <= maxEdits &&
           copilotEditDist(cur, phrase) <= maxEdits;
}
}  // namespace

EmergencyCopilot& EmergencyCopilot::instance() {
    static EmergencyCopilot inst;
    return inst;
}

void EmergencyCopilot::saveTurn(const std::string& prompt, const std::string& response) const {
    if (!AuthManager::instance().isInitialized()) return;
    UserAccount u = AuthManager::instance().currentUser();
    QSqlQuery q(AuthManager::instance().database());
    q.prepare("INSERT INTO copilot_history (username, role_name, prompt, response, timestamp) VALUES (?, ?, ?, ?, ?)");
    q.addBindValue(QString::fromStdString(u.username));
    q.addBindValue(QString::fromStdString(AuthManager::roleToString(u.role)));
    q.addBindValue(QString::fromStdString(prompt));
    q.addBindValue(QString::fromStdString(response));
    q.addBindValue(QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss"));
    q.exec();
}

CopilotResponse EmergencyCopilot::ask(const std::string& prompt,
                                      int contextIncidentId,
                                      const std::vector<CopilotExternalAlertBrief>& externalAlerts) const {
    CopilotResponse resp;
    resp.generatedAt = QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss").toStdString();

    if (!AuthManager::instance().isAuthenticated() || !AuthManager::instance().hasPermission("use_copilot")) {
        resp.authorized = false;
        resp.answerText = "Access denied: you must be signed in with an active account to query the AI Emergency Copilot.";
        return resp;
    }

    UserAccount user = AuthManager::instance().currentUser();
    std::string qLow = lowStr(prompt);

    if (hasWord(qLow, "shelter") || hasWord(qLow, "stock") || hasWord(qLow, "supplies") ||
        hasWord(qLow, "resource") || hasWord(qLow, "banker") || hasWord(qLow, "allocation")) {
        try {
            resp.answerText = relief::Manager::report(QString::fromStdString(prompt), contextIncidentId).toStdString();
            resp.dataSourcesUsed.push_back("Permitted inventory, shelter and allocation records");
        } catch (const std::exception&) {
            resp.answerText = "Resource data is unavailable in this session.";
            resp.authorized = false;
        }
        // Never replay scoped inventory after an agency or role change.
        return resp;
    }

    // Filter incidents strictly by user's agency & permissions
    auto allIncidents = readAllIncidents();
    std::vector<Incident> permittedIncidents;
    for (const auto& inc : allIncidents) {
        auto shared = AgencyCoordinator::instance().getSharedAgencyIds(inc.id);
        if (AuthManager::instance().canAccessAgencyRecord("EOC_CENTRAL", shared)) {
            permittedIncidents.push_back(inc);
        }
    }

    auto allVehicles = getVehiclesSnapshot();
    resp.dataSourcesUsed.push_back("Incidents (" + std::to_string(permittedIncidents.size()) + " permitted)");
    resp.dataSourcesUsed.push_back("Fleet (" + std::to_string(allVehicles.size()) + " vehicles)");
    if (!externalAlerts.empty()) {
        resp.dataSourcesUsed.push_back("External Intelligence (" + std::to_string(externalAlerts.size()) + " events)");
    }

    std::ostringstream out;
    out << "[Copilot Grounded Report | Operator: " << user.username << " (" << AuthManager::roleToString(user.role)
        << " @ " << user.agencyId << ") | Generated: " << resp.generatedAt << "]\n\n";

    // Context-aware single incident inspection
    if (contextIncidentId > 0 && (hasWord(qLow, "this incident") || hasWord(qLow, "selected") || hasWord(qLow, "context"))) {
        bool found = false;
        for (const auto& inc : permittedIncidents) {
            if (inc.id == contextIncidentId) {
                found = true;
                out << "Context Incident #" << inc.id << ": " << inc.type << " @ " << inc.location << "\n"
                    << "- Priority: " << getPriorityName(inc.priority) << " | Status: " << getStatusName(inc.status) << "\n"
                    << "- Description: " << inc.description << "\n";

                int assignedVeh = 0;
                for (const auto& v : allVehicles) {
                    if (v.status == ASSIGNED && v.incidentId == inc.id) {
                        assignedVeh = v.id;
                        out << "- Assigned Resource: Vehicle #" << v.id << " (" << v.type << " from " << v.location << ")\n";
                    }
                }
                if (assignedVeh == 0) {
                    out << "- Assigned Resource: NONE (unassigned)\n";
                    for (const auto& v : allVehicles) {
                        if (v.status == AVAILABLE) {
                            resp.preparedAction.available = true;
                            resp.preparedAction.actionType = "ASSIGN_VEHICLE";
                            resp.preparedAction.incidentId = inc.id;
                            resp.preparedAction.vehicleId = v.id;
                            resp.preparedAction.requiredPermission = "dispatch_vehicle";
                            resp.preparedAction.userHasPermission = AuthManager::instance().hasPermission("dispatch_vehicle");
                            resp.preparedAction.description = "Prepare assignment of available Vehicle #" +
                                std::to_string(v.id) + " (" + v.type + ") to Incident #" + std::to_string(inc.id);
                            out << "- Prepared Safe Suggestion (requires confirmation): Assign Vehicle #" << v.id
                                << " (" << v.type << ")\n";
                            break;
                        }
                    }
                }
                break;
            }
        }
        if (!found) {
            out << "Context Incident #" << contextIncidentId << " is either missing or outside your agency's permitted scope.\n";
        }
    } else if (hasWord(qLow, "critical") || hasWord(qLow, "urgent") || hasWord(qLow, "severe")) {
        int count = 0;
        out << "Critical Incidents (permitted scope):\n";
        for (const auto& inc : permittedIncidents) {
            if (inc.priority == CRITICAL && inc.status != RESOLVED) {
                count++;
                out << "- #" << inc.id << " | " << inc.type << " @ " << inc.location
                    << " [" << getStatusName(inc.status) << "]\n";
            }
        }
        if (count == 0) out << "- None active right now.\n";
    } else if (hasWord(qLow, "unassigned") || hasWord(qLow, "without a vehicle") ||
               hasWord(qLow, "no vehicle") || hasWord(qLow, "not been assigned") ||
               hasWord(qLow, "not assigned")) {
        int count = 0;
        out << "Active Incidents Without an Assigned Vehicle:\n";
        for (const auto& inc : permittedIncidents) {
            if (inc.status == RESOLVED) continue;
            bool hasVeh = false;
            for (const auto& v : allVehicles) {
                if (v.status == ASSIGNED && v.incidentId == inc.id) { hasVeh = true; break; }
            }
            if (!hasVeh) {
                count++;
                out << "- #" << inc.id << " (" << getPriorityName(inc.priority) << ") " << inc.type
                    << " @ " << inc.location << "\n";
                if (!resp.preparedAction.available) {
                    for (const auto& v : allVehicles) {
                        if (v.status == AVAILABLE) {
                            resp.preparedAction.available = true;
                            resp.preparedAction.actionType = "ASSIGN_VEHICLE";
                            resp.preparedAction.incidentId = inc.id;
                            resp.preparedAction.vehicleId = v.id;
                            resp.preparedAction.requiredPermission = "dispatch_vehicle";
                            resp.preparedAction.userHasPermission = AuthManager::instance().hasPermission("dispatch_vehicle");
                            resp.preparedAction.description = "Assign Vehicle #" + std::to_string(v.id) + " (" +
                                v.type + ") to unassigned Incident #" + std::to_string(inc.id);
                            break;
                        }
                    }
                }
            }
        }
        if (count == 0) out << "- All active incidents currently have assigned vehicles.\n";
    } else if (hasWord(qLow, "waiting") || hasWord(qLow, "longest") || hasWord(qLow, "immediate attention")) {
        std::vector<Incident> pending;
        for (const auto& inc : permittedIncidents) {
            if (inc.status == PENDING) pending.push_back(inc);
        }
        std::sort(pending.begin(), pending.end(), [](const Incident& a, const Incident& b) {
            return a.id < b.id;
        });
        out << "Pending Incidents Ordered by Longest Wait:\n";
        if (pending.empty()) {
            out << "- No pending incidents in queue.\n";
        } else {
            for (const auto& inc : pending) {
                out << "- #" << inc.id << " (" << getPriorityName(inc.priority) << ") " << inc.type
                    << " @ " << inc.location << "\n";
            }
        }
    } else if (hasWord(qLow, "flood") || hasWord(qLow, "weather") || hasWord(qLow, "earthquake") || hasWord(qLow, "external")) {
        out << "External Intelligence & Hazard Alerts:\n";
        if (externalAlerts.empty()) {
            out << "- No external alerts currently loaded. Fetch live feeds in the Live Intelligence tab.\n";
        } else {
            for (const auto& a : externalAlerts) {
                out << "- [" << a.dataMode << "] " << a.category << " (" << a.severity << "): " << a.title
                    << " @ " << a.location << " | Source: " << a.source << " @ " << a.fetchedAt << "\n";
            }
        }
    } else if (hasWord(qLow, "handover") || hasWord(qLow, "shift") || hasWord(qLow, "summary") ||
               hasWord(qLow, "situation") || hasWord(qLow, "status") || hasWord(qLow, "overview") ||
               hasWord(qLow, "report")) {
        int active = 0, crit = 0, pending = 0, resolved = 0;
        for (const auto& inc : permittedIncidents) {
            if (inc.status == RESOLVED) resolved++;
            else {
                active++;
                if (inc.priority == CRITICAL) crit++;
                if (inc.status == PENDING) pending++;
            }
        }
        int availV = 0, busyV = 0;
        for (const auto& v : allVehicles) {
            if (v.status == AVAILABLE) availV++;
            else busyV++;
        }
        auto shares = AgencyCoordinator::instance().getAllShares();
        int unreadNotifs = NotificationCenter::instance().unreadCount(user.agencyId);

        out << "=== SHIFT HANDOVER & SITUATION REPORT ===\n"
            << "1. Incidents: " << permittedIncidents.size() << " total | " << active << " active ("
            << crit << " Critical, " << pending << " Pending) | " << resolved << " Resolved\n"
            << "2. Fleet Resources: " << allVehicles.size() << " total | " << availV << " Available | "
            << busyV << " Assigned\n"
            << "3. Multi-Agency Coordination: " << shares.size() << " cross-agency share record(s)\n"
            << "4. Unread Notifications (" << user.agencyId << "): " << unreadNotifs << "\n"
            << "5. External Hazard Feeds Loaded: " << externalAlerts.size() << "\n"
            << "Uncertainty Note: Statistics reflect persisted local records and latest fetched external feeds as of "
            << resp.generatedAt << ".\n";
    } else {
        out << "I can answer operational queries grounded in live system data, including:\n"
            << "- \"Show me all critical incidents\"\n"
            << "- \"Which incidents have not been assigned a vehicle?\"\n"
            << "- \"Which incidents have been waiting the longest?\"\n"
            << "- \"Are there any active flood or weather warnings?\"\n"
            << "- \"Prepare a shift handover report\" / \"Summarise the current emergency situation\"\n"
            << "- \"Explain this incident\" (when an incident is selected in context)\n";
    }

    resp.answerText = out.str();
    saveTurn(prompt, resp.answerText);
    AuthManager::instance().recordAudit("COPILOT_QUERY", "copilot", "", prompt.substr(0, 80), "SUCCESS");
    return resp;
}

bool EmergencyCopilot::executePreparedAction(const CopilotPreparedAction& action, std::string& resultOut) {
    if (!action.available) {
        resultOut = "No prepared action to execute.";
        return false;
    }
    if (!AuthManager::instance().hasPermission(action.requiredPermission)) {
        resultOut = "Permission denied: role '" +
                    AuthManager::roleToString(AuthManager::instance().currentUser().role) +
                    "' lacks '" + action.requiredPermission + "'.";
        AuthManager::instance().recordAudit("COPILOT_ACTION", action.actionType, "", action.description, "DENIED");
        return false;
    }

    if (action.actionType == "ASSIGN_VEHICLE") {
        if (assignVehicleRecord(action.vehicleId, action.incidentId, false)) {
            resultOut = "Confirmed & executed: Vehicle #" + std::to_string(action.vehicleId) +
                        " assigned to Incident #" + std::to_string(action.incidentId) + ".";
            AuthManager::instance().recordAudit(
                "COPILOT_DISPATCH",
                "incident:" + std::to_string(action.incidentId),
                "",
                "vehicle:" + std::to_string(action.vehicleId),
                "SUCCESS"
            );
            return true;
        }
        resultOut = "Assignment failed (vehicle may no longer be available or incident invalid).";
        return false;
    }

    resultOut = "Unsupported prepared action type.";
    return false;
}

std::vector<CopilotTurn> EmergencyCopilot::getConversationHistory(const std::string& username, int limit) const {
    std::vector<CopilotTurn> list;
    if (!AuthManager::instance().isInitialized()) return list;
    QSqlQuery q(AuthManager::instance().database());
    q.prepare("SELECT id, username, role_name, prompt, response, timestamp FROM copilot_history "
              "WHERE username = ? ORDER BY id DESC LIMIT ?");
    q.addBindValue(QString::fromStdString(username));
    q.addBindValue(limit);
    if (!q.exec()) return list;
    while (q.next()) {
        CopilotTurn t;
        t.id = q.value(0).toLongLong();
        t.username = q.value(1).toString().toStdString();
        t.roleName = q.value(2).toString().toStdString();
        t.prompt = q.value(3).toString().toStdString();
        t.response = q.value(4).toString().toStdString();
        t.timestamp = q.value(5).toString().toStdString();
        list.push_back(t);
    }
    return list;
}
