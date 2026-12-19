#include "copilot_panel.h"
#include "../incident/incident.h"
#include "../security/auth_manager.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QMessageBox>
#include <QVBoxLayout>

namespace {
QPushButton* copBtn(const QString& txt, const QString& bg) {
    QPushButton* b = new QPushButton(txt);
    b->setCursor(Qt::PointingHandCursor);
    b->setStyleSheet("background-color: " + bg + "; color: white; padding: 7px 12px; border-radius: 6px; font-weight: bold;");
    return b;
}
}  // namespace

CopilotPanel::CopilotPanel(std::function<void()> onDataChanged,
                           ExternalBriefsFn externalBriefsFn,
                           QWidget* parent)
    : QWidget(parent),
      onDataChanged_(std::move(onDataChanged)),
      externalBriefsFn_(std::move(externalBriefsFn)) {

    QVBoxLayout* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(10);

    // Quick Prompt Chips + Context Selector
    QHBoxLayout* topBar = new QHBoxLayout;
    contextIncidentCombo_ = new QComboBox;
    QPushButton* qCrit = copBtn("Critical Incidents", "#DC2626");
    QPushButton* qUnassigned = copBtn("Unassigned Incidents", "#D97706");
    QPushButton* qWait = copBtn("Longest Waiting", "#2563EB");
    QPushButton* qExt = copBtn("External Alerts", "#7C3AED");
    QPushButton* qHandover = copBtn("Shift Handover Report", "#0D9488");
    QPushButton* qHistory = copBtn("Load My History", "#475569");

    topBar->addWidget(new QLabel("Context:"));
    topBar->addWidget(contextIncidentCombo_);
    topBar->addWidget(qCrit);
    topBar->addWidget(qUnassigned);
    topBar->addWidget(qWait);
    topBar->addWidget(qExt);
    topBar->addWidget(qHandover);
    topBar->addWidget(qHistory);
    topBar->addStretch();
    root->addLayout(topBar);

    chatLog_ = new QTextEdit;
    chatLog_->setReadOnly(true);
    chatLog_->setStyleSheet("background-color: #FFFFFF; border: 1px solid #E2E8F0; border-radius: 8px; padding: 12px; color: #1E293B;");
    chatLog_->setPlainText(
        "AI Emergency Copilot ready. All answers are grounded in real system records and scoped to your role/agency permissions.\n"
        "High-impact actions (dispatch, severity override, evacuation) are NEVER executed automatically without explicit confirmation."
    );
    root->addWidget(chatLog_, 1);

    // Prepared Safe Action Bar
    QFrame* actionBar = new QFrame;
    actionBar->setStyleSheet("QFrame { background-color: #FFFFFF; border: 1px solid #E2E8F0; border-radius: 8px; }");
    QHBoxLayout* actLay = new QHBoxLayout(actionBar);
    preparedActionLabel_ = new QLabel("No pending prepared action.");
    preparedActionLabel_->setStyleSheet("color: #334155; border: none;");
    executeActionBtn_ = copBtn("Confirm & Execute Prepared Action", "#059669");
    executeActionBtn_->setEnabled(false);
    actLay->addWidget(preparedActionLabel_, 1);
    actLay->addWidget(executeActionBtn_);
    root->addWidget(actionBar);

    // Input Row
    QHBoxLayout* inputRow = new QHBoxLayout;
    promptInput_ = new QLineEdit;
    promptInput_->setPlaceholderText("Ask Copilot (e.g., 'Show me all critical incidents' or 'Prepare a shift handover report')...");
    QPushButton* sendBtn = copBtn("Ask Copilot", "#0D9488");
    inputRow->addWidget(promptInput_, 1);
    inputRow->addWidget(sendBtn);
    root->addLayout(inputRow);

    QObject::connect(sendBtn, &QPushButton::clicked, [this]() {
        QString q = promptInput_->text().trimmed();
        if (!q.isEmpty()) {
            promptInput_->clear();
            submitPrompt(q);
        }
    });
    QObject::connect(promptInput_, &QLineEdit::returnPressed, sendBtn, &QPushButton::click);

    QObject::connect(qCrit, &QPushButton::clicked, [this]() { submitPrompt("Show me all critical incidents."); });
    QObject::connect(qUnassigned, &QPushButton::clicked, [this]() { submitPrompt("Which incidents have not been assigned a vehicle?"); });
    QObject::connect(qWait, &QPushButton::clicked, [this]() { submitPrompt("Which incidents have been waiting the longest?"); });
    QObject::connect(qExt, &QPushButton::clicked, [this]() { submitPrompt("Are there any active flood or weather warnings?"); });
    QObject::connect(qHandover, &QPushButton::clicked, [this]() { submitPrompt("Prepare a shift handover report."); });

    QObject::connect(qHistory, &QPushButton::clicked, [this]() {
        auto u = AuthManager::instance().currentUser();
        auto turns = EmergencyCopilot::instance().getConversationHistory(u.username, 20);
        chatLog_->clear();
        for (auto it = turns.rbegin(); it != turns.rend(); ++it) {
            chatLog_->append("[" + QString::fromStdString(it->timestamp) + "] YOU: " + QString::fromStdString(it->prompt));
            chatLog_->append(QString::fromStdString(it->response) + "\n----------------------------------------");
        }
    });

    QObject::connect(executeActionBtn_, &QPushButton::clicked, [this]() {
        if (!lastPreparedAction_.available) return;
        auto reply = QMessageBox::question(
            this, "Confirm Operational Action",
            QString::fromStdString("Execute prepared action?\n\n" + lastPreparedAction_.description)
        );
        if (reply != QMessageBox::Yes) return;

        std::string res;
        if (EmergencyCopilot::instance().executePreparedAction(lastPreparedAction_, res)) {
            chatLog_->append("\n[ACTION EXECUTED] " + QString::fromStdString(res));
            lastPreparedAction_ = CopilotPreparedAction{};
            executeActionBtn_->setEnabled(false);
            preparedActionLabel_->setText("Prepared action completed.");
            if (onDataChanged_) onDataChanged_();
        } else {
            QMessageBox::warning(this, "Action Blocked / Failed", QString::fromStdString(res));
        }
    });

    refreshContextIncidents();
}

