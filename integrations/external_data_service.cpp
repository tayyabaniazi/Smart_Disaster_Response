#include "external_data_service.h"
#include "../common/database/eoc_database.h"
#include "../common/logging/event_logger.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSqlError>
#include <QSqlQuery>
#include <QUrl>

#include <algorithm>
#include <cctype>
#include <cmath>

namespace {
std::string lowerCopy(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string nowIsoStr() {
    return QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss").toStdString();
}

bool validLatLon(double lat, double lon) {
    return !std::isnan(lat) && !std::isnan(lon) && lat >= -90.0 && lat <= 90.0 && lon >= -180.0 && lon <= 180.0;
}

QString weatherDescriptionFromWmo(int code) {
    if (code >= 95) return "Thunderstorm / Severe Storm";
    if (code >= 80) return "Heavy Rain Showers";
    if (code >= 61) return "Moderate to Heavy Rain";
    if (code >= 51) return "Drizzle";
    if (code == 45 || code == 48) return "Dense Fog";
    if (code >= 1 && code <= 3) return "Cloudy";
    return "Clear Sky";
}
}  // namespace

ExternalDataService::ExternalDataService(QObject* parent) : QObject(parent) {
    nam_ = new QNetworkAccessManager(this);
    pollTimer_ = new QTimer(this);

    auto cfgs = EnvConfig::instance().getProviderStatuses();
    for (const auto& c : cfgs) {
        ProviderRuntimeHealth h;
        h.providerName = c.providerName;
        h.category = c.category;
        h.requiresKey = c.requiresKey;
        h.envVarName = c.envVarName;
        if (c.requiresKey && !c.configured) {
            h.status = "NOT_CONFIGURED";
            h.dataMode = "NOT_CONFIGURED";
            h.lastError = c.notes;
        } else {
            h.status = "IDLE";
            h.dataMode = "LIVE";
        }
        health_.push_back(h);
    }

    QObject::connect(pollTimer_, &QTimer::timeout, this, [this]() {
        fetchAllPublicFeeds();
    });
}

void ExternalDataService::setDataUpdatedCallback(std::function<void()> cb) {
    std::lock_guard<std::mutex> lock(mutex_);
    onUpdated_ = std::move(cb);
}

void ExternalDataService::startAutoPolling(int intervalSec) {
    intervalSec_ = std::max(30, intervalSec);
    pollTimer_->start(intervalSec_ * 1000);
}

void ExternalDataService::stopAutoPolling() {
    if (pollTimer_->isActive()) pollTimer_->stop();
}

void ExternalDataService::setPollingInterval(int intervalSec) {
    intervalSec_ = std::max(30, intervalSec);
    if (pollTimer_->isActive()) {
        pollTimer_->start(intervalSec_ * 1000);
    }
}

int ExternalDataService::pollingInterval() const {
    return intervalSec_;
}

void ExternalDataService::fetchAllPublicFeeds(double centerLat, double centerLon) {
    if (!validLatLon(centerLat, centerLon)) {
        centerLat = 33.6844;
        centerLon = 73.0479;
    }
    fetchOpenMeteoWeather(centerLat, centerLon);
    fetchOpenMeteoFlood(centerLat, centerLon);
    fetchUsgsEarthquakes();
}

void ExternalDataService::updateHealth(const std::string& provider,
                                       const std::string& status,
                                       const std::string& dataMode,
                                       const std::string& errorMsg,
                                       bool isSuccess) {
    std::string nowStr = nowIsoStr();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (auto& h : health_) {
            if (h.providerName == provider) {
                h.status = status;
                h.dataMode = dataMode;
                h.lastAttempt = nowStr;
                if (isSuccess) {
                    h.lastSuccess = nowStr;
                    h.lastError.clear();
                } else {
                    h.lastError = errorMsg;
                }
                break;
            }
        }
    }

