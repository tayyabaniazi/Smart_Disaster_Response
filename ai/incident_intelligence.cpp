#include "incident_intelligence.h"
#include "../common/config/env_config.h"
#include "../common/database/eoc_database.h"
#include "../common/logging/event_logger.h"

#include <QDateTime>
#include <QSqlError>
#include <QSqlQuery>
#include <QVariant>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <regex>
#include <set>
#include <sstream>

namespace {

std::string toLowerStr(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string joinStrings(const std::vector<std::string>& items, const std::string& sep = "; ") {
    std::ostringstream oss;
    for (size_t i = 0; i < items.size(); i++) {
        if (i > 0) oss << sep;
        oss << items[i];
    }
    return oss.str();
}

std::vector<std::string> splitJoined(const std::string& raw, const std::string& sep = "; ") {
    std::vector<std::string> out;
    if (raw.empty()) return out;
    size_t start = 0;
    while (start < raw.size()) {
        size_t pos = raw.find(sep, start);
        if (pos == std::string::npos) {
            out.push_back(raw.substr(start));
            break;
        }
        out.push_back(raw.substr(start, pos - start));
        start = pos + sep.size();
    }
    return out;
}

std::set<std::string> tokenizeWords(const std::string& text) {
    static const std::set<std::string> stopWords = {
        "the", "and", "near", "in", "at", "of", "to", "a", "an", "is", "are", "was", "has", "have",
        "with", "for", "on", "by", "from", "area", "reported", "incident", "emergency"
    };
    std::set<std::string> tokens;
    std::string cur;
    for (unsigned char c : text) {
        if (std::isalnum(c)) {
            cur.push_back(static_cast<char>(std::tolower(c)));
        } else if (!cur.empty()) {
            if (cur.size() >= 3 && stopWords.count(cur) == 0) tokens.insert(cur);
            cur.clear();
        }
    }
    if (!cur.empty() && cur.size() >= 3 && stopWords.count(cur) == 0) {
        tokens.insert(cur);
    }
    return tokens;
}

double haversineKm(double lat1, double lon1, double lat2, double lon2) {
    constexpr double R = 6371.0;
    constexpr double PI = 3.14159265358979323846;
    double dLat = (lat2 - lat1) * PI / 180.0;
    double dLon = (lon2 - lon1) * PI / 180.0;
    double a = std::sin(dLat / 2) * std::sin(dLat / 2) +
               std::cos(lat1 * PI / 180.0) * std::cos(lat2 * PI / 180.0) *
                   std::sin(dLon / 2) * std::sin(dLon / 2);
    return 2.0 * R * std::atan2(std::sqrt(a), std::sqrt(1.0 - a));
}

int editDistance(const std::string& a, const std::string& b) {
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

bool containsAny(const std::string& haystack, const std::vector<std::string>& needles) {
    for (const auto& n : needles) {
        if (haystack.find(n) != std::string::npos) return true;
    }
    // Fuzzy token fallback for spelling mistakes (e.g., "flod", "frie", "earthquke", "traped")
    std::set<std::string> words = tokenizeWords(haystack);
    for (const auto& n : needles) {
        if (n.find(' ') != std::string::npos || n.size() < 4) continue;
        int maxEdits = (n.size() >= 7) ? 2 : 1;
        for (const auto& w : words) {
            if (std::abs(static_cast<int>(w.size()) - static_cast<int>(n.size())) <= maxEdits) {
                if (editDistance(w, n) <= maxEdits) return true;
            }
        }
    }
    return false;
}

}  // namespace

IncidentIntelligenceEngine& IncidentIntelligenceEngine::instance() {
    static IncidentIntelligenceEngine inst;
    return inst;
}

AiIncidentAssessment IncidentIntelligenceEngine::analyzeIncident(
    const Incident& inc,
    const std::vector<Vehicle>& fleetSnapshot,
    const std::vector<std::string>& externalHazardSummaries) const {

    AiIncidentAssessment out;
    out.incidentId = inc.id;
    out.detectedLocation = inc.location;
    out.analysisMethod = (EnvConfig::instance().hasVar("OPENAI_API_KEY") || EnvConfig::instance().hasVar("GEMINI_API_KEY"))
                             ? "Local NLP Engine (External LLM key configured for optional augmentation)"
                             : "Local NLP & Heuristic Engine (External LLM NOT CONFIGURED)";

    std::string combined = toLowerStr(inc.type + " " + inc.description + " " + inc.location);

    // 1. Detect/refine incident type from natural language
    if (containsAny(combined, {"earthquake", "tremor", "seismic", "quake"})) {
        out.detectedType = "Earthquake";
    } else if (containsAny(combined, {"flood", "water level", "submerged", "inundat", "heavy rainfall", "overflow"})) {
        out.detectedType = "Flood";
    } else if (containsAny(combined, {"fire", "smoke", "flames", "explosion", "blast", "burning"})) {
        out.detectedType = "Fire";
    } else if (containsAny(combined, {"collapse", "rubble", "buried", "landslide", "mudslide"})) {
        out.detectedType = "Structural Collapse / Landslide";
    } else if (containsAny(combined, {"medical", "heart", "stroke", "bleeding", "unconscious", "casualt", "injur"})) {
        out.detectedType = "Medical Emergency";
    } else if (containsAny(combined, {"accident", "collision", "crash", "pileup", "highway"})) {
        out.detectedType = "Traffic Accident";
    } else if (containsAny(combined, {"gas leak", "chemical", "toxic", "hazmat"})) {
        out.detectedType = "Hazmat / Gas Leak";
    } else {
        out.detectedType = inc.type.empty() ? "General Emergency" : inc.type;
    }

    // 2. Extract people affected & casualties
    std::smatch m;
    std::regex numPeopleRe(R"((\d+)\s+(people|persons|residents|families|victims|workers|students|children|injured|trapped|patients))");
    if (std::regex_search(combined, m, numPeopleRe)) {
        try {
            int val = std::stoi(m[1].str());
            if (m[2].str() == "families") val *= 4;
            out.extractedPeopleAffected = val;
        } catch (...) {}
    } else if (inc.affectedPeople > 0) {
        out.extractedPeopleAffected = inc.affectedPeople;
    } else if (containsAny(combined, {"several families", "many families", "dozens", "crowd", "multiple households"})) {
        out.extractedPeopleAffected = 12;
        out.peopleEstimatedFromPhrase = true;
    } else if (containsAny(combined, {"several people", "multiple people", "few people"})) {
        out.extractedPeopleAffected = 5;
        out.peopleEstimatedFromPhrase = true;
    }

    out.casualtiesOrInjuriesDetected = inc.casualtiesReported ||
        containsAny(combined, {"trapped", "injured", "casualt", "fatal", "dead", "unconscious", "bleeding", "burn", "critical"});

    // 3. Risk indicators & severity scoring
    int riskScore = 0;
    std::vector<std::string> reasons;

    if (out.detectedType == "Earthquake" || out.detectedType == "Hazmat / Gas Leak") {
        riskScore += 3;
        reasons.push_back("High-impact hazard class (" + out.detectedType + ")");
    } else if (out.detectedType == "Fire" || out.detectedType == "Flood" ||
               out.detectedType == "Structural Collapse / Landslide") {
        riskScore += 2;
        reasons.push_back("Escalation-prone emergency type (" + out.detectedType + ")");
    } else if (out.detectedType == "Medical Emergency" || out.detectedType == "Traffic Accident") {
        riskScore += 2;
        reasons.push_back("Direct life-safety medical response required");
    } else {
        riskScore += 1;
    }

    if (containsAny(combined, {"trapped", "buried", "stranded", "cannot escape"})) {
        riskScore += 3;
        out.immediateRisks.push_back("Life-safety risk: victims reported trapped or stranded");
        reasons.push_back("Keywords indicate trapped persons");
    }
    if (out.casualtiesOrInjuriesDetected) {
        riskScore += 2;
        out.immediateRisks.push_back("Medical emergency: injuries or casualties reported");
        reasons.push_back("Injury/casualty indicators present");
    }
    if (out.extractedPeopleAffected >= 10) {
        riskScore += 2;
        out.immediateRisks.push_back("Mass-impact incident affecting >= 10 people");
        reasons.push_back("Estimated affected count >= 10");
    } else if (out.extractedPeopleAffected > 0) {
        riskScore += 1;
    }

    if (containsAny(combined, {"increasing", "rising", "spreading", "expanding", "multiple buildings", "residential", "school", "hospital"})) {
        riskScore += 2;
        out.immediateRisks.push_back("Active escalation threat (spreading hazard or vulnerable population nearby)");
        reasons.push_back("Escalation keywords detected (spreading/rising/residential)");
    }
    if (containsAny(combined, {"blocked", "road closed", "submerged road", "bridge collapsed", "no access"})) {
        out.immediateRisks.push_back("Potential road access blockage for rescue vehicles");
    }

    // Corroborate with external hazard intelligence if present
    std::string locLow = toLowerStr(inc.location);
    int extMatches = 0;
    for (const auto& ext : externalHazardSummaries) {
        std::string extLow = toLowerStr(ext);
        if ((!locLow.empty() && extLow.find(locLow) != std::string::npos) ||
            extLow.find(toLowerStr(out.detectedType)) != std::string::npos) {
            extMatches++;
        }
    }
    if (extMatches > 0) {
        riskScore += 1;
        out.immediateRisks.push_back("Corroborated by " + std::to_string(extMatches) + " active external hazard signal(s)");
        reasons.push_back("External weather/flood/seismic feed corroborates local risk");
    }

    if (riskScore >= 6) out.recommendedSeverity = CRITICAL;
    else if (riskScore >= 4) out.recommendedSeverity = HIGH;
    else if (riskScore >= 2) out.recommendedSeverity = MEDIUM;
    else out.recommendedSeverity = LOW;

    // 4. Required emergency services & LIVE fleet availability check
    auto addUnique = [](std::vector<std::string>& vec, const std::string& val) {
        if (std::find(vec.begin(), vec.end(), val) == vec.end()) vec.push_back(val);
    };

    if (out.detectedType == "Fire" || out.detectedType == "Hazmat / Gas Leak") {
        addUnique(out.requiredServices, "Fire Truck");
        addUnique(out.requiredServices, "Ambulance");
    } else if (out.detectedType == "Flood" || out.detectedType == "Earthquake" ||
               out.detectedType == "Structural Collapse / Landslide") {
        addUnique(out.requiredServices, "Disaster Response Unit");
        addUnique(out.requiredServices, "Rescue Vehicle");
        if (out.casualtiesOrInjuriesDetected || out.extractedPeopleAffected > 0) {
            addUnique(out.requiredServices, "Ambulance");
        }
    } else if (out.detectedType == "Medical Emergency" || out.detectedType == "Traffic Accident") {
        addUnique(out.requiredServices, "Ambulance");
        if (out.detectedType == "Traffic Accident") addUnique(out.requiredServices, "Police Vehicle");
    } else {
        addUnique(out.requiredServices, "Rescue Vehicle");
    }

    for (const auto& reqSvc : out.requiredServices) {
        std::string reqLow = toLowerStr(reqSvc);
        int availCount = 0;
        std::vector<std::string> availLocs;
        for (const auto& v : fleetSnapshot) {
            if (v.status == AVAILABLE) {
                std::string vLow = toLowerStr(v.type);
                if (vLow.find(reqLow) != std::string::npos || reqLow.find(vLow) != std::string::npos) {
                    availCount++;
                    availLocs.push_back("#" + std::to_string(v.id) + " (" + v.location + ")");
                }
            }
        }
        if (availCount > 0) {
            out.fleetAvailabilityNotes.push_back(
                reqSvc + ": " + std::to_string(availCount) + " available -> " + joinStrings(availLocs, ", ")
            );
        } else {
            out.fleetAvailabilityNotes.push_back(
                reqSvc + ": 0 available right now (RESOURCE SHORTAGE — coordinate backup or mutual aid)"
            );
            out.recommendedActions.push_back("Escalate resource shortage for " + reqSvc + " to Command / neighbouring agency");
        }
    }

    // 5. Missing information detection (explainable, never hidden)
    if (!inc.hasCoordinates) {
        out.missingInformation.push_back("Exact GPS coordinates (latitude/longitude) not provided");
    }
    if (out.extractedPeopleAffected == 0) {
        out.missingInformation.push_back("Estimated number of people affected not specified");
    } else if (out.peopleEstimatedFromPhrase) {
        out.missingInformation.push_back("Exact headcount missing (estimated ~" +
                                           std::to_string(out.extractedPeopleAffected) + " from qualitative text)");
    }
    if (inc.description.size() < 25) {
        out.missingInformation.push_back("Incident description is brief; operational context limited");
    }
    if (!containsAny(combined, {"road", "access", "route", "street", "sector", "highway", "bridge"})) {
        out.missingInformation.push_back("Road / access route condition for rescue vehicles not reported");
    }

    // 6. Recommended actions (requires human approval)
    if (out.recommendedSeverity != inc.priority) {
        out.recommendedActions.push_back(
            "Review suggested severity change: " + getPriorityName(inc.priority) +
            " -> " + getPriorityName(out.recommendedSeverity) + " (requires human approval)"
        );
    }
    out.recommendedActions.push_back(
        "Dispatch recommended services (" + joinStrings(out.requiredServices, ", ") + ") after operator confirmation"
    );
    if (out.recommendedSeverity == CRITICAL) {
        out.recommendedActions.push_back("Notify Emergency Commander and share with Rescue/Medical agencies");
    }

    // 7. Honest confidence calculation based on information completeness (0.40 - 0.94)
    double conf = 0.42;
    if (!inc.type.empty()) conf += 0.10;
    if (!inc.location.empty()) conf += 0.10;
    if (inc.description.size() >= 30) conf += 0.12;
    if (inc.hasCoordinates) conf += 0.08;
    if (out.extractedPeopleAffected > 0 && !out.peopleEstimatedFromPhrase) conf += 0.07;
    if (!reasons.empty()) conf += 0.05;
    out.confidence = std::min(0.94, std::max(0.35, conf));

    out.whatDetected = "Detected " + out.detectedType + " at '" + out.detectedLocation +
                       "' with " + std::to_string(out.immediateRisks.size()) + " risk indicator(s)" +
                       (out.casualtiesOrInjuriesDetected ? " and injury/trapped signals." : ".");
    out.whyDetected = reasons.empty()
                          ? "Baseline categorization from incident type and description."
                          : joinStrings(reasons, "; ");
    out.influencingData = "Incident #" + std::to_string(inc.id) + " text, live fleet snapshot (" +
                          std::to_string(fleetSnapshot.size()) + " vehicles), and " +
                          std::to_string(externalHazardSummaries.size()) + " external hazard record(s).";
    out.confidenceExplanation = "Confidence " + std::to_string(static_cast<int>(std::round(out.confidence * 100))) +
                                "% reflects input completeness (" +
                                std::to_string(out.missingInformation.size()) + " missing detail(s)).";

    return out;
}

std::vector<DuplicateCandidate> IncidentIntelligenceEngine::detectDuplicates(
    const Incident& target,
    const std::vector<Incident>& allIncidents,
    double threshold) const {

    std::vector<DuplicateCandidate> matches;
    auto targetTokens = tokenizeWords(target.type + " " + target.description + " " + target.location);
    std::string targetLoc = toLowerStr(target.location);
    std::string targetType = toLowerStr(target.type);

    for (const auto& cand : allIncidents) {
        if (cand.id == target.id || cand.duplicateOfId == target.id) continue;

        auto candTokens = tokenizeWords(cand.type + " " + cand.description + " " + cand.location);
        size_t inter = 0;
        for (const auto& t : targetTokens) {
            if (candTokens.count(t)) inter++;
        }
        size_t uni = targetTokens.size() + candTokens.size() - inter;
        double jaccard = (uni > 0) ? static_cast<double>(inter) / static_cast<double>(uni) : 0.0;

        std::string candLoc = toLowerStr(cand.location);
        std::string candType = toLowerStr(cand.type);

        double locScore = 0.0;
        std::string locReason;
        if (target.hasCoordinates && cand.hasCoordinates) {
            double km = haversineKm(target.latitude, target.longitude, cand.latitude, cand.longitude);
            if (km <= 2.0) { locScore = 0.40; locReason = "within 2 km"; }
            else if (km <= 8.0) { locScore = 0.25; locReason = "within 8 km"; }
        } else if (!targetLoc.empty() && !candLoc.empty() &&
                   (targetLoc == candLoc || targetLoc.find(candLoc) != std::string::npos ||
                    candLoc.find(targetLoc) != std::string::npos)) {
            locScore = 0.32;
            locReason = "matching location (" + cand.location + ")";
        }

        double typeScore = (!targetType.empty() && !candType.empty() &&
                            (targetType == candType || targetType.find(candType) != std::string::npos ||
                             candType.find(targetType) != std::string::npos))
                               ? 0.22
                               : 0.0;

        double timeScore = 0.0;
        if (target.registrationEpoch > 0 && cand.registrationEpoch > 0) {
            long long diff = std::llabs(target.registrationEpoch - cand.registrationEpoch);
            if (diff <= 3600) timeScore = 0.14;       // within 1 hour
            else if (diff <= 21600) timeScore = 0.07; // within 6 hours
        }

        double total = std::min(0.99, jaccard * 0.55 + locScore + typeScore + timeScore);
        if (total >= threshold) {
            DuplicateCandidate dc;
            dc.candidateIncidentId = cand.id;
            dc.similarityScore = total;
            dc.candidateType = cand.type;
            dc.candidateLocation = cand.location;
            std::vector<std::string> rParts;
            if (typeScore > 0) rParts.push_back("same emergency type");
            if (!locReason.empty()) rParts.push_back(locReason);
            if (jaccard > 0.15) rParts.push_back("description keyword overlap");
            if (timeScore > 0) rParts.push_back("close report timestamps");
            dc.reason = rParts.empty() ? "Text & metadata similarity" : joinStrings(rParts, ", ");
            matches.push_back(dc);
        }
    }

    std::sort(matches.begin(), matches.end(), [](const DuplicateCandidate& a, const DuplicateCandidate& b) {
        return a.similarityScore > b.similarityScore;
    });
    return matches;
}

std::vector<RiskEscalationAlert> IncidentIntelligenceEngine::evaluateEscalationRisks(
    const std::vector<Incident>& allIncidents,
    const std::vector<Vehicle>& fleetSnapshot,
    const std::vector<std::string>& externalAlerts) const {

    std::vector<RiskEscalationAlert> alerts;
    std::map<std::string, int> activeByLocation;

    for (const auto& inc : allIncidents) {
        if (inc.status == RESOLVED) continue;

        std::string locKey = toLowerStr(inc.location);
        activeByLocation[locKey]++;

        bool hasAssignedVehicle = false;
        for (const auto& v : fleetSnapshot) {
            if (v.status == ASSIGNED && v.incidentId == inc.id) {
                hasAssignedVehicle = true;
                break;
            }
        }

        if ((inc.priority == CRITICAL || inc.priority == HIGH) && !hasAssignedVehicle) {
            alerts.push_back({
                inc.id,
                getPriorityName(inc.priority),
                "Unassigned " + getPriorityName(inc.priority) + " Incident #" + std::to_string(inc.id),
                "Incident #" + std::to_string(inc.id) + " (" + inc.type + " at " + inc.location +
                    ") has no rescue vehicle assigned.",
                "Review Fleet availability and approve vehicle dispatch or cross-agency request."
            });
        }

        if (inc.status == PENDING && inc.registrationEpoch > 0) {
            long long ageSec = static_cast<long long>(std::time(nullptr)) - inc.registrationEpoch;
            if (ageSec > 600) {
                alerts.push_back({
                    inc.id,
                    "High",
                    "Delayed Response Warning for Incident #" + std::to_string(inc.id),
                    "Incident has remained Pending for " + std::to_string(ageSec / 60) + " minute(s).",
                    "Prioritize via Priority Scheduler or escalate to Commander."
                });
            }
        }
    }

    for (const auto& pair : activeByLocation) {
        if (pair.second >= 2 && !pair.first.empty()) {
            alerts.push_back({
                0,
                "High",
                "Regional Incident Cluster: " + pair.first,
                std::to_string(pair.second) + " active incidents concentrated in '" + pair.first +
                    "' — potential compounding hazard or infrastructure overload.",
                "Coordinate multi-agency regional staging and review Command Map cluster."
            });
        }
    }

    if (!externalAlerts.empty() && !allIncidents.empty()) {
        for (const auto& ext : externalAlerts) {
            std::string extLow = toLowerStr(ext);
            for (const auto& inc : allIncidents) {
                if (inc.status == RESOLVED) continue;
                if (extLow.find(toLowerStr(inc.location)) != std::string::npos) {
                    alerts.push_back({
                        inc.id,
                        "Critical",
                        "External Threat Overlapping Active Incident #" + std::to_string(inc.id),
                        "External alert '" + ext + "' overlaps active incident location " + inc.location + ".",
                        "Review escalation risk and alert field units."
                    });
                }
            }
        }
    }

    return alerts;
}

bool IncidentIntelligenceEngine::saveAssessment(const AiIncidentAssessment& a) {
    if (!EocDatabase::instance().isOpen()) return false;
    QSqlDatabase db = EocDatabase::instance().connection();
    QSqlQuery q(db);
    q.prepare(
        "INSERT INTO ai_assessments "
        "(incident_id, recommended_severity, confidence, detected_type, detected_location, "
        " people_affected, casualties_reported, risks_text, services_text, missing_info_text, "
        " explanation, human_decision, human_operator, decided_at) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?) "
        "ON CONFLICT(incident_id) DO UPDATE SET "
        " recommended_severity=excluded.recommended_severity, confidence=excluded.confidence, "
        " detected_type=excluded.detected_type, detected_location=excluded.detected_location, "
        " people_affected=excluded.people_affected, casualties_reported=excluded.casualties_reported, "
        " risks_text=excluded.risks_text, services_text=excluded.services_text, "
        " missing_info_text=excluded.missing_info_text, explanation=excluded.explanation"
    );
    q.addBindValue(a.incidentId);
    q.addBindValue(QString::fromStdString(getPriorityName(a.recommendedSeverity)));
    q.addBindValue(a.confidence);
    q.addBindValue(QString::fromStdString(a.detectedType));
    q.addBindValue(QString::fromStdString(a.detectedLocation));
    q.addBindValue(a.extractedPeopleAffected);
    q.addBindValue(a.casualtiesOrInjuriesDetected ? 1 : 0);
    q.addBindValue(QString::fromStdString(joinStrings(a.immediateRisks)));
    q.addBindValue(QString::fromStdString(joinStrings(a.requiredServices)));
    q.addBindValue(QString::fromStdString(joinStrings(a.missingInformation)));
    q.addBindValue(QString::fromStdString(a.whatDetected + " | Why: " + a.whyDetected));
    q.addBindValue(QString::fromStdString(a.humanDecision));
    q.addBindValue(QString::fromStdString(a.humanOperator));
    q.addBindValue(QString::fromStdString(a.decidedAt));

    if (!q.exec()) {
        EventLogger::instance().log("AI", "ERROR", "Failed saving AI assessment: " + q.lastError().text().toStdString());
        return false;
    }
    return true;
}

bool IncidentIntelligenceEngine::loadAssessment(int incidentId, AiIncidentAssessment& out) const {
    if (!EocDatabase::instance().isOpen()) return false;
    QSqlQuery q(EocDatabase::instance().connection());
    q.prepare("SELECT incident_id, recommended_severity, confidence, detected_type, detected_location, "
              "people_affected, casualties_reported, risks_text, services_text, missing_info_text, "
              "explanation, human_decision, human_operator, decided_at FROM ai_assessments WHERE incident_id = ?");
    q.addBindValue(incidentId);
    if (!q.exec() || !q.next()) return false;

    out = AiIncidentAssessment{};
    out.incidentId = q.value(0).toInt();
    std::string sev = q.value(1).toString().toStdString();
    if (sev == "Critical") out.recommendedSeverity = CRITICAL;
    else if (sev == "High") out.recommendedSeverity = HIGH;
    else if (sev == "Medium") out.recommendedSeverity = MEDIUM;
    else out.recommendedSeverity = LOW;
    out.confidence = q.value(2).toDouble();
    out.detectedType = q.value(3).toString().toStdString();
    out.detectedLocation = q.value(4).toString().toStdString();
    out.extractedPeopleAffected = q.value(5).toInt();
    out.casualtiesOrInjuriesDetected = q.value(6).toInt() != 0;
    out.immediateRisks = splitJoined(q.value(7).toString().toStdString());
    out.requiredServices = splitJoined(q.value(8).toString().toStdString());
    out.missingInformation = splitJoined(q.value(9).toString().toStdString());
    out.whatDetected = q.value(10).toString().toStdString();
    out.humanDecision = q.value(11).toString().toStdString();
    out.humanOperator = q.value(12).toString().toStdString();
    out.decidedAt = q.value(13).toString().toStdString();
    return true;
}

std::vector<AiIncidentAssessment> IncidentIntelligenceEngine::loadAllAssessments() const {
    std::vector<AiIncidentAssessment> list;
    if (!EocDatabase::instance().isOpen()) return list;
    QSqlQuery q(EocDatabase::instance().connection());
    if (!q.exec("SELECT incident_id FROM ai_assessments ORDER BY incident_id DESC")) return list;
    while (q.next()) {
        AiIncidentAssessment a;
        if (loadAssessment(q.value(0).toInt(), a)) list.push_back(a);
    }
    return list;
}

bool IncidentIntelligenceEngine::recordHumanDecision(int incidentId,
                                                     const std::string& decision,
                                                     const std::string& operatorUsername,
                                                     Priority* applySeverityIfApproved) {
    if (!EocDatabase::instance().isOpen()) return false;
    QSqlDatabase db = EocDatabase::instance().connection();
    db.transaction();

    QSqlQuery q(db);
    q.prepare("UPDATE ai_assessments SET human_decision = ?, human_operator = ?, decided_at = ? WHERE incident_id = ?");
    q.addBindValue(QString::fromStdString(decision));
    q.addBindValue(QString::fromStdString(operatorUsername));
    q.addBindValue(QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss"));
    q.addBindValue(incidentId);

    if (!q.exec() || q.numRowsAffected() == 0) {
        db.rollback();
        return false;
    }

    if (applySeverityIfApproved != nullptr) {
        updateIncidentPriorityById(incidentId, *applySeverityIfApproved);
    }

    db.commit();
    EventLogger::instance().log("AI", "INFO",
                                "Operator '" + operatorUsername + "' recorded AI decision '" + decision +
                                    "' for Incident #" + std::to_string(incidentId));
    return true;
}

bool IncidentIntelligenceEngine::confirmDuplicateLink(int duplicateId,
                                                      int primaryId,
                                                      double similarityScore,
                                                      const std::string& reason,
                                                      const std::string& operatorUsername) {
    if (!linkDuplicateIncident(duplicateId, primaryId)) return false;
    if (EocDatabase::instance().isOpen()) {
        QSqlQuery q(EocDatabase::instance().connection());
        q.prepare(
            "INSERT OR REPLACE INTO incident_links "
            "(primary_incident_id, duplicate_incident_id, similarity_score, reason, confirmed_by, created_at) "
            "VALUES (?, ?, ?, ?, ?, ?)"
        );
        q.addBindValue(primaryId);
        q.addBindValue(duplicateId);
        q.addBindValue(similarityScore);
        q.addBindValue(QString::fromStdString(reason));
        q.addBindValue(QString::fromStdString(operatorUsername));
        q.addBindValue(QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss"));
        q.exec();
    }
    return true;
}