void CopilotPanel::refreshContextIncidents() {
    int user = AuthManager::instance().currentUser().id;
    if (sessionUser_ && sessionUser_ != user) {
        chatLog_->clear();
        promptInput_->clear();
        lastPreparedAction_ = {};
        preparedActionLabel_->clear();
        executeActionBtn_->setEnabled(false);
    }
    sessionUser_ = user;
    int prev = contextIncidentCombo_->currentData().toInt();
    contextIncidentCombo_->clear();
    contextIncidentCombo_->addItem("Global Situation", 0);
    const Incident* arr = getIncidents();
    int cnt = getIncidentCount();
    for (int i = 0; i < cnt; i++) {
        const auto& inc = arr[i];
        contextIncidentCombo_->addItem(
            QString("#%1 %2 (%3)").arg(inc.id).arg(QString::fromStdString(inc.type),
                                                 QString::fromStdString(inc.location)),
            inc.id
        );
    }
    int idx = contextIncidentCombo_->findData(prev);
    if (idx >= 0) contextIncidentCombo_->setCurrentIndex(idx);
}

void CopilotPanel::submitPrompt(const QString& prompt) {
    int ctxId = contextIncidentCombo_->currentData().toInt();
    auto ext = externalBriefsFn_ ? externalBriefsFn_() : std::vector<CopilotExternalAlertBrief>{};
    auto resp = EmergencyCopilot::instance().ask(prompt.toStdString(), ctxId, ext);

    chatLog_->append("\nYOU: " + prompt);
    chatLog_->append(QString::fromStdString(resp.answerText).toHtmlEscaped().replace("\n", "<br>"));
    chatLog_->append("Sources: " + QString::fromStdString([&]() {
        std::string s;
        for (size_t i = 0; i < resp.dataSourcesUsed.size(); i++) {
            if (i > 0) s += ", ";
            s += resp.dataSourcesUsed[i];
        }
        return s;
    }()) + "\n----------------------------------------");

    lastPreparedAction_ = resp.preparedAction;
    if (resp.preparedAction.available) {
        preparedActionLabel_->setText(QString::fromStdString(resp.preparedAction.description) +
                                      (resp.preparedAction.userHasPermission ? "" : " [LOCKED: Role Lacks Permission]"));
        executeActionBtn_->setEnabled(resp.preparedAction.userHasPermission);
    } else {
        preparedActionLabel_->setText("No pending prepared action.");
        executeActionBtn_->setEnabled(false);
    }
}