    if (EocDatabase::instance().isOpen()) {
        QSqlQuery q(EocDatabase::instance().connection());
        q.prepare(
            "INSERT INTO integration_health (provider_name, status, data_mode, last_success, last_attempt, last_error) "
            "VALUES (?, ?, ?, ?, ?, ?) "
            "ON CONFLICT(provider_name) DO UPDATE SET status=excluded.status, data_mode=excluded.data_mode, "
            "last_success=CASE WHEN excluded.last_success != '' THEN excluded.last_success ELSE integration_health.last_success END, "
            "last_attempt=excluded.last_attempt, last_error=excluded.last_error"
        );
        q.addBindValue(QString::fromStdString(provider));
        q.addBindValue(QString::fromStdString(status));
        q.addBindValue(QString::fromStdString(dataMode));
        q.addBindValue(QString::fromStdString(isSuccess ? nowStr : ""));
        q.addBindValue(QString::fromStdString(nowStr));
        q.addBindValue(QString::fromStdString(errorMsg));
        q.exec();
    }
}

void ExternalDataService::upsertEvents(const std::vector<ExternalIntelEvent>& newEvents) {
    if (newEvents.empty()) return;

    std::function<void()> cb;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& ev : newEvents) {
            bool found = false;
            for (auto& existing : events_) {
                if (!ev.externalKey.empty() && existing.externalKey == ev.externalKey) {
                    int keepLinked = existing.linkedIncidentId;
                    int keepId = existing.id;
                    existing = ev;
                    existing.id = keepId;
                    existing.linkedIncidentId = keepLinked;
                    found = true;
                    break;
                }
            }
            if (!found) {
                ExternalIntelEvent copy = ev;
                if (copy.id == 0) copy.id = static_cast<int>(events_.size()) + 1;
                events_.push_back(copy);
            }
        }
        if (events_.size() > 250) {
            events_.erase(events_.begin(), events_.begin() + static_cast<long>(events_.size() - 250));
        }
        cb = onUpdated_;
    }

    if (EocDatabase::instance().isOpen()) {
        QSqlDatabase db = EocDatabase::instance().connection();
        db.transaction();
        QSqlQuery q(db);
        q.prepare(
            "INSERT INTO external_intel_events "
            "(external_key, source, category, title, location, latitude, longitude, severity, metric_value, event_time, fetched_at, data_mode, raw_summary) "
            "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?) "
            "ON CONFLICT(external_key) DO UPDATE SET "
            " severity=excluded.severity, metric_value=excluded.metric_value, fetched_at=excluded.fetched_at, "
            " data_mode=excluded.data_mode, raw_summary=excluded.raw_summary"
        );
        for (const auto& ev : newEvents) {
            q.addBindValue(QString::fromStdString(ev.externalKey));
            q.addBindValue(QString::fromStdString(ev.source));
            q.addBindValue(QString::fromStdString(ev.category));
            q.addBindValue(QString::fromStdString(ev.title));
            q.addBindValue(QString::fromStdString(ev.location));
            q.addBindValue(ev.latitude);
            q.addBindValue(ev.longitude);
            q.addBindValue(QString::fromStdString(ev.severity));
            q.addBindValue(QString::fromStdString(ev.metricValue));
            q.addBindValue(QString::fromStdString(ev.eventTime));
            q.addBindValue(QString::fromStdString(ev.fetchedAt));
            q.addBindValue(QString::fromStdString(ev.dataMode));
            q.addBindValue(QString::fromStdString(ev.summary));
            q.exec();
        }
        db.commit();
        loadCachedEventsFromDb();
    }

    if (cb) cb();
}

