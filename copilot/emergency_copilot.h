#ifndef EMERGENCY_COPILOT_H
#define EMERGENCY_COPILOT_H

#include "../fleet/fleet.h"
#include "../incident/incident.h"
#include <string>
#include <vector>

struct CopilotExternalAlertBrief {
    std::string source;
    std::string category;
    std::string title;
    std::string location;
    std::string severity;
    std::string dataMode;
    std::string fetchedAt;
};

struct CopilotPreparedAction {
    bool available = false;
    std::string actionType;  // "ASSIGN_VEHICLE", "ESCALATE_INCIDENT", "CREATE_NOTE"
    int incidentId = 0;
    int vehicleId = 0;
    std::string description;
    std::string requiredPermission;
    bool userHasPermission = false;
};

struct CopilotResponse {
    bool authorized = true;
    std::string answerText;
    std::vector<std::string> dataSourcesUsed;
    std::string generatedAt;
    CopilotPreparedAction preparedAction;
};

struct CopilotTurn {
    long long id = 0;
    std::string username;
    std::string roleName;
    std::string prompt;
    std::string response;
    std::string timestamp;
};

class EmergencyCopilot {
public:
    static EmergencyCopilot& instance();

    CopilotResponse ask(const std::string& prompt,
                        int contextIncidentId = 0,
                        const std::vector<CopilotExternalAlertBrief>& externalAlerts = {}) const;

    bool executePreparedAction(const CopilotPreparedAction& action, std::string& resultOut);

    std::vector<CopilotTurn> getConversationHistory(const std::string& username, int limit = 50) const;

private:
    EmergencyCopilot() = default;
    void saveTurn(const std::string& prompt, const std::string& response) const;
};

#endif
