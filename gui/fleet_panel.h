#ifndef FLEET_PANEL_H
#define FLEET_PANEL_H

#include "../fleet/dispatch_manager.h"
#include <QComboBox>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QTimer>
#include <QWidget>
#include <atomic>
#include <functional>

class FleetPanel : public QWidget {
public:
    explicit FleetPanel(std::function<void()> onDataChanged, QWidget* parent = nullptr);
    ~FleetPanel() override;

    void refresh();
    void runExperimentChart();
    FleetDispatchManager& dispatchManager() { return dispatchManager_; }

private:
    std::function<void()> onDataChanged_;
    FleetDispatchManager dispatchManager_;
    std::atomic<bool> dirtyFlag_{false};

    QLabel* emergencyBanner_ = nullptr;
    QLabel* workerStatusLabel_ = nullptr;
    QLabel* totalLabel_ = nullptr;
    QLabel* availLabel_ = nullptr;
    QLabel* assignedLabel_ = nullptr;
    QLabel* completedLabel_ = nullptr;
    QLabel* pendingLabel_ = nullptr;
    QLabel* avgRespLabel_ = nullptr;

    QComboBox* policyCombo_ = nullptr;
    QSpinBox* quantumSpin_ = nullptr;
    QPushButton* fifoToggleBtn_ = nullptr;
    QLabel* fifoStatusLabel_ = nullptr;

    QTableWidget* vehicleTable_ = nullptr;
    QTableWidget* dispatchHistoryTable_ = nullptr;
    QTableWidget* schedTable_ = nullptr;
    QLabel* schedSummaryLabel_ = nullptr;
    QWidget* expChartWidget_ = nullptr;
    QTimer* pollTimer_ = nullptr;
};

#endif