void ExternalDataService::fetchOpenMeteoWeather(double lat, double lon, int retryLeft) {
    QString url = QString(
        "https://api.open-meteo.com/v1/forecast?latitude=%1&longitude=%2"
        "&current=temperature_2m,precipitation,rain,wind_speed_10m,weather_code&timezone=auto"
    ).arg(lat, 0, 'f', 4).arg(lon, 0, 'f', 4);

    QNetworkRequest req{QUrl(url)};
    req.setTransferTimeout(8000);
    req.setHeader(QNetworkRequest::UserAgentHeader, "SmartDisasterResponseEOC/2.0");

    QNetworkReply* reply = nam_->get(req);
    QObject::connect(reply, &QNetworkReply::finished, this, [this, reply, lat, lon, retryLeft]() {
        reply->deleteLater();
        const std::string prov = "Open-Meteo Weather & Alerts";
        int httpCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();

        if (httpCode == 429) {
            updateHealth(prov, "RATE_LIMITED", "CACHED", "HTTP 429 Rate Limit from Open-Meteo", false);
            return;
        }
        if (reply->error() != QNetworkReply::NoError) {
            if (retryLeft > 0) {
                fetchOpenMeteoWeather(lat, lon, retryLeft - 1);
                return;
            }
            std::string err = reply->errorString().toStdString();
            updateHealth(prov, "OFFLINE", "CACHED", err, false);
            EventLogger::instance().log("INTEL", "WARN", prov + " fetch failed: " + err);
            return;
        }

        std::vector<ExternalIntelEvent> parsed;
        std::string parseErr;
        if (!parseOpenMeteoWeatherJson(reply->readAll(), lat, lon, parsed, parseErr)) {
            updateHealth(prov, "ERROR", "CACHED", parseErr, false);
            return;
        }
        upsertEvents(parsed);
        updateHealth(prov, "ONLINE", "LIVE", "", true);
        EventLogger::instance().log("INTEL", "INFO", "Fetched live weather intelligence from Open-Meteo.");
    });
}

void ExternalDataService::fetchOpenMeteoFlood(double lat, double lon, int retryLeft) {
    QString url = QString(
        "https://flood-api.open-meteo.com/v1/flood?latitude=%1&longitude=%2"
        "&daily=river_discharge&forecast_days=3"
    ).arg(lat, 0, 'f', 4).arg(lon, 0, 'f', 4);

    QNetworkRequest req{QUrl(url)};
    req.setTransferTimeout(8000);
    req.setHeader(QNetworkRequest::UserAgentHeader, "SmartDisasterResponseEOC/2.0");

    QNetworkReply* reply = nam_->get(req);
    QObject::connect(reply, &QNetworkReply::finished, this, [this, reply, lat, lon, retryLeft]() {
        reply->deleteLater();
        const std::string prov = "Open-Meteo Flood Monitoring";
        int httpCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();

        if (httpCode == 429) {
            updateHealth(prov, "RATE_LIMITED", "CACHED", "HTTP 429 Rate Limit", false);
            return;
        }
        if (reply->error() != QNetworkReply::NoError) {
            if (retryLeft > 0) {
                fetchOpenMeteoFlood(lat, lon, retryLeft - 1);
                return;
            }
            updateHealth(prov, "OFFLINE", "CACHED", reply->errorString().toStdString(), false);
            return;
        }

        std::vector<ExternalIntelEvent> parsed;
        std::string parseErr;
        if (!parseOpenMeteoFloodJson(reply->readAll(), lat, lon, parsed, parseErr)) {
            updateHealth(prov, "ERROR", "CACHED", parseErr, false);
            return;
        }
        upsertEvents(parsed);
        updateHealth(prov, "ONLINE", "LIVE", "", true);
        EventLogger::instance().log("INTEL", "INFO", "Fetched live flood/river discharge data from Open-Meteo Flood API.");
    });
}

void ExternalDataService::fetchUsgsEarthquakes(int retryLeft) {
    QNetworkRequest req{QUrl("https://earthquake.usgs.gov/earthquakes/feed/v1.0/summary/2.5_day.geojson")};
    req.setTransferTimeout(8000);
    req.setHeader(QNetworkRequest::UserAgentHeader, "SmartDisasterResponseEOC/2.0");

    QNetworkReply* reply = nam_->get(req);
    QObject::connect(reply, &QNetworkReply::finished, this, [this, reply, retryLeft]() {
        reply->deleteLater();
        const std::string prov = "USGS Earthquake Hazards Feed";
        if (reply->error() != QNetworkReply::NoError) {
            if (retryLeft > 0) {
                fetchUsgsEarthquakes(retryLeft - 1);
                return;
            }
            updateHealth(prov, "OFFLINE", "CACHED", reply->errorString().toStdString(), false);
            return;
        }

        std::vector<ExternalIntelEvent> parsed;
        std::string parseErr;
        if (!parseUsgsGeoJson(reply->readAll(), parsed, parseErr)) {
            updateHealth(prov, "ERROR", "CACHED", parseErr, false);
            return;
        }
        upsertEvents(parsed);
        updateHealth(prov, "ONLINE", "LIVE", "", true);
        EventLogger::instance().log("INTEL", "INFO",
                                    "Fetched " + std::to_string(parsed.size()) + " seismic event(s) from USGS GeoJSON.");
    });
}

