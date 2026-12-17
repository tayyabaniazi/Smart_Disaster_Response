#ifndef FLEET_PANEL_H
#define FLEET_PANEL_H

#include <QLabel>
#include <QTableWidget>
#include <QWidget>
#include <functional>

class FleetPanel : public QWidget {
public:
    explicit FleetPanel(std::function<void()> onDataChanged, QWidget* parent = nullptr);
    void refresh();

private:
    std::function<void()> onDataChanged_;
    QLabel* totalLabel_ = nullptr;
    QLabel* availLabel_ = nullptr;
    QLabel* assignedLabel_ = nullptr;
    QTableWidget* vehicleTable_ = nullptr;
};

#endif
