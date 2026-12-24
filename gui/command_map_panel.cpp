#include "command_map_panel.h"
#include "../resources/manager.h"
#include "../security/auth_manager.h"
#include "../ai/incident_intelligence.h"
#include "../fleet/fleet.h"
#include "../incident/incident.h"

#include <QDir>
#include <QFile>
#include <QFrame>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QSplitter>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QCoreApplication>

#include <algorithm>
#include <cmath>

namespace {
constexpr double kPi = 3.14159265358979323846;

std::vector<Vehicle> readMapFleetSnapshot() {
    const Vehicle* arr = getVehicles();
    int n = getVehicleCount();
    return (arr && n > 0) ? std::vector<Vehicle>(arr, arr + n) : std::vector<Vehicle>{};
}

QPushButton* mapBtn(const QString& txt, const QString& bg) {
    QPushButton* b = new QPushButton(txt);
    b->setCursor(Qt::PointingHandCursor);
    b->setStyleSheet("background-color: " + bg + "; color: white; padding: 6px 12px; border-radius: 6px; font-weight: bold;");
    return b;
}
}  // namespace

std::vector<VerifiedFacility> InteractiveMapCanvas::getVerifiedFacilities() {
    // Publicly verifiable major emergency facilities in Pakistan
    return {
        {"PIMS Hospital", "Hospital", "Islamabad", 33.7026, 73.0531},
        {"Rescue 1122 HQ (H-11)", "Rescue", "Islamabad", 33.6579, 73.0054},
        {"CDA Fire & Rescue HQ (G-7)", "Fire", "Islamabad", 33.7077, 73.0715},
        {"Holy Family Hospital", "Hospital", "Rawalpindi", 33.6425, 73.0686},
        {"Rescue 1122 Rawalpindi", "Rescue", "Rawalpindi", 33.6007, 73.0679},
        {"Mayo Hospital", "Hospital", "Lahore", 31.5714, 74.3168},
        {"Rescue 1122 Punjab HQ", "Rescue", "Lahore", 31.4914, 74.3075},
        {"Lady Reading Hospital", "Hospital", "Peshawar", 34.0069, 71.5656},
        {"Jinnah Postgraduate Medical Centre", "Hospital", "Karachi", 24.8520, 67.0439}
    };
}

InteractiveMapCanvas::InteractiveMapCanvas(ExternalDataService* extService, QWidget* parent)
    : QWidget(parent), extService_(extService) {
    tileNam_ = new QNetworkAccessManager(this);
    setMinimumHeight(460);
    setMouseTracking(true);
    QDir().mkpath("build/tile_cache");
}

void InteractiveMapCanvas::setCenter(double lat, double lon, int zoom) {
    centerLat_ = std::clamp(lat, -85.0, 85.0);
    centerLon_ = std::clamp(lon, -180.0, 180.0);
    if (zoom >= 4 && zoom <= 16) zoom_ = zoom;
    update();
}

void InteractiveMapCanvas::setFilters(const QString& severity, const QString& status, const QString& typeFilter) {
    filterSeverity_ = severity;
    filterStatus_ = status;
    filterType_ = typeFilter;
    update();
}

void InteractiveMapCanvas::setLayers(bool incidents, bool facilities, bool vehicles, bool hazards) {
    showIncidents_ = incidents;
    showFacilities_ = facilities;
    showVehicles_ = vehicles;
    showHazards_ = hazards;
    update();
}

void InteractiveMapCanvas::setRoutePolyline(const RouteIntelligenceResult& route) {
    activeRoute_ = route;
    update();
}

void InteractiveMapCanvas::setOnMarkerSelected(std::function<void(const MapCanvasMarker&)> cb) {
    onMarkerSelected_ = std::move(cb);
}

