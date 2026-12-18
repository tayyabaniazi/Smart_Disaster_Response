#ifndef AI_INTELLIGENCE_PANEL_H
#define AI_INTELLIGENCE_PANEL_H

#include "../ai/incident_intelligence.h"
#include <QComboBox>
#include <QLabel>
#include <QPushButton>
#include <QTableWidget>
#include <QTextEdit>
#include <QWidget>
#include <functional>
#include <vector>

class AiIntelligencePanel : public QWidget {
public:
    using PermissionCheck = std::function<bool(const std::string& actionName)>;
    using OperatorNameFn = std::function<std::string()>;
    using ExternalHazardsFn = std::function<std::vector<std::string>()>;

    explicit AiIntelligencePanel(std::function<void()> onDataChanged,
                                 PermissionCheck canApproveSeverity,
                                 OperatorNameFn currentOperator,
                                 ExternalHazardsFn externalHazards,
                                 QWidget* parent = nullptr);

    void refresh();
    void selectIncident(int incidentId);

private:
    void displayAssessmentFor(int incidentId);

    std::function<void()> onDataChanged_;
    PermissionCheck canApproveSeverity_;
    OperatorNameFn currentOperator_;
    ExternalHazardsFn externalHazards_;

    QTableWidget* incidentListTable_ = nullptr;
    QLabel* summaryHeader_ = nullptr;
    QTextEdit* explanationBox_ = nullptr;
    QComboBox* overridePriorityCombo_ = nullptr;
    QTableWidget* duplicateTable_ = nullptr;
    QTableWidget* escalationTable_ = nullptr;
    int selectedIncidentId_ = 0;
};

#endif
