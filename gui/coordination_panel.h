#ifndef COORDINATION_PANEL_H
#define COORDINATION_PANEL_H

#include <QComboBox>
#include <QLineEdit>
#include <QTableWidget>
#include <QWidget>
#include <functional>

class CoordinationPanel : public QWidget {
public:
    explicit CoordinationPanel(std::function<void()> onDataChanged, QWidget* parent = nullptr);
    void refresh();

private:
    std::function<void()> onDataChanged_;
    QComboBox* incidentCombo_ = nullptr;
    QComboBox* agencyCombo_ = nullptr;
    QLineEdit* requestInput_ = nullptr;
    QTableWidget* sharesTable_ = nullptr;
    QTableWidget* timelineTable_ = nullptr;
};

#endif