bool ExternalDataService::parseUsgsGeoJson(const QByteArray& jsonBytes,
                                           std::vector<ExternalIntelEvent>& outEvents,
                                           std::string& errorOut) const {
    QJsonParseError err {};
    QJsonDocument doc = QJsonDocument::fromJson(jsonBytes, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        errorOut = "Invalid USGS GeoJSON: " + err.errorString().toStdString();
        return false;
    }

    QJsonObject root = doc.object();
    if (!root.contains("features") || !root.value("features").isArray()) {
        errorOut = "USGS GeoJSON missing features[] array";
        return false;
    }

    QJsonArray features = root.value("features").toArray();
    long long nowEp = QDateTime::currentSecsSinceEpoch();
    std::string nowStr = nowIsoStr();

    int countLimit = 0;
    for (const auto& val : features) {
        if (!val.isObject()) continue;
        QJsonObject feat = val.toObject();
        QJsonObject props = feat.value("properties").toObject();
        QJsonObject geom = feat.value("geometry").toObject();
        QJsonArray coords = geom.value("coordinates").toArray();

        if (coords.size() < 2) continue;
        double lon = coords[0].toDouble(999.0);
        double lat = coords[1].toDouble(999.0);
        if (!validLatLon(lat, lon)) continue;

        double mag = props.value("mag").toDouble(-1.0);
        if (mag < 0.0) continue;
        QString place = props.value("place").toString("Unknown Region");
        qint64 timeMs = static_cast<qint64>(props.value("time").toDouble(0));
        QString eventTimeStr = timeMs > 0
            ? QDateTime::fromMSecsSinceEpoch(timeMs).toString("yyyy-MM-dd HH:mm:ss")
            : QString::fromStdString(nowStr);

        std::string sev = "Low";
        if (mag >= 6.0) sev = "Critical";
        else if (mag >= 5.0) sev = "High";
        else if (mag >= 4.0) sev = "Medium";

        QString idStr = feat.value("id").toString();
        ExternalIntelEvent ev;
        ev.externalKey = "usgs:" + (idStr.isEmpty() ? place.toStdString() + eventTimeStr.toStdString() : idStr.toStdString());
        ev.source = "USGS Earthquake Hazards Feed";
        ev.category = "Earthquake";
        ev.title = "Earthquake M" + QString::number(mag, 'f', 1).toStdString() + " — " + place.toStdString();
        ev.location = place.toStdString();
        ev.latitude = lat;
        ev.longitude = lon;
        ev.severity = sev;
        ev.metricValue = "M " + QString::number(mag, 'f', 1).toStdString();
        ev.eventTime = eventTimeStr.toStdString();
        ev.fetchedAt = nowStr;
        ev.fetchedEpoch = nowEp;
        ev.dataMode = "LIVE";
        ev.summary = props.value("title").toString().toStdString();
        outEvents.push_back(ev);

        if (++countLimit >= 25) break;
    }
    return true;
}

