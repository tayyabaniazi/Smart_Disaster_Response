#ifndef COPILOT_PANEL_H
#define COPILOT_PANEL_H

#include "../copilot/emergency_copilot.h"
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTextEdit>
#include <QWidget>
#include <functional>
#include <vector>

class CopilotPanel : public QWidget {
public:
    using ExternalBriefsFn = std::function<std::vector<CopilotExternalAlertBrief>()>;

    explicit CopilotPanel(std::function<void()> onDataChanged,
                          ExternalBriefsFn externalBriefsFn,
                          QWidget* parent = nullptr);

    void refreshContextIncidents();

private:
    void submitPrompt(const QString& prompt);

    std::function<void()> onDataChanged_;
    ExternalBriefsFn externalBriefsFn_;

    QComboBox* contextIncidentCombo_ = nullptr;
    int sessionUser_ = 0;
    QTextEdit* chatLog_ = nullptr;
    QLineEdit* promptInput_ = nullptr;
    QLabel* preparedActionLabel_ = nullptr;
    QPushButton* executeActionBtn_ = nullptr;
    CopilotPreparedAction lastPreparedAction_;
};

#endif
