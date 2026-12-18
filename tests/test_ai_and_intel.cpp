#include "../ai/incident_intelligence.h"
#include "../common/config/env_config.h"
#include "../common/database/eoc_database.h"
#include "../fleet/fleet.h"
#include "../incident/incident.h"
#include "../integrations/external_data_service.h"

#include <QCoreApplication>
#include <cstdio>
#include <iostream>
#include <string>
#include <vector>

#define CHECK(cond, msg)                                                                  \
    do {                                                                                  \
        if (!(cond)) {                                                                    \
            std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << " -> " << (msg)      \
                      << "\n";                                                            \
            return 1;                                                                     \
        }                                                                                 \
    } while (0)

int testCoordinateAndExtendedIncidentValidation() {
    const std::string incFile = "tests/tmp_ai_incidents.txt";
    std::remove(incFile.c_str());
    setIncidentsDataFile(incFile);
    clearIncidentsInMemory();

    std::string err;
    CHECK(!validateCoordinates(95.0, 73.0, err), "Reject latitude > 90");
    CHECK(!validateCoordinates(33.6, -181.0, err), "Reject longitude < -180");
    CHECK(validateCoordinates(33.6844, 73.0479, err), "Accept valid Islamabad coordinates");

    Incident bad;
    bad.type = "Flood";
    bad.location = "Sector G-9";
    bad.description = "Too";
    bad.priority = HIGH;
    bad.hasCoordinates = true;
    bad.latitude = 120.0;
    bad.longitude = 73.0;
    CHECK(!addIncidentRecord(bad), "Reject incident with invalid coordinates");

    Incident good;
    good.type = "Flood";
    good.location = "Islamabad Sector G-9";
    good.description = "Heavy rainfall has caused flooding near a residential area. Several families are trapped, and the water level is increasing.";
    good.priority = MEDIUM;
    good.hasCoordinates = true;
    good.latitude = 33.6844;
    good.longitude = 73.0479;
    int newId = 0;
    CHECK(addIncidentRecord(good, &newId) && newId == 1, "Accept valid extended incident");

    std::remove(incFile.c_str());
    std::cout << "[PASS] Coordinate & extended incident validation\n";
    return 0;
}

int testAiEngineAnalysisExplainabilityAndHumanApproval() {
    const std::string dbFile = "tests/tmp_ai_eoc.db";
    const std::string incFile = "tests/tmp_ai_inc2.txt";
    std::remove(dbFile.c_str());
    std::remove(incFile.c_str());

    CHECK(EocDatabase::instance().initialize(dbFile), "Initialize SQLite DB");
    setIncidentsDataFile(incFile);
    clearIncidentsInMemory();

    Incident flood;
    flood.type = "Emergency";
    flood.location = "Rawalpindi";
    flood.description = "Heavy rainfall has caused flooding near a residential area. Several families are trapped, and the water level is increasing.";
    flood.priority = MEDIUM;
    int id1 = 0;
    CHECK(addIncidentRecord(flood, &id1), "Register flood incident");

    std::vector<Vehicle> fleet;
    Vehicle amb;
    amb.id = 1; amb.type = "Ambulance"; amb.location = "Rawalpindi"; amb.status = AVAILABLE;
    fleet.push_back(amb);

    Incident saved;
    CHECK(getIncidentById(id1, saved), "Reload incident");

    auto assessment = IncidentIntelligenceEngine::instance().analyzeIncident(
        saved, fleet, {"[LIVE] Flood Warning in Rawalpindi"}
    );

    CHECK(assessment.detectedType == "Flood", "NLP extracted Flood type from description");
    CHECK(assessment.recommendedSeverity == CRITICAL, "Trapped families + rising water + external flood -> Critical");
    CHECK(assessment.casualtiesOrInjuriesDetected, "Trapped families flagged as life-safety/injury signal");
    CHECK(assessment.extractedPeopleAffected >= 10, "Extracted qualitative people affected");
    CHECK(!assessment.missingInformation.empty(), "Identified missing GPS/road information");
    CHECK(!assessment.whatDetected.empty() && !assessment.whyDetected.empty(), "Explainability populated");
    CHECK(assessment.confidence > 0.35 && assessment.confidence <= 0.95, "Honest bounded confidence");

    // Verify AI never silently replaces manual severity before human decision
    Incident checkBefore;
    CHECK(getIncidentById(id1, checkBefore) && checkBefore.priority == MEDIUM,
          "Manual severity must NOT be silently overwritten");

    CHECK(IncidentIntelligenceEngine::instance().saveAssessment(assessment), "Persist AI assessment in SQLite");

    Priority newSev = assessment.recommendedSeverity;
    CHECK(IncidentIntelligenceEngine::instance().recordHumanDecision(id1, "Accepted", "commander1", &newSev),
          "Human operator accepts AI severity recommendation");

    Incident checkAfter;
    CHECK(getIncidentById(id1, checkAfter) && checkAfter.priority == CRITICAL,
          "Priority updated only after explicit human approval");

    // Duplicate detection test (must suggest, never auto-merge)
    Incident floodDup;
    floodDup.type = "Flood";
    floodDup.location = "Rawalpindi";
    floodDup.description = "Flooding in Rawalpindi residential area with trapped families and rising water level.";
    floodDup.priority = HIGH;
    int id2 = 0;
    CHECK(addIncidentRecord(floodDup, &id2), "Register duplicate report");

    auto all = getIncidentsSnapshot();
    Incident savedDup;
    CHECK(getIncidentById(id2, savedDup), "Fetch duplicate candidate");
    auto dups = IncidentIntelligenceEngine::instance().detectDuplicates(savedDup, all);
    CHECK(!dups.empty() && dups[0].candidateIncidentId == id1, "Duplicate candidate #1 detected");

    CHECK(IncidentIntelligenceEngine::instance().confirmDuplicateLink(
              id2, id1, dups[0].similarityScore, dups[0].reason, "commander1"),
          "Human confirms duplicate link");
    CHECK(getIncidentById(id2, savedDup) && savedDup.duplicateOfId == id1, "Duplicate link preserved both records");

    // Escalation risk alert check (critical incident with no assigned vehicle)
    auto risks = IncidentIntelligenceEngine::instance().evaluateEscalationRisks(all, fleet);
    CHECK(!risks.empty(), "Escalation risks detected for unassigned Critical incident & cluster");

    EocDatabase::instance().close();
    std::remove(dbFile.c_str());
    std::remove(incFile.c_str());
    std::cout << "[PASS] AI Emergency Intelligence, Duplicate Detection & Human Approval\n";
    return 0;
}