std::vector<VerifiedFacility> InteractiveMapCanvas::reliefLocations() {
    std::vector<VerifiedFacility> markers;
    try {
        const auto data = relief::Manager::read();
        auto add = [&](const relief::Site& site, const QString& detail) {
            if (site.lat.isEmpty() || site.lon.isEmpty()) return;
            markers.push_back({site.name.toStdString(), detail.toStdString(), site.location.toStdString(),
                               site.lat.toDouble(), site.lon.toDouble()});
        };
        for (const auto& s : data.shelters)
            add(s, QString("Shelter • %1 • %2/%3 occupied • %4 open places")
                       .arg(s.status()).arg(s.occupied).arg(s.capacity).arg(s.space()));
        for (const auto& a : data.stock)
            if (a.active) add(a, QString("Depot • %1 %2 available").arg(a.available()).arg(a.unit));
    } catch (const std::exception&) {
        // Clear cached sites when the session or database becomes unavailable.
    }
    return markers;
}

void InteractiveMapCanvas::rebuildMarkers() {
    reliefSites_ = reliefLocations();
    update();
}

QPointF InteractiveMapCanvas::latLonToWorldPixel(double lat, double lon, int zoom) const {
    double clampedLat = std::clamp(lat, -85.0511, 85.0511);
    double n = std::pow(2.0, zoom);
    double x = ((lon + 180.0) / 360.0) * n * 256.0;
    double latRad = clampedLat * kPi / 180.0;
    double y = (1.0 - std::log(std::tan(latRad) + 1.0 / std::cos(latRad)) / kPi) / 2.0 * n * 256.0;
    return QPointF(x, y);
}

QPointF InteractiveMapCanvas::latLonToScreen(double lat, double lon) const {
    QPointF cWorld = latLonToWorldPixel(centerLat_, centerLon_, zoom_);
    QPointF pWorld = latLonToWorldPixel(lat, lon, zoom_);
    return QPointF(width() / 2.0 + (pWorld.x() - cWorld.x()),
                   height() / 2.0 + (pWorld.y() - cWorld.y()));
}

void InteractiveMapCanvas::requestTileIfNeeded(int z, int x, int y) {
    int maxTile = (1 << z);
    if (x < 0 || y < 0 || x >= maxTile || y >= maxTile) return;
    std::string key = std::to_string(z) + "/" + std::to_string(x) + "/" + std::to_string(y);
    if (tileCache_.count(key) || tileInFlight_[key]) return;

    QString diskPath = QString("build/tile_cache/%1_%2_%3.png").arg(z).arg(x).arg(y);
    if (QFile::exists(diskPath)) {
        QPixmap pm(diskPath);
        if (!pm.isNull()) {
            tileCache_[key] = pm;
            return;
        }
    }

    tileInFlight_[key] = true;
    QString url = QString("https://tile.openstreetmap.org/%1/%2/%3.png").arg(z).arg(x).arg(y);
    QNetworkRequest req{QUrl(url)};
    req.setTransferTimeout(4000);
    req.setHeader(QNetworkRequest::UserAgentHeader, "SmartDisasterResponseEOC/2.0");

    QNetworkReply* reply = tileNam_->get(req);
    QObject::connect(reply, &QNetworkReply::finished, this, [this, reply, key, diskPath]() {
        reply->deleteLater();
        tileInFlight_[key] = false;
        if (reply->error() == QNetworkReply::NoError) {
            QByteArray bytes = reply->readAll();
            QPixmap pm;
            if (pm.loadFromData(bytes)) {
                tileCache_[key] = pm;
                pm.save(diskPath, "PNG");
                update();
            }
        }
    });
}