bool ExternalDataService::parseOpenMeteoWeatherJson(const QByteArray& jsonBytes,
                                                    double lat,
                                                    double lon,
                                                    std::vector<ExternalIntelEvent>& outEvents,
                                                    std::string& errorOut) const {
    if (!validLatLon(lat, lon)) {
        errorOut = "Invalid coordinates for Open-Meteo parser";
        return false;
    }

    QJsonParseError err {};
    QJsonDocument doc = QJsonDocument::fromJson(jsonBytes, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        errorOut = "Invalid Open-Meteo Weather JSON";
        return false;
    }

    QJsonObject root = doc.object();
    if (!root.contains("current") || !root.value("current").isObject()) {
        errorOut = "Open-Meteo JSON missing 'current' object";
        return false;
    }

    QJsonObject cur = root.value("current").toObject();
    double temp = cur.value("temperature_2m").toDouble(0.0);
    double precip = cur.value("precipitation").toDouble(0.0);
    double wind = cur.value("wind_speed_10m").toDouble(0.0);
    int wmo = cur.value("weather_code").toInt(0);
    QString obsTime = cur.value("time").toString(QString::fromStdString(nowIsoStr()));

    std::string sev = "Low";
    if (wmo >= 95 || precip >= 20.0 || wind >= 70.0) sev = "Critical";
    else if (wmo >= 80 || precip >= 8.0 || wind >= 45.0) sev = "High";
    else if (precip >= 2.0 || wind >= 25.0) sev = "Medium";

    ExternalIntelEvent ev;
    ev.externalKey = "openmeteo_weather:" + std::to_string(static_cast<int>(std::round(lat * 10))) + "_" +
                     std::to_string(static_cast<int>(std::round(lon * 10)));
    ev.source = "Open-Meteo Weather & Alerts";
    ev.category = "Weather";
    ev.title = weatherDescriptionFromWmo(wmo).toStdString() + " (" +
               QString::number(temp, 'f', 1).toStdString() + " C)";
    ev.location = "Coord (" + QString::number(lat, 'f', 2).toStdString() + ", " +
                  QString::number(lon, 'f', 2).toStdString() + ")";
    ev.latitude = lat;
    ev.longitude = lon;
    ev.severity = sev;
    ev.metricValue = "Temp " + QString::number(temp, 'f', 1).toStdString() + "C | Rain " +
                     QString::number(precip, 'f', 1).toStdString() + "mm | Wind " +
                     QString::number(wind, 'f', 1).toStdString() + "km/h";
    ev.eventTime = obsTime.toStdString();
    ev.fetchedAt = nowIsoStr();
    ev.fetchedEpoch = QDateTime::currentSecsSinceEpoch();
    ev.dataMode = "LIVE";
    ev.summary = ev.metricValue;
    outEvents.push_back(ev);
    return true;
}

bool ExternalDataService::parseOpenMeteoFloodJson(const QByteArray& jsonBytes,
                                                  double lat,
                                                  double lon,
                                                  std::vector<ExternalIntelEvent>& outEvents,
                                                  std::string& errorOut) const {
    QJsonParseError err {};
    QJsonDocument doc = QJsonDocument::fromJson(jsonBytes, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        errorOut = "Invalid Open-Meteo Flood JSON";
        return false;
    }

    QJsonObject daily = doc.object().value("daily").toObject();
    QJsonArray times = daily.value("time").toArray();
    QJsonArray disch = daily.value("river_discharge").toArray();
    if (times.isEmpty() || disch.isEmpty()) {
        errorOut = "Open-Meteo Flood JSON missing daily.river_discharge";
        return false;
    }

    double maxDischarge = 0.0;
    for (const auto& d : disch) {
        if (!d.isNull()) maxDischarge = std::max(maxDischarge, d.toDouble(0.0));
    }

    std::string sev = "Low";
    if (maxDischarge >= 500.0) sev = "Critical";
    else if (maxDischarge >= 200.0) sev = "High";
    else if (maxDischarge >= 75.0) sev = "Medium";

    ExternalIntelEvent ev;
    ev.externalKey = "openmeteo_flood:" + std::to_string(static_cast<int>(std::round(lat * 10))) + "_" +
                     std::to_string(static_cast<int>(std::round(lon * 10)));
    ev.source = "Open-Meteo Flood Monitoring";
    ev.category = "Flood";
    ev.title = "River Discharge Monitoring (3-Day Peak: " +
               QString::number(maxDischarge, 'f', 1).toStdString() + " m3/s)";
    ev.location = "Basin (" + QString::number(lat, 'f', 2).toStdString() + ", " +
                  QString::number(lon, 'f', 2).toStdString() + ")";
    ev.latitude = lat;
    ev.longitude = lon;
    ev.severity = sev;
    ev.metricValue = QString::number(maxDischarge, 'f', 1).toStdString() + " m3/s";
    ev.eventTime = times[0].toString().toStdString();
    ev.fetchedAt = nowIsoStr();
    ev.fetchedEpoch = QDateTime::currentSecsSinceEpoch();
    ev.dataMode = "LIVE";
    ev.summary = "GloFAS peak forecasted river discharge: " + ev.metricValue;
    outEvents.push_back(ev);
    return true;
}