int testExternalDataParsingAndSecurity() {
    const std::string dbFile = "tests/tmp_ext_eoc.db";
    std::remove(dbFile.c_str());
    CHECK(EocDatabase::instance().initialize(dbFile), "Open DB for external intel test");

    ExternalDataService svc;
    std::vector<ExternalIntelEvent> out;
    std::string err;

    // 1. Valid USGS GeoJSON parsing
    QByteArray usgsSample = R"({
        "type": "FeatureCollection",
        "features": [{
            "id": "us7000test",
            "properties": { "mag": 5.4, "place": "45 km N of Islamabad, Pakistan", "time": 1766000000000, "title": "M 5.4 - Islamabad" },
            "geometry": { "type": "Point", "coordinates": [73.05, 34.05, 10.0] }
        }]
    })";
    CHECK(svc.parseUsgsGeoJson(usgsSample, out, err), ("Parse valid USGS GeoJSON: " + err).c_str());
    CHECK(out.size() == 1 && out[0].severity == "High" && out[0].dataMode == "LIVE", "USGS event parsed accurately");

    // 2. Reject invalid coordinates / malformed JSON
    QByteArray badUsgs = R"({"features": [{"properties":{"mag":5.0},"geometry":{"coordinates":[999.0, 200.0]}}]})";
    out.clear();
    CHECK(svc.parseUsgsGeoJson(badUsgs, out, err) && out.empty(), "Out-of-range coordinates skipped safely");
    CHECK(!svc.parseUsgsGeoJson("{not-json", out, err), "Malformed JSON rejected");

    // 3. Open-Meteo Weather JSON parsing
    QByteArray weatherSample = R"({
        "current": { "time": "2026-12-18T14:00", "temperature_2m": 12.5, "precipitation": 24.0, "wind_speed_10m": 40.0, "weather_code": 95 }
    })";
    out.clear();
    CHECK(svc.parseOpenMeteoWeatherJson(weatherSample, 33.68, 73.05, out, err), "Parse Open-Meteo weather");
    CHECK(out.size() == 1 && out[0].severity == "Critical", "Heavy rain/storm mapped to Critical");

    // 4. Open-Meteo Flood JSON parsing
    QByteArray floodSample = R"({
        "daily": { "time": ["2026-12-18", "2026-12-19"], "river_discharge": [180.0, 520.5] }
    })";
    out.clear();
    CHECK(svc.parseOpenMeteoFloodJson(floodSample, 33.68, 73.05, out, err), "Parse Open-Meteo flood");
    CHECK(out.size() == 1 && out[0].severity == "Critical", "Peak discharge 520.5 mapped to Critical");

    // 5. OSRM route JSON parsing + honest traffic disclaimer
    RouteIntelligenceResult route;
    QByteArray osrmSample = R"({
        "routes": [{
            "distance": 12500.0,
            "duration": 900.0,
            "geometry": { "coordinates": [[73.01, 33.65], [73.05, 33.70]] }
        }]
    })";
    CHECK(svc.parseOsrmRouteJson(osrmSample, route, err), "Parse OSRM route JSON");
    CHECK(route.distanceKm > 12.4 && route.polylineLatLon.size() == 2, "Route distance & polyline extracted");

    // 6. Unconfigured API-key providers must honestly report NOT CONFIGURED
    auto health = svc.getProviderHealth();
    bool foundNotConfigured = false;
    for (const auto& h : health) {
        if (h.requiresKey && !EnvConfig::instance().hasVar(h.envVarName) && h.status == "NOT_CONFIGURED") {
            foundNotConfigured = true;
        }
    }
    CHECK(foundNotConfigured, "Credentialed APIs without keys must report NOT_CONFIGURED");

    // 7. Verified local city lookup
    GeoLookupResult geo;
    CHECK(svc.lookupLocalVerifiedCity("Islamabad", geo) && geo.source == "Local Verified City Lookup",
          "Verified local city lookup works offline");

    EocDatabase::instance().close();
    std::remove(dbFile.c_str());
    std::cout << "[PASS] External Data Parsing, Validation, Geocoding & Provider Config Checks\n";
    return 0;
}

int main(int argc, char* argv[]) {
    QCoreApplication app(argc, argv);
    int rc = 0;
    rc |= testCoordinateAndExtendedIncidentValidation();
    rc |= testAiEngineAnalysisExplainabilityAndHumanApproval();
    rc |= testExternalDataParsingAndSecurity();
    if (rc == 0) {
        std::cout << "\nALL TAYYABA AI & LIVE DATA TESTS PASSED!\n";
    }
    return rc;
}
