#ifndef LIVE_INTEL_PANEL_H
#define LIVE_INTEL_PANEL_H

#include "../integrations/external_data_service.h"
#include <QComboBox>
#include <QLabel>
#include <QSpinBox>
#include <QTableWidget>
#include <QWidget>
#include <functional>

class LiveIntelPanel : public QWidget {
public:
    using PermissionCheck = std::function<bool(const std::string& actionName)>;

    explicit LiveIntelPanel(ExternalDataService* extService,
                            std::function<void()> onDataChanged,
                            PermissionCheck canCreateIncident,
                            QWidget* parent = nullptr);

    void refresh();

private:
    ExternalDataService* extService_ = nullptr;
    std::function<void()> onDataChanged_;
    PermissionCheck canCreateIncident_;

    QComboBox* regionCombo_ = nullptr;
    QSpinBox* intervalSpin_ = nullptr;
    QLabel* statusBanner_ = nullptr;
    QTableWidget* providerTable_ = nullptr;
    QTableWidget* eventsTable_ = nullptr;
};

#endif