bool ExternalDataService::parseNominatimJson(const QByteArray& jsonBytes,
                                             GeoLookupResult& outGeo,
                                             std::string& errorOut) const {
    QJsonParseError err {};
    QJsonDocument doc = QJsonDocument::fromJson(jsonBytes, &err);
    if (err.error != QJsonParseError::NoError || !doc.isArray()) {
        errorOut = "Invalid Nominatim JSON";
        return false;
    }
    QJsonArray arr = doc.array();
    if (arr.isEmpty() || !arr[0].isObject()) {
        errorOut = "No geocoding match returned";
        return false;
    }
    QJsonObject obj = arr[0].toObject();
    bool okLat = false, okLon = false;
    double lat = obj.value("lat").toString().toDouble(&okLat);
    double lon = obj.value("lon").toString().toDouble(&okLon);
    if (!okLat || !okLon || !validLatLon(lat, lon)) {
        errorOut = "Invalid coordinates in Nominatim response";
        return false;
    }
    outGeo.success = true;
    outGeo.latitude = lat;
    outGeo.longitude = lon;
    outGeo.displayName = obj.value("display_name").toString().toStdString();
    outGeo.source = "Live Nominatim API";
    return true;
}

bool ExternalDataService::parseOsrmRouteJson(const QByteArray& jsonBytes,
                                             RouteIntelligenceResult& outRoute,
                                             std::string& errorOut) const {
    QJsonParseError err {};
    QJsonDocument doc = QJsonDocument::fromJson(jsonBytes, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        errorOut = "Invalid OSRM JSON";
        return false;
    }
    QJsonObject root = doc.object();
    QJsonArray routes = root.value("routes").toArray();
    if (routes.isEmpty()) {
        errorOut = "OSRM returned no routes";
        return false;
    }
    QJsonObject r0 = routes[0].toObject();
    outRoute.distanceKm = r0.value("distance").toDouble(0.0) / 1000.0;
    outRoute.durationMin = r0.value("duration").toDouble(0.0) / 60.0;

    QJsonArray coords = r0.value("geometry").toObject().value("coordinates").toArray();
    for (const auto& pt : coords) {
        QJsonArray pair = pt.toArray();
        if (pair.size() >= 2) {
            double lon = pair[0].toDouble();
            double lat = pair[1].toDouble();
            if (validLatLon(lat, lon)) {
                outRoute.polylineLatLon.emplace_back(lat, lon);
            }
        }
    }
    outRoute.success = true;
    outRoute.source = "OSRM Public Routing";
    outRoute.trafficDisclaimer = EnvConfig::instance().hasVar("TOMTOM_API_KEY")
        ? "Live traffic integration configured"
        : "Road geometry from OSRM; live road closures/congestion NOT AVAILABLE (TOMTOM_API_KEY not configured)";
    return true;
}

bool ExternalDataService::lookupLocalVerifiedCity(const std::string& locationName, GeoLookupResult& outGeo) const {
    struct CityCoord { const char* name; double lat; double lon; };
    static const CityCoord cities[] = {
        {"islamabad", 33.6844, 73.0479},
        {"rawalpindi", 33.5651, 73.0169},
        {"lahore", 31.5204, 74.3587},
        {"karachi", 24.8607, 67.0011},
        {"peshawar", 34.0151, 71.5249},
        {"quetta", 30.1798, 66.9750},
        {"multan", 30.1575, 71.5249},
        {"faisalabad", 31.4504, 73.1350},
        {"sialkot", 32.4945, 74.5229},
        {"muzaffarabad", 34.3700, 73.4711},
        {"gilgit", 35.9208, 74.3144},
        {"skardu", 35.2971, 75.6333},
        {"swat", 35.2227, 72.4258},
        {"hyderabad", 25.3960, 68.3578}
    };

    std::string low = lowerCopy(locationName);
    for (const auto& c : cities) {
        if (low.find(c.name) != std::string::npos) {
            outGeo.success = true;
            outGeo.latitude = c.lat;
            outGeo.longitude = c.lon;
            outGeo.displayName = std::string(c.name) + ", Pakistan";
            outGeo.source = "Local Verified City Lookup";
            return true;
        }
    }
    return false;
}