void InteractiveMapCanvas::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    // Base dark command-map grid
    p.fillRect(rect(), QColor("#0E1729"));

    QPointF cWorld = latLonToWorldPixel(centerLat_, centerLon_, zoom_);
    double topLeftX = cWorld.x() - width() / 2.0;
    double topLeftY = cWorld.y() - height() / 2.0;

    int startTx = static_cast<int>(std::floor(topLeftX / 256.0));
    int startTy = static_cast<int>(std::floor(topLeftY / 256.0));
    int endTx = static_cast<int>(std::floor((topLeftX + width()) / 256.0));
    int endTy = static_cast<int>(std::floor((topLeftY + height()) / 256.0));

    bool anyTileDrawn = false;
    for (int tx = startTx; tx <= endTx; tx++) {
        for (int ty = startTy; ty <= endTy; ty++) {
            std::string key = std::to_string(zoom_) + "/" + std::to_string(tx) + "/" + std::to_string(ty);
            requestTileIfNeeded(zoom_, tx, ty);
            int sx = static_cast<int>(tx * 256.0 - topLeftX);
            int sy = static_cast<int>(ty * 256.0 - topLeftY);
            if (tileCache_.count(key)) {
                p.drawPixmap(sx, sy, 256, 256, tileCache_[key]);
                // Subtle dark tint overlay for high contrast markers
                p.fillRect(sx, sy, 256, 256, QColor(12, 20, 38, 95));
                anyTileDrawn = true;
            }
        }
    }

    if (!anyTileDrawn) {
        // Offline vector graticule + verified city reference landmarks
        p.setPen(QPen(QColor("#1E2D4A"), 1, Qt::DotLine));
        for (int lat = 24; lat <= 37; lat++) {
            QPointF p1 = latLonToScreen(lat, 60.0);
            QPointF p2 = latLonToScreen(lat, 78.0);
            p.drawLine(p1, p2);
        }
        for (int lon = 61; lon <= 78; lon++) {
            QPointF p1 = latLonToScreen(23.0, lon);
            QPointF p2 = latLonToScreen(37.0, lon);
            p.drawLine(p1, p2);
        }
        struct CityRef { const char* name; double lat; double lon; };
        static const CityRef refs[] = {
            {"Islamabad", 33.6844, 73.0479}, {"Rawalpindi", 33.5651, 73.0169},
            {"Lahore", 31.5204, 74.3587}, {"Peshawar", 34.0151, 71.5249},
            {"Karachi", 24.8607, 67.0011}, {"Quetta", 30.1798, 66.9750},
            {"Multan", 30.1575, 71.5249}, {"Muzaffarabad", 34.3700, 73.4711}
        };
        p.setPen(QColor("#475569"));
        for (const auto& c : refs) {
            QPointF sp = latLonToScreen(c.lat, c.lon);
            p.drawEllipse(sp, 3, 3);
            p.drawText(sp + QPointF(6, 4), c.name);
        }
    }

    // Active Route Polyline (if calculated via OSRM)
    if (activeRoute_.success && activeRoute_.polylineLatLon.size() >= 2) {
        QPainterPath path;
        for (size_t i = 0; i < activeRoute_.polylineLatLon.size(); i++) {
            QPointF pt = latLonToScreen(activeRoute_.polylineLatLon[i].first, activeRoute_.polylineLatLon[i].second);
            if (i == 0) path.moveTo(pt);
            else path.lineTo(pt);
        }
        p.setPen(QPen(QColor("#22D3EE"), 3.5));
        p.setBrush(Qt::NoBrush);
        p.drawPath(path);
    }

    renderedMarkers_.clear();

    // 1. External Hazards Layer
    if (showHazards_ && extService_) {
        for (const auto& ev : extService_->getEvents(true)) {
            if (ev.latitude == 0.0 && ev.longitude == 0.0) continue;
            QPointF sp = latLonToScreen(ev.latitude, ev.longitude);
            QColor col = (ev.severity == "Critical") ? QColor("#F43F5E") : QColor("#FB923C");
            p.setBrush(QColor(col.red(), col.green(), col.blue(), 60));
            p.setPen(QPen(col, 1.5, Qt::DashLine));
            p.drawEllipse(sp, 20, 20);

            MapCanvasMarker m;
            m.kind = MapCanvasMarker::HAZARD;
            m.id = ev.id;
            m.lat = ev.latitude;
            m.lon = ev.longitude;
            m.screenPos = sp;
            m.color = col;
            m.title = QString::fromStdString(ev.title);
            m.details = QString("Source: %1 (%2)\nCategory: %3\nSeverity: %4\nMetric: %5\nFetched: %6")
                            .arg(QString::fromStdString(ev.source),
                                 QString::fromStdString(ev.dataMode),
                                 QString::fromStdString(ev.category),
                                 QString::fromStdString(ev.severity),
                                 QString::fromStdString(ev.metricValue),
                                 QString::fromStdString(ev.fetchedAt));
            renderedMarkers_.push_back(m);
        }
    }

    // 2. Verified Facilities Layer
    if (showFacilities_) {
        auto facilities = getVerifiedFacilities();
        facilities.insert(facilities.end(), reliefSites_.begin(), reliefSites_.end());
        for (const auto& f : facilities) {
            QPointF sp = latLonToScreen(f.latitude, f.longitude);
            p.setBrush(QColor("#0EA5E9"));
            p.setPen(QPen(Qt::white, 1.2));
            p.drawRect(QRectF(sp.x() - 6, sp.y() - 6, 12, 12));
            p.setPen(QColor("#BAE6FD"));
            p.drawText(sp + QPointF(9, 4), QString::fromStdString(f.name));

            MapCanvasMarker m;
            m.kind = MapCanvasMarker::FACILITY;
            m.lat = f.latitude;
            m.lon = f.longitude;
            m.screenPos = sp;
            m.color = QColor("#0EA5E9");
            m.title = QString::fromStdString(f.name);
            m.details = QString("Emergency facility\nCategory: %1\nLocation: %2\nCoordinates: %3, %4")
                            .arg(QString::fromStdString(f.category),
                                 QString::fromStdString(f.city))
                            .arg(f.latitude, 0, 'f', 4).arg(f.longitude, 0, 'f', 4);
            renderedMarkers_.push_back(m);
        }
    }

    // 3. Incidents Layer (with clustering at zoom <= 8)
    if (showIncidents_) {
        auto incidents = getIncidentsSnapshot();
        std::vector<MapCanvasMarker> rawIncMarkers;
        for (const auto& inc : incidents) {
            QString sevStr = QString::fromStdString(getPriorityName(inc.priority));
            QString stStr = QString::fromStdString(getStatusName(inc.status));
            if (filterSeverity_ != "All" && sevStr != filterSeverity_) continue;
            if (filterStatus_ != "All" && stStr != filterStatus_) continue;
            if (filterType_ != "All" && !QString::fromStdString(inc.type).contains(filterType_, Qt::CaseInsensitive)) continue;

            double lat = inc.latitude, lon = inc.longitude;
            bool resolvedViaFallback = inc.hasCoordinates;
            if (!inc.hasCoordinates && extService_) {
                GeoLookupResult geo;
                if (extService_->lookupLocalVerifiedCity(inc.location, geo)) {
                    lat = geo.latitude;
                    lon = geo.longitude;
                    resolvedViaFallback = true;
                }
            }
            if (!resolvedViaFallback) continue;

            // Small deterministic offset per ID so multiple incidents in the same city remain clickable when zoomed in
            double jitterLat = ((inc.id % 5) - 2) * 0.004;
            double jitterLon = (((inc.id / 5) % 5) - 2) * 0.004;
            lat += jitterLat;
            lon += jitterLon;

            QColor col = QColor("#38BDB0");
            if (inc.status == RESOLVED) col = QColor("#10B981");
            else if (inc.priority == CRITICAL) col = QColor("#EF4444");
            else if (inc.priority == HIGH) col = QColor("#F59E0B");
            else if (inc.priority == LOW) col = QColor("#60A5FA");

            MapCanvasMarker m;
            m.kind = MapCanvasMarker::INCIDENT;
            m.id = inc.id;
            m.lat = lat;
            m.lon = lon;
            m.screenPos = latLonToScreen(lat, lon);
            m.color = col;
            m.title = QString("#%1 %2").arg(inc.id).arg(QString::fromStdString(inc.type));

            auto ai = IncidentIntelligenceEngine::instance().analyzeIncident(inc, readMapFleetSnapshot());
            m.details = QString("Incident #%1 — %2\nLocation: %3 (%4)\nSeverity: %5 | Status: %6\nRegistered: %7\n"
                                "AI Recommended: %8 (%9% confidence)\nRisks: %10")
                            .arg(inc.id)
                            .arg(QString::fromStdString(inc.type),
                                 QString::fromStdString(inc.location),
                                 inc.hasCoordinates ? "Exact GPS" : "City-Level Coordinates",
                                 sevStr, stStr,
                                 QString::fromStdString(inc.registrationTime),
                                 QString::fromStdString(getPriorityName(ai.recommendedSeverity)))
                            .arg(static_cast<int>(ai.confidence * 100))
                            .arg(QString::fromStdString(ai.whatDetected));
            rawIncMarkers.push_back(m);
        }

        if (zoom_ <= 8 && !rawIncMarkers.empty()) {
            // Simple screen-space clustering (radius 34px)
            std::vector<bool> used(rawIncMarkers.size(), false);
            for (size_t i = 0; i < rawIncMarkers.size(); i++) {
                if (used[i]) continue;
                used[i] = true;
                std::vector<size_t> group = {i};
                for (size_t j = i + 1; j < rawIncMarkers.size(); j++) {
                    if (used[j]) continue;
                    if (QLineF(rawIncMarkers[i].screenPos, rawIncMarkers[j].screenPos).length() < 34.0) {
                        used[j] = true;
                        group.push_back(j);
                    }
                }
                if (group.size() == 1) {
                    const auto& m = rawIncMarkers[i];
                    p.setBrush(m.color);
                    p.setPen(QPen(Qt::white, 1.5));
                    p.drawEllipse(m.screenPos, 8, 8);
                    p.drawText(m.screenPos + QPointF(10, 4), m.title);
                    renderedMarkers_.push_back(m);
                } else {
                    MapCanvasMarker cl = rawIncMarkers[i];
                    cl.kind = MapCanvasMarker::CLUSTER;
                    cl.count = static_cast<int>(group.size());
                    cl.title = QString("Cluster (%1 incidents)").arg(cl.count);
                    cl.details = QString("%1 incidents clustered at zoom %2. Zoom in to expand individual markers.")
                                     .arg(cl.count).arg(zoom_);
                    p.setBrush(QColor("#F59E0B"));
                    p.setPen(QPen(Qt::white, 2.0));
                    p.drawEllipse(cl.screenPos, 14, 14);
                    p.setPen(Qt::black);
                    p.drawText(QRectF(cl.screenPos.x() - 14, cl.screenPos.y() - 14, 28, 28),
                               Qt::AlignCenter, QString::number(cl.count));
                    renderedMarkers_.push_back(cl);
                }
            }
        } else {
            for (const auto& m : rawIncMarkers) {
                p.setBrush(m.color);
                p.setPen(QPen(Qt::white, 1.5));
                p.drawEllipse(m.screenPos, 8, 8);
                p.setPen(Qt::white);
                p.drawText(m.screenPos + QPointF(10, 4), m.title);
                renderedMarkers_.push_back(m);
            }
        }
    }

    // 4. Fleet Vehicles Layer (clearly marked as Station/Manual coordinates, not live GPS)
    if (showVehicles_ && extService_) {
        for (const auto& v : readMapFleetSnapshot()) {
            GeoLookupResult geo;
            if (!extService_->lookupLocalVerifiedCity(v.location, geo)) continue;
            double lat = geo.latitude + ((v.id % 4) - 1.5) * 0.006;
            double lon = geo.longitude + (((v.id / 4) % 4) - 1.5) * 0.006;
            QPointF sp = latLonToScreen(lat, lon);
            QColor col = (v.status == AVAILABLE) ? QColor("#22C55E") : QColor("#A855F7");

            QPolygonF tri;
            tri << QPointF(sp.x(), sp.y() - 8) << QPointF(sp.x() - 7, sp.y() + 6) << QPointF(sp.x() + 7, sp.y() + 6);
            p.setBrush(col);
            p.setPen(QPen(Qt::white, 1.2));
            p.drawPolygon(tri);

            MapCanvasMarker m;
            m.kind = MapCanvasMarker::VEHICLE;
            m.id = v.id;
            m.lat = lat;
            m.lon = lon;
            m.screenPos = sp;
            m.color = col;
            m.title = QString("Vehicle #%1 (%2)").arg(v.id).arg(QString::fromStdString(v.type));
            m.details = QString("Vehicle #%1 — %2\nStation / Last Known: %3 (Manual / Station Coordinates — Not Live GPS)\n"
                                "Status: %4 | Assigned Incident: %5")
                            .arg(v.id)
                            .arg(QString::fromStdString(v.type),
                                 QString::fromStdString(v.location),
                                 v.status == AVAILABLE ? "Available" : "Assigned",
                                 v.incidentId > 0 ? "#" + QString::number(v.incidentId) : "None");
            renderedMarkers_.push_back(m);
        }
    }

    // Legend & Status Overlay
    p.setBrush(QColor(15, 23, 42, 215));
    p.setPen(QPen(QColor("#334155"), 1));
    p.drawRoundedRect(12, height() - 76, 420, 64, 8, 8);
    p.setPen(QColor("#E2E8F0"));
    p.drawText(22, height() - 54,
               QString("Zoom: %1 | Center: (%2, %3) | %4")
                   .arg(zoom_).arg(centerLat_, 0, 'f', 3).arg(centerLon_, 0, 'f', 3)
                   .arg(anyTileDrawn ? "OSM Map Tiles (Cached)" : "Offline Vector Grid"));
    p.setPen(QColor("#94A3B8"));
    p.drawText(22, height() - 32,
               "● Incidents (Red/Amber/Teal/Green)   ■ Verified Facilities   ▲ Fleet (Manual/Station)   ◌ External Hazards");
}

