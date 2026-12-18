#ifndef INCIDENT_INTELLIGENCE_H
#define INCIDENT_INTELLIGENCE_H

#include "../fleet/fleet.h"
#include "../incident/incident.h"
#include <string>
#include <vector>

struct AiIncidentAssessment {
    int incidentId = 0;
    std::string detectedType;
    std::string detectedLocation;
    Priority recommendedSeverity = MEDIUM;
    double confidence = 0.0;  // 0.0 - 1.0 derived from signal completeness
    int extractedPeopleAffected = 0;
    bool peopleEstimatedFromPhrase = false;
    bool casualtiesOrInjuriesDetected = false;

    std::vector<std::string> immediateRisks;
    std::vector<std::string> requiredServices;
    std::vector<std::string> fleetAvailabilityNotes;
    std::vector<std::string> missingInformation;
    std::vector<std::string> recommendedActions;

    std::string whatDetected;
    std::string whyDetected;
    std::string influencingData;
    std::string confidenceExplanation;

    std::string humanDecision = "Pending Review";  // Pending Review | Accepted | Modified | Rejected
    std::string humanOperator;
    std::string decidedAt;
    std::string analysisMethod = "Local NLP & Heuristic Engine";
};

struct DuplicateCandidate {
    int candidateIncidentId = 0;
    double similarityScore = 0.0;  // 0.0 - 1.0
    std::string candidateType;
    std::string candidateLocation;
    std::string reason;
};

struct RiskEscalationAlert {
    int incidentId = 0;
    std::string severity;
    std::string title;
    std::string explanation;
    std::string recommendedAction;
};

class IncidentIntelligenceEngine {
public:
    static IncidentIntelligenceEngine& instance();

    AiIncidentAssessment analyzeIncident(const Incident& inc,
                                         const std::vector<Vehicle>& fleetSnapshot,
                                         const std::vector<std::string>& externalHazardSummaries = {}) const;

    std::vector<DuplicateCandidate> detectDuplicates(const Incident& target,
                                                     const std::vector<Incident>& allIncidents,
                                                     double threshold = 0.38) const;

    std::vector<RiskEscalationAlert> evaluateEscalationRisks(const std::vector<Incident>& allIncidents,
                                                             const std::vector<Vehicle>& fleetSnapshot,
                                                             const std::vector<std::string>& externalAlerts = {}) const;

    bool saveAssessment(const AiIncidentAssessment& assessment);
    bool loadAssessment(int incidentId, AiIncidentAssessment& outAssessment) const;
    std::vector<AiIncidentAssessment> loadAllAssessments() const;

    bool recordHumanDecision(int incidentId,
                             const std::string& decision,
                             const std::string& operatorUsername,
                             Priority* applySeverityIfApproved = nullptr);

    bool confirmDuplicateLink(int duplicateId,
                              int primaryId,
                              double similarityScore,
                              const std::string& reason,
                              const std::string& operatorUsername);
};

#endif
