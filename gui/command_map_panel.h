#ifndef COMMAND_MAP_PANEL_H
#define COMMAND_MAP_PANEL_H

#include "../integrations/external_data_service.h"
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QNetworkAccessManager>
#include <QPixmap>
#include <QTextEdit>
#include <QWidget>
#include <map>
#include <string>
#include <utility>
#include <vector>

struct VerifiedFacility {
    std::string name;
    std::string category;  // "Hospital", "Rescue", "Fire", "Police", "Shelter"
    std::string city;
    double latitude = 0.0;
    double longitude = 0.0;
};

struct MapCanvasMarker {
    enum Kind { INCIDENT, CLUSTER, FACILITY, VEHICLE, HAZARD };
    Kind kind = INCIDENT;
    int id = 0;
    int count = 1;
    double lat = 0.0;
    double lon = 0.0;
    QPointF screenPos;
    QString title;
    QString details;
    QColor color;
};

class InteractiveMapCanvas : public QWidget {
public:
    explicit InteractiveMapCanvas(ExternalDataService* extService, QWidget* parent = nullptr);

    void setCenter(double lat, double lon, int zoom = -1);
    void setFilters(const QString& severity, const QString& status, const QString& typeFilter);
    void setLayers(bool incidents, bool facilities, bool vehicles, bool hazards);
    void setRoutePolyline(const RouteIntelligenceResult& route);
    void setOnMarkerSelected(std::function<void(const MapCanvasMarker&)> cb);
    void rebuildMarkers();
    static std::vector<VerifiedFacility> reliefLocations();

    static std::vector<VerifiedFacility> getVerifiedFacilities();

protected:
    void paintEvent(QPaintEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;

private:
    QPointF latLonToWorldPixel(double lat, double lon, int zoom) const;
    QPointF latLonToScreen(double lat, double lon) const;
    void requestTileIfNeeded(int z, int x, int y);

    ExternalDataService* extService_ = nullptr;
    QNetworkAccessManager* tileNam_ = nullptr;
    std::map<std::string, QPixmap> tileCache_;
    std::map<std::string, bool> tileInFlight_;

    double centerLat_ = 33.6844;
    double centerLon_ = 73.0479;
    int zoom_ = 10;

    bool dragging_ = false;
    QPoint lastMouse_;

    QString filterSeverity_ = "All";
    QString filterStatus_ = "All";
    QString filterType_ = "All";
    bool showIncidents_ = true;
    bool showFacilities_ = true;
    bool showVehicles_ = true;
    bool showHazards_ = true;

    RouteIntelligenceResult activeRoute_;
    std::vector<VerifiedFacility> reliefSites_;
    std::vector<MapCanvasMarker> renderedMarkers_;
    std::function<void(const MapCanvasMarker&)> onMarkerSelected_;
};

class CommandMapPanel : public QWidget {
public:
    explicit CommandMapPanel(ExternalDataService* extService, QWidget* parent = nullptr);
    void refresh();

private:
    ExternalDataService* extService_ = nullptr;
    InteractiveMapCanvas* canvas_ = nullptr;
    QLineEdit* searchInput_ = nullptr;
    QComboBox* sevFilter_ = nullptr;
    QComboBox* statusFilter_ = nullptr;
    QComboBox* typeFilter_ = nullptr;
    QCheckBox* layerIncidents_ = nullptr;
    QCheckBox* layerFacilities_ = nullptr;
    QCheckBox* layerVehicles_ = nullptr;
    QCheckBox* layerHazards_ = nullptr;
    QTextEdit* inspector_ = nullptr;
    QLabel* routeStatusLabel_ = nullptr;
    int inspectorUser_ = 0;
    int selectedIncidentId_ = 0;
};

#endif