void InteractiveMapCanvas::wheelEvent(QWheelEvent* event) {
    int delta = event->angleDelta().y();
    if (delta > 0 && zoom_ < 16) zoom_++;
    else if (delta < 0 && zoom_ > 4) zoom_--;
    update();
}

void InteractiveMapCanvas::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        for (auto it = renderedMarkers_.rbegin(); it != renderedMarkers_.rend(); ++it) {
            if (QLineF(event->position(), it->screenPos).length() <= 14.0) {
                if (it->kind == MapCanvasMarker::CLUSTER && zoom_ < 15) {
                    setCenter(it->lat, it->lon, zoom_ + 2);
                }
                if (onMarkerSelected_) onMarkerSelected_(*it);
                return;
            }
        }
        dragging_ = true;
        lastMouse_ = event->pos();
        setCursor(Qt::ClosedHandCursor);
    }
}

void InteractiveMapCanvas::mouseMoveEvent(QMouseEvent* event) {
    if (!dragging_) return;
    QPoint diff = event->pos() - lastMouse_;
    lastMouse_ = event->pos();

    double scale = 360.0 / (256.0 * std::pow(2.0, zoom_));
    centerLon_ = std::clamp(centerLon_ - diff.x() * scale, -180.0, 180.0);
    centerLat_ = std::clamp(centerLat_ + diff.y() * scale * 0.75, -85.0, 85.0);
    update();
}