void ExternalDataService::geocodeLocationAsync(const std::string& query, std::function<void(const GeoLookupResult&)> cb) {
    GeoLookupResult local;
    long long nowMs = QDateTime::currentMSecsSinceEpoch();
    if (nowMs - lastNominatimMs_ < 1100) {
        if (lookupLocalVerifiedCity(query, local)) {
            if (cb) cb(local);
            return;
        }
    }
    lastNominatimMs_ = nowMs;

    QString url = "https://nominatim.openstreetmap.org/search?format=json&limit=1&q=" +
                  QUrl::toPercentEncoding(QString::fromStdString(query));
    QNetworkRequest req{QUrl(url)};
    req.setTransferTimeout(6000);
    req.setHeader(QNetworkRequest::UserAgentHeader, "SmartDisasterResponseEOC/2.0 (university-project)");

    QNetworkReply* reply = nam_->get(req);
    QObject::connect(reply, &QNetworkReply::finished, this, [this, reply, query, cb]() {
        reply->deleteLater();
        GeoLookupResult res;
        std::string err;
        if (reply->error() == QNetworkReply::NoError && parseNominatimJson(reply->readAll(), res, err)) {
            updateHealth("OpenStreetMap Nominatim", "ONLINE", "LIVE", "", true);
            if (cb) cb(res);
            return;
        }
        updateHealth("OpenStreetMap Nominatim", "OFFLINE", "CACHED", reply->errorString().toStdString(), false);
        if (lookupLocalVerifiedCity(query, res)) {
            if (cb) cb(res);
        } else {
            res.errorMessage = "Geocoding failed (offline/not found): " + reply->errorString().toStdString();
            if (cb) cb(res);
        }
    });
}

void ExternalDataService::fetchRouteAsync(double fromLat, double fromLon, double toLat, double toLon,
                                          std::function<void(const RouteIntelligenceResult&)> cb) {
    if (!validLatLon(fromLat, fromLon) || !validLatLon(toLat, toLon)) {
        RouteIntelligenceResult bad;
        bad.errorMessage = "Invalid route coordinates.";
        if (cb) cb(bad);
        return;
    }

    QString url = QString("https://router.project-osrm.org/route/v1/driving/%1,%2;%3,%4?overview=full&geometries=geojson")
                      .arg(fromLon, 0, 'f', 5).arg(fromLat, 0, 'f', 5)
                      .arg(toLon, 0, 'f', 5).arg(toLat, 0, 'f', 5);
    QNetworkRequest req{QUrl(url)};
    req.setTransferTimeout(7000);
    req.setHeader(QNetworkRequest::UserAgentHeader, "SmartDisasterResponseEOC/2.0");

    QNetworkReply* reply = nam_->get(req);
    QObject::connect(reply, &QNetworkReply::finished, this, [this, reply, cb]() {
        reply->deleteLater();
        RouteIntelligenceResult res;
        std::string err;
        if (reply->error() == QNetworkReply::NoError && parseOsrmRouteJson(reply->readAll(), res, err)) {
            updateHealth("OSRM Public Routing", "ONLINE", "LIVE", "", true);
            if (cb) cb(res);
            return;
        }
        res.errorMessage = "OSRM routing unavailable: " + reply->errorString().toStdString();
        updateHealth("OSRM Public Routing", "OFFLINE", "CACHED", res.errorMessage, false);
        if (cb) cb(res);
    });
}

