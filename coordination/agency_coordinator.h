#ifndef AGENCY_COORDINATOR_H
#define AGENCY_COORDINATOR_H

#include <string>
#include <vector>

struct AgencyRecord {
    std::string agencyId;
    std::string name;
    std::string agencyType;
    std::string contactInfo;
    bool active = true;
    std::string createdAt;
};

struct IncidentShareRecord {
    int id = 0;
    int incidentId = 0;
    std::string ownerAgency;
    std::string targetAgency;
    std::string status;  // "Shared", "Acknowledged", "Assistance Requested", "Escalated"
    std::string assistanceRequest;
    std::string sharedBy;
    std::string acknowledgedBy;
    std::string acknowledgedAt;
    std::string createdAt;
};

struct CoordinationTimelineEvent {
    long long id = 0;
    int incidentId = 0;
    std::string actorUsername;
    std::string actorRole;
    std::string actorAgency;
    std::string eventType;
    std::string details;
    std::string timestamp;
};

class AgencyCoordinator {
public:
    static AgencyCoordinator& instance();

    // Agency Management (SUPER_ADMIN)
    bool createAgency(const std::string& agencyId,
                      const std::string& name,
                      const std::string& agencyType,
                      const std::string& contactInfo,
                      std::string& errOut);
    std::vector<AgencyRecord> listAgencies() const;

    // Cross-Agency Incident Sharing & Acknowledgements
    bool shareIncidentWithAgency(int incidentId,
                                 const std::string& ownerAgency,
                                 const std::string& targetAgency,
                                 const std::string& assistanceRequest,
                                 std::string& errOut);

    bool acknowledgeShare(int incidentId,
                          const std::string& targetAgency,
                          const std::string& note,
                          std::string& errOut);

    bool addCoordinationUpdate(int incidentId,
                               const std::string& eventType,
                               const std::string& details,
                               std::string& errOut);

    bool escalateIncident(int incidentId,
                          const std::string& reason,
                          std::string& errOut);

    std::vector<IncidentShareRecord> getSharesForIncident(int incidentId) const;
    std::vector<IncidentShareRecord> getAllShares() const;
    std::vector<std::string> getSharedAgencyIds(int incidentId) const;
    std::vector<CoordinationTimelineEvent> getTimelineForIncident(int incidentId) const;

private:
    AgencyCoordinator() = default;
    void appendTimelineInternal(int incidentId,
                                const std::string& eventType,
                                const std::string& details);
};

#endif
