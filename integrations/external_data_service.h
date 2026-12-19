#ifndef EXTERNAL_DATA_SERVICE_H
#define EXTERNAL_DATA_SERVICE_H

#include "../common/config/env_config.h"
#include "../incident/incident.h"

#include <QNetworkAccessManager>
#include <QObject>
#include <QTimer>
#include <functional>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

struct ExternalIntelEvent {
    int id = 0;
    std::string externalKey;
    std::string source;      // e.g. "USGS Earthquake Feed", "Open-Meteo Weather", "Open-Meteo Flood"
    std::string category;    // "Earthquake", "Weather", "Flood", "Traffic"
    std::string title;
    std::string location;
    double latitude = 0.0;
    double longitude = 0.0;
    std::string severity;    // "Critical", "High", "Medium", "Low"
    std::string metricValue; // e.g. "M 5.1", "Rain 18.4 mm/h", "Discharge 420 m3/s"
    std::string eventTime;
    std::string fetchedAt;
    long long fetchedEpoch = 0;
    std::string dataMode;    // "LIVE", "CACHED", "SIMULATED_DEMO"
    std::string summary;
    int linkedIncidentId = 0;
    bool stale = false;
};

struct ProviderRuntimeHealth {
    std::string providerName;
    std::string category;
    std::string status;      // "ONLINE", "CACHED", "OFFLINE", "NOT_CONFIGURED", "RATE_LIMITED"
    std::string dataMode;
    std::string lastSuccess;
    std::string lastAttempt;
    std::string lastError;
    bool requiresKey = false;
    std::string envVarName;
};

struct RouteIntelligenceResult {
    bool success = false;
    double distanceKm = 0.0;
    double durationMin = 0.0;
    std::vector<std::pair<double, double>> polylineLatLon;
    std::string source;
    std::string trafficDisclaimer;
    std::string errorMessage;
};

struct GeoLookupResult {
    bool success = false;
    double latitude = 0.0;
    double longitude = 0.0;
    std::string displayName;
    std::string source;  // "Live Nominatim API" or "Local Verified City Lookup"
    std::string errorMessage;
};

class ExternalDataService : public QObject {
public:
    explicit ExternalDataService(QObject* parent = nullptr);

    void startAutoPolling(int intervalSec = 180);
    void stopAutoPolling();
    void setPollingInterval(int intervalSec);
    int pollingInterval() const;

    void fetchAllPublicFeeds(double centerLat = 33.6844, double centerLon = 73.0479);
    void fetchOpenMeteoWeather(double lat, double lon, int retryLeft = 1);
    void fetchOpenMeteoFlood(double lat, double lon, int retryLeft = 1);
    void fetchUsgsEarthquakes(int retryLeft = 1);

    // Pure parsing/validation helpers (independently unit-testable offline!)
    bool parseUsgsGeoJson(const QByteArray& jsonBytes,
                          std::vector<ExternalIntelEvent>& outEvents,
                          std::string& errorOut) const;
    bool parseOpenMeteoWeatherJson(const QByteArray& jsonBytes,
                                   double lat,
                                   double lon,
                                   std::vector<ExternalIntelEvent>& outEvents,
                                   std::string& errorOut) const;
    bool parseOpenMeteoFloodJson(const QByteArray& jsonBytes,
                                 double lat,
                                 double lon,
                                 std::vector<ExternalIntelEvent>& outEvents,
                                 std::string& errorOut) const;
    bool parseNominatimJson(const QByteArray& jsonBytes, GeoLookupResult& outGeo, std::string& errorOut) const;
    bool parseOsrmRouteJson(const QByteArray& jsonBytes, RouteIntelligenceResult& outRoute, std::string& errorOut) const;

    // Geocoding & Routing (with verified offline city fallback for geocoding)
    void geocodeLocationAsync(const std::string& query, std::function<void(const GeoLookupResult&)> cb);
    bool lookupLocalVerifiedCity(const std::string& locationName, GeoLookupResult& outGeo) const;
    void fetchRouteAsync(double fromLat, double fromLon, double toLat, double toLon,
                         std::function<void(const RouteIntelligenceResult&)> cb);

    // Persistence & Queries
    void loadCachedEventsFromDb();
    bool linkEventToIncident(int eventId, int incidentId);
    std::vector<ExternalIntelEvent> getEvents(bool markStaleIfOld = true) const;
    std::vector<std::string> getActiveHazardSummaries() const;
    std::vector<ProviderRuntimeHealth> getProviderHealth() const;

    // Explicit clearly-labeled demonstration data loader (never disguised as LIVE!)
    void injectExplicitDemoEvent(const std::string& category,
                                 const std::string& title,
                                 const std::string& location,
                                 double lat,
                                 double lon,
                                 const std::string& severity,
                                 const std::string& metric);

    void setDataUpdatedCallback(std::function<void()> cb);

private:
    void upsertEvents(const std::vector<ExternalIntelEvent>& newEvents);
    void updateHealth(const std::string& provider,
                      const std::string& status,
                      const std::string& dataMode,
                      const std::string& errorMsg,
                      bool isSuccess);

    QNetworkAccessManager* nam_ = nullptr;
    QTimer* pollTimer_ = nullptr;
    int intervalSec_ = 180;
    long long lastNominatimMs_ = 0;

    mutable std::mutex mutex_;
    std::vector<ExternalIntelEvent> events_;
    std::vector<ProviderRuntimeHealth> health_;
    std::function<void()> onUpdated_;
};

#endif