void ExternalDataService::loadCachedEventsFromDb() {
    if (!EocDatabase::instance().isOpen()) return;
    QSqlQuery q(EocDatabase::instance().connection());
    if (!q.exec("SELECT id, external_key, source, category, title, location, latitude, longitude, "
                "severity, metric_value, event_time, fetched_at, data_mode, raw_summary, linked_incident_id "
                "FROM external_intel_events ORDER BY id DESC LIMIT 200")) {
        return;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    events_.clear();
    while (q.next()) {
        ExternalIntelEvent ev;
        ev.id = q.value(0).toInt();
        ev.externalKey = q.value(1).toString().toStdString();
        ev.source = q.value(2).toString().toStdString();
        ev.category = q.value(3).toString().toStdString();
        ev.title = q.value(4).toString().toStdString();
        ev.location = q.value(5).toString().toStdString();
        ev.latitude = q.value(6).toDouble();
        ev.longitude = q.value(7).toDouble();
        ev.severity = q.value(8).toString().toStdString();
        ev.metricValue = q.value(9).toString().toStdString();
        ev.eventTime = q.value(10).toString().toStdString();
        ev.fetchedAt = q.value(11).toString().toStdString();
        ev.dataMode = q.value(12).toString().toStdString();
        ev.summary = q.value(13).toString().toStdString();
        ev.linkedIncidentId = q.value(14).toInt();

        QDateTime fdt = QDateTime::fromString(QString::fromStdString(ev.fetchedAt), "yyyy-MM-dd HH:mm:ss");
        ev.fetchedEpoch = fdt.isValid() ? fdt.toSecsSinceEpoch() : 0;
        events_.push_back(ev);
    }
}

bool ExternalDataService::linkEventToIncident(int eventId, int incidentId) {
    if (eventId <= 0 || incidentId <= 0) return false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (auto& ev : events_) {
            if (ev.id == eventId) {
                ev.linkedIncidentId = incidentId;
                break;
            }
        }
    }
    if (EocDatabase::instance().isOpen()) {
        QSqlQuery q(EocDatabase::instance().connection());
        q.prepare("UPDATE external_intel_events SET linked_incident_id = ? WHERE id = ?");
        q.addBindValue(incidentId);
        q.addBindValue(eventId);
        return q.exec();
    }
    return true;
}

std::vector<ExternalIntelEvent> ExternalDataService::getEvents(bool markStaleIfOld) const {
    std::lock_guard<std::mutex> lock(mutex_);
    auto copy = events_;
    if (markStaleIfOld) {
        long long nowEp = QDateTime::currentSecsSinceEpoch();
        for (auto& ev : copy) {
            if (ev.fetchedEpoch > 0 && (nowEp - ev.fetchedEpoch) > 1800) {
                ev.stale = true;
                if (ev.dataMode == "LIVE") ev.dataMode = "CACHED";
            }
        }
    }
    return copy;
}

std::vector<std::string> ExternalDataService::getActiveHazardSummaries() const {
    auto list = getEvents(true);
    std::vector<std::string> out;
    for (const auto& ev : list) {
        if (ev.severity == "Critical" || ev.severity == "High") {
            out.push_back("[" + ev.dataMode + "] " + ev.category + ": " + ev.title + " (" + ev.location + ")");
        }
    }
    return out;
}

std::vector<ProviderRuntimeHealth> ExternalDataService::getProviderHealth() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return health_;
}

void ExternalDataService::injectExplicitDemoEvent(const std::string& category,
                                                  const std::string& title,
                                                  const std::string& location,
                                                  double lat,
                                                  double lon,
                                                  const std::string& severity,
                                                  const std::string& metric) {
    ExternalIntelEvent ev;
    ev.externalKey = "demo:" + category + ":" + location + ":" + title;
    ev.source = "Operator Simulation Drill";
    ev.category = category;
    ev.title = "[SIMULATED DEMO] " + title;
    ev.location = location;
    ev.latitude = lat;
    ev.longitude = lon;
    ev.severity = severity;
    ev.metricValue = metric;
    ev.eventTime = nowIsoStr();
    ev.fetchedAt = nowIsoStr();
    ev.fetchedEpoch = QDateTime::currentSecsSinceEpoch();
    ev.dataMode = "SIMULATED_DEMO";
    ev.summary = "Explicitly labelled simulated training alert (NOT live external telemetry).";
    upsertEvents({ev});
    EventLogger::instance().log("INTEL", "WARN", "Injected SIMULATED_DEMO external event: " + title);
}