void InteractiveMapCanvas::mouseReleaseEvent(QMouseEvent*) {
    dragging_ = false;
    setCursor(Qt::ArrowCursor);
}

CommandMapPanel::CommandMapPanel(ExternalDataService* extService, QWidget* parent)
    : QWidget(parent), extService_(extService) {
    QVBoxLayout* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(8);

    // Search & Filter Toolbar
    QHBoxLayout* bar1 = new QHBoxLayout;
    searchInput_ = new QLineEdit;
    searchInput_->setPlaceholderText("Search city or location (e.g., Islamabad, Lahore, Rawalpindi)...");
    QPushButton* searchBtn = mapBtn("Locate", "#0D9488");
    QPushButton* zoomInBtn = mapBtn("+", "#334155");
    QPushButton* zoomOutBtn = mapBtn("-", "#334155");
    QPushButton* resetBtn = mapBtn("Reset View", "#475569");
    QPushButton* routeBtn = mapBtn("Route from Nearest Facility (OSRM)", "#2563EB");

    sevFilter_ = new QComboBox;
    sevFilter_->addItems({"All", "Critical", "High", "Medium", "Low"});
    statusFilter_ = new QComboBox;
    statusFilter_->addItems({"All", "Pending", "In Progress", "Resolved"});
    typeFilter_ = new QComboBox;
    typeFilter_->addItems({"All", "Fire", "Flood", "Earthquake", "Medical", "Accident"});

    bar1->addWidget(searchInput_, 2);
    bar1->addWidget(searchBtn);
    bar1->addWidget(sevFilter_);
    bar1->addWidget(statusFilter_);
    bar1->addWidget(typeFilter_);
    bar1->addWidget(zoomInBtn);
    bar1->addWidget(zoomOutBtn);
    bar1->addWidget(resetBtn);
    bar1->addWidget(routeBtn);
    root->addLayout(bar1);

    QHBoxLayout* layersBar = new QHBoxLayout;
    layerIncidents_ = new QCheckBox("Incidents"); layerIncidents_->setChecked(true);
    layerFacilities_ = new QCheckBox("Verified Facilities"); layerFacilities_->setChecked(true);
    layerVehicles_ = new QCheckBox("Vehicles (Manual/Station)"); layerVehicles_->setChecked(true);
    layerHazards_ = new QCheckBox("External Hazards"); layerHazards_->setChecked(true);
    routeStatusLabel_ = new QLabel("Click any marker to inspect details or select an incident for OSRM route calculation.");
    routeStatusLabel_->setStyleSheet("color: #93C5FD;");

    layersBar->addWidget(layerIncidents_);
    layersBar->addWidget(layerFacilities_);
    layersBar->addWidget(layerVehicles_);
    layersBar->addWidget(layerHazards_);
    layersBar->addSpacing(12);
    layersBar->addWidget(routeStatusLabel_, 1);
    root->addLayout(layersBar);

    QSplitter* split = new QSplitter(Qt::Horizontal);
    canvas_ = new InteractiveMapCanvas(extService_);
    split->addWidget(canvas_);

    inspector_ = new QTextEdit;
    inspector_->setReadOnly(true);
    inspector_->setStyleSheet("background-color: #FFFFFF; border: 1px solid #E2E8F0; border-radius: 8px; padding: 10px; color: #1E293B;");
    inspector_->setPlainText("Select any marker on the Live Emergency Command Map to inspect details.");
    split->addWidget(inspector_);
    split->setStretchFactor(0, 3);
    split->setStretchFactor(1, 1);
    root->addWidget(split, 1);

    canvas_->setOnMarkerSelected([this](const MapCanvasMarker& m) {
        if (m.kind == MapCanvasMarker::INCIDENT) selectedIncidentId_ = m.id;
        inspector_->setPlainText(m.title + "\n\n" + m.details);
    });

    auto applyFiltersAndLayers = [this]() {
        canvas_->setFilters(sevFilter_->currentText(), statusFilter_->currentText(), typeFilter_->currentText());
        canvas_->setLayers(layerIncidents_->isChecked(), layerFacilities_->isChecked(),
                           layerVehicles_->isChecked(), layerHazards_->isChecked());
    };
    QObject::connect(sevFilter_, &QComboBox::currentTextChanged, applyFiltersAndLayers);
    QObject::connect(statusFilter_, &QComboBox::currentTextChanged, applyFiltersAndLayers);
    QObject::connect(typeFilter_, &QComboBox::currentTextChanged, applyFiltersAndLayers);
    QObject::connect(layerIncidents_, &QCheckBox::toggled, applyFiltersAndLayers);
    QObject::connect(layerFacilities_, &QCheckBox::toggled, applyFiltersAndLayers);
    QObject::connect(layerVehicles_, &QCheckBox::toggled, applyFiltersAndLayers);
    QObject::connect(layerHazards_, &QCheckBox::toggled, applyFiltersAndLayers);

    QObject::connect(zoomInBtn, &QPushButton::clicked, [this]() {
        QWheelEvent ev(QPointF(0, 0), QPointF(0, 0), QPoint(0, 0), QPoint(0, 120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(canvas_, &ev);
    });
    QObject::connect(zoomOutBtn, &QPushButton::clicked, [this]() {
        QWheelEvent ev(QPointF(0, 0), QPointF(0, 0), QPoint(0, 0), QPoint(0, -120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(canvas_, &ev);
    });
    QObject::connect(resetBtn, &QPushButton::clicked, [this]() {
        canvas_->setCenter(33.6844, 73.0479, 10);
    });

    QObject::connect(searchBtn, &QPushButton::clicked, [this]() {
        if (!extService_ || searchInput_->text().trimmed().isEmpty()) return;
        extService_->geocodeLocationAsync(searchInput_->text().trimmed().toStdString(), [this](const GeoLookupResult& g) {
            if (g.success) {
                canvas_->setCenter(g.latitude, g.longitude, 11);
                routeStatusLabel_->setText(
                    QString("Centered on %1 (%2)").arg(QString::fromStdString(g.displayName),
                                                       QString::fromStdString(g.source))
                );
            } else {
                routeStatusLabel_->setText(QString::fromStdString(g.errorMessage));
            }
        });
    });

    QObject::connect(routeBtn, &QPushButton::clicked, [this]() {
        if (!extService_ || selectedIncidentId_ <= 0) {
            routeStatusLabel_->setText("Click an Incident marker on the map first, then click Route.");
            return;
        }
        Incident inc;
        if (!getIncidentById(selectedIncidentId_, inc)) return;
        double destLat = inc.latitude, destLon = inc.longitude;
        if (!inc.hasCoordinates) {
            GeoLookupResult g;
            if (!extService_->lookupLocalVerifiedCity(inc.location, g)) return;
            destLat = g.latitude;
            destLon = g.longitude;
        }

        // Find nearest verified facility
        auto facs = InteractiveMapCanvas::getVerifiedFacilities();
        VerifiedFacility nearest = facs.front();
        double bestDist = 1e9;
        for (const auto& f : facs) {
            double d = std::hypot(f.latitude - destLat, f.longitude - destLon);
            if (d < bestDist) { bestDist = d; nearest = f; }
        }

        routeStatusLabel_->setText(QString("Computing OSRM driving route from %1...").arg(QString::fromStdString(nearest.name)));
        extService_->fetchRouteAsync(nearest.latitude, nearest.longitude, destLat, destLon,
                                     [this, nearest, inc](const RouteIntelligenceResult& r) {
            if (r.success) {
                canvas_->setRoutePolyline(r);
                routeStatusLabel_->setText(
                    QString("Route: %1 -> Incident #%2 | %3 km, ~%4 min (%5)")
                        .arg(QString::fromStdString(nearest.name))
                        .arg(inc.id)
                        .arg(r.distanceKm, 0, 'f', 1)
                        .arg(r.durationMin, 0, 'f', 1)
                        .arg(QString::fromStdString(r.trafficDisclaimer))
                );
            } else {
                routeStatusLabel_->setText(QString::fromStdString(r.errorMessage));
            }
        });
    });
}

void CommandMapPanel::refresh() {
    int user = AuthManager::instance().currentUser().id;
    if (inspectorUser_ != user) inspector_->clear();
    inspectorUser_ = user;
    canvas_->rebuildMarkers();
}
