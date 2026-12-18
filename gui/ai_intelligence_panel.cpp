#include "ai_intelligence_panel.h"
#include "../common/logging/event_logger.h"
#include "../fleet/fleet.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QMessageBox>
#include <QSplitter>
#include <QVBoxLayout>
#include <sstream>

namespace {
std::vector<Vehicle> readFleetSnapshot() {
    const Vehicle* arr = getVehicles();
    int n = getVehicleCount();
    return (arr && n > 0) ? std::vector<Vehicle>(arr, arr + n) : std::vector<Vehicle>{};
}

void initAiTable(QTableWidget* t) {
    t->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    t->verticalHeader()->setVisible(false);
    t->verticalHeader()->setDefaultSectionSize(28);
    t->setEditTriggers(QAbstractItemView::NoEditTriggers);
    t->setSelectionBehavior(QAbstractItemView::SelectRows);
    t->setSelectionMode(QAbstractItemView::SingleSelection);
}

QPushButton* aiBtn(const QString& txt, const QString& bg) {
    QPushButton* b = new QPushButton(txt);
    b->setCursor(Qt::PointingHandCursor);
    b->setStyleSheet("background-color: " + bg + "; color: white; padding: 7px 13px; border-radius: 6px; font-weight: bold;");
    return b;
}
}  // namespace

AiIntelligencePanel::AiIntelligencePanel(std::function<void()> onDataChanged,
                                         PermissionCheck canApproveSeverity,
                                         OperatorNameFn currentOperator,
                                         ExternalHazardsFn externalHazards,
                                         QWidget* parent)
    : QWidget(parent),
      onDataChanged_(std::move(onDataChanged)),
      canApproveSeverity_(std::move(canApproveSeverity)),
      currentOperator_(std::move(currentOperator)),
      externalHazards_(std::move(externalHazards)) {

    QVBoxLayout* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(10);

    // Top Action Bar
    QHBoxLayout* top = new QHBoxLayout;
    QPushButton* analyzeSelBtn = aiBtn("Analyze Selected Incident", "#0D9488");
    QPushButton* analyzeAllBtn = aiBtn("Analyze All Active Incidents", "#2563EB");
    QPushButton* acceptBtn = aiBtn("Accept AI Severity", "#059669");
    overridePriorityCombo_ = new QComboBox;
    overridePriorityCombo_->addItems({"Critical", "High", "Medium", "Low"});
    QPushButton* modifyBtn = aiBtn("Apply Manual Override", "#D97706");
    QPushButton* rejectBtn = aiBtn("Reject AI Suggestion", "#DC2626");
    QPushButton* linkDupBtn = aiBtn("Confirm & Link Duplicate", "#7C3AED");

    top->addWidget(analyzeSelBtn);
    top->addWidget(analyzeAllBtn);
    top->addStretch();
    top->addWidget(acceptBtn);
    top->addWidget(overridePriorityCombo_);
    top->addWidget(modifyBtn);
    top->addWidget(rejectBtn);
    top->addWidget(linkDupBtn);
    root->addLayout(top);

    QSplitter* mainSplit = new QSplitter(Qt::Horizontal);

    // Left: Incidents + Escalation Alerts
    QSplitter* leftSplit = new QSplitter(Qt::Vertical);
    incidentListTable_ = new QTableWidget(0, 6);
    incidentListTable_->setHorizontalHeaderLabels(
        {"ID", "Type", "Location", "Current Prio", "AI Recommended", "Human Review"}
    );
    initAiTable(incidentListTable_);
    leftSplit->addWidget(incidentListTable_);

    escalationTable_ = new QTableWidget(0, 4);
    escalationTable_->setHorizontalHeaderLabels(
        {"Risk Severity", "Incident", "Escalation Alert", "Recommended Action"}
    );
    initAiTable(escalationTable_);
    leftSplit->addWidget(escalationTable_);
    leftSplit->setStretchFactor(0, 2);
    leftSplit->setStretchFactor(1, 1);
    mainSplit->addWidget(leftSplit);

    // Right: Detailed Explainability + Duplicate Detection
    QWidget* rightPane = new QWidget;
    QVBoxLayout* rightLay = new QVBoxLayout(rightPane);
    rightLay->setContentsMargins(6, 0, 0, 0);

    summaryHeader_ = new QLabel("Select an incident to inspect AI assessment & explainability.");
    summaryHeader_->setWordWrap(true);
    summaryHeader_->setStyleSheet(
        "background-color: #FFFFFF; border: 1px solid #E2E8F0; border-radius: 8px; padding: 10px; "
        "color: #2563EB; font-weight: bold;"
    );
    rightLay->addWidget(summaryHeader_);

    explanationBox_ = new QTextEdit;
    explanationBox_->setReadOnly(true);
    explanationBox_->setStyleSheet(
        "background-color: #FFFFFF; border: 1px solid #E2E8F0; border-radius: 8px; padding: 10px; color: #1E293B;"
    );
    rightLay->addWidget(explanationBox_, 2);

    QLabel* dupTitle = new QLabel("Potential Duplicate / Related Reports (Human Confirmation Required)");
    dupTitle->setStyleSheet("color: #FBBF24; font-weight: bold; margin-top: 4px;");
    rightLay->addWidget(dupTitle);

    duplicateTable_ = new QTableWidget(0, 4);
    duplicateTable_->setHorizontalHeaderLabels({"Candidate ID", "Similarity", "Type / Location", "Match Reason"});
    initAiTable(duplicateTable_);
    rightLay->addWidget(duplicateTable_, 1);

    mainSplit->addWidget(rightPane);
    mainSplit->setStretchFactor(0, 3);
    mainSplit->setStretchFactor(1, 3);
    root->addWidget(mainSplit, 1);

    QObject::connect(incidentListTable_, &QTableWidget::itemSelectionChanged, [this]() {
        int r = incidentListTable_->currentRow();
        if (r >= 0 && incidentListTable_->item(r, 0)) {
            selectedIncidentId_ = incidentListTable_->item(r, 0)->text().toInt();
            displayAssessmentFor(selectedIncidentId_);
        }
    });

    QObject::connect(analyzeSelBtn, &QPushButton::clicked, [this]() {
        if (selectedIncidentId_ <= 0) {
            QMessageBox::information(this, "AI Analysis", "Select an incident first.");
            return;
        }
        Incident inc;
        if (!getIncidentById(selectedIncidentId_, inc)) return;
        auto hazards = externalHazards_ ? externalHazards_() : std::vector<std::string>{};
        auto assessment = IncidentIntelligenceEngine::instance().analyzeIncident(inc, readFleetSnapshot(), hazards);
        IncidentIntelligenceEngine::instance().saveAssessment(assessment);
        EventLogger::instance().log("AI", "INFO", "AI analyzed Incident #" + std::to_string(inc.id));
        refresh();
        displayAssessmentFor(inc.id);
    });

    QObject::connect(analyzeAllBtn, &QPushButton::clicked, [this]() {
        auto incs = getIncidentsSnapshot();
        auto fleet = readFleetSnapshot();
        auto hazards = externalHazards_ ? externalHazards_() : std::vector<std::string>{};
        int count = 0;
        for (const auto& inc : incs) {
            if (inc.status != RESOLVED) {
                auto a = IncidentIntelligenceEngine::instance().analyzeIncident(inc, fleet, hazards);
                IncidentIntelligenceEngine::instance().saveAssessment(a);
                count++;
            }
        }
        EventLogger::instance().log("AI", "INFO", "Batch AI analysis completed for " + std::to_string(count) + " active incident(s).");
        refresh();
        if (selectedIncidentId_ > 0) displayAssessmentFor(selectedIncidentId_);
    });

    auto handleHumanDecision = [this](const std::string& decisionType, bool applyRec, bool applyManual) {
        if (selectedIncidentId_ <= 0) {
            QMessageBox::information(this, "AI Review", "Select an incident first.");
            return;
        }
        if (canApproveSeverity_ && !canApproveSeverity_("approve_ai_severity")) {
            QMessageBox::warning(this, "Permission Denied",
                                 "Your current role is not authorized to approve or modify incident severity.");
            return;
        }
        Incident inc;
        if (!getIncidentById(selectedIncidentId_, inc)) return;
        auto hazards = externalHazards_ ? externalHazards_() : std::vector<std::string>{};
        auto assessment = IncidentIntelligenceEngine::instance().analyzeIncident(inc, readFleetSnapshot(), hazards);
        IncidentIntelligenceEngine::instance().saveAssessment(assessment);

        std::string op = currentOperator_ ? currentOperator_() : "operator";
        Priority chosen = assessment.recommendedSeverity;
        Priority* applyPtr = nullptr;
        if (applyRec) {
            applyPtr = &chosen;
        } else if (applyManual) {
            chosen = static_cast<Priority>(overridePriorityCombo_->currentIndex() + 1);
            applyPtr = &chosen;
        }

        if (IncidentIntelligenceEngine::instance().recordHumanDecision(selectedIncidentId_, decisionType, op, applyPtr)) {
            refresh();
            displayAssessmentFor(selectedIncidentId_);
            if (onDataChanged_) onDataChanged_();
        }
    };

    QObject::connect(acceptBtn, &QPushButton::clicked, [handleHumanDecision]() {
        handleHumanDecision("Accepted", true, false);
    });
    QObject::connect(modifyBtn, &QPushButton::clicked, [handleHumanDecision]() {
        handleHumanDecision("Modified", false, true);
    });
    QObject::connect(rejectBtn, &QPushButton::clicked, [handleHumanDecision]() {
        handleHumanDecision("Rejected", false, false);
    });

    QObject::connect(linkDupBtn, &QPushButton::clicked, [this]() {
        if (selectedIncidentId_ <= 0) return;
        if (canApproveSeverity_ && !canApproveSeverity_("link_duplicate_incident")) {
            QMessageBox::warning(this, "Permission Denied",
                                 "Your current role is not authorized to link duplicate incidents.");
            return;
        }
        int r = duplicateTable_->currentRow();
        if (r < 0 || !duplicateTable_->item(r, 0)) {
            QMessageBox::information(this, "Duplicate Linking", "Select a duplicate candidate row first.");
            return;
        }
        int candId = duplicateTable_->item(r, 0)->text().toInt();
        double sim = duplicateTable_->item(r, 1)->text().remove('%').toDouble() / 100.0;
        QString reason = duplicateTable_->item(r, 3)->text();

        auto reply = QMessageBox::question(
            this, "Confirm Duplicate Link",
            QString("Link Incident #%1 as a related/duplicate report of Incident #%2?\nOriginal records and audit history will be preserved.")
                .arg(selectedIncidentId_).arg(candId)
        );
        if (reply != QMessageBox::Yes) return;

        std::string op = currentOperator_ ? currentOperator_() : "operator";
        if (IncidentIntelligenceEngine::instance().confirmDuplicateLink(
                selectedIncidentId_, candId, sim, reason.toStdString(), op)) {
            refresh();
            displayAssessmentFor(selectedIncidentId_);
            if (onDataChanged_) onDataChanged_();
        }
    });

    refresh();
}

void AiIntelligencePanel::selectIncident(int incidentId) {
    selectedIncidentId_ = incidentId;
    for (int i = 0; i < incidentListTable_->rowCount(); i++) {
        if (incidentListTable_->item(i, 0) && incidentListTable_->item(i, 0)->text().toInt() == incidentId) {
            incidentListTable_->selectRow(i);
            break;
        }
    }
    displayAssessmentFor(incidentId);
}

void AiIntelligencePanel::refresh() {
    auto incs = getIncidentsSnapshot();
    auto fleet = readFleetSnapshot();
    auto hazards = externalHazards_ ? externalHazards_() : std::vector<std::string>{};

    incidentListTable_->setRowCount(static_cast<int>(incs.size()));
    for (int i = 0; i < static_cast<int>(incs.size()); i++) {
        const auto& inc = incs[i];
        AiIncidentAssessment saved;
        bool hasSaved = IncidentIntelligenceEngine::instance().loadAssessment(inc.id, saved);
        if (!hasSaved) {
            saved = IncidentIntelligenceEngine::instance().analyzeIncident(inc, fleet, hazards);
        }

        incidentListTable_->setItem(i, 0, new QTableWidgetItem(QString::number(inc.id)));
        incidentListTable_->setItem(i, 1, new QTableWidgetItem(QString::fromStdString(inc.type)));
        incidentListTable_->setItem(i, 2, new QTableWidgetItem(QString::fromStdString(inc.location)));
        incidentListTable_->setItem(i, 3, new QTableWidgetItem(QString::fromStdString(getPriorityName(inc.priority))));
        incidentListTable_->setItem(i, 4, new QTableWidgetItem(
            QString::fromStdString(getPriorityName(saved.recommendedSeverity)) +
            QString(" (%1%)").arg(static_cast<int>(saved.confidence * 100))
        ));
        incidentListTable_->setItem(i, 5, new QTableWidgetItem(
            QString::fromStdString(hasSaved ? saved.humanDecision : "Not Reviewed")
        ));
    }

    auto risks = IncidentIntelligenceEngine::instance().evaluateEscalationRisks(incs, fleet, hazards);
    escalationTable_->setRowCount(static_cast<int>(risks.size()));
    for (int i = 0; i < static_cast<int>(risks.size()); i++) {
        const auto& rk = risks[i];
        auto* sevItem = new QTableWidgetItem(QString::fromStdString(rk.severity));
        sevItem->setForeground(rk.severity == "Critical" ? QColor("#EF4444") : QColor("#F59E0B"));
        escalationTable_->setItem(i, 0, sevItem);
        escalationTable_->setItem(i, 1, new QTableWidgetItem(rk.incidentId > 0 ? "#" + QString::number(rk.incidentId) : "Region"));
        escalationTable_->setItem(i, 2, new QTableWidgetItem(QString::fromStdString(rk.title + ": " + rk.explanation)));
        escalationTable_->setItem(i, 3, new QTableWidgetItem(QString::fromStdString(rk.recommendedAction)));
    }
}

void AiIntelligencePanel::displayAssessmentFor(int incidentId) {
    Incident inc;
    if (!getIncidentById(incidentId, inc)) return;

    auto fleet = readFleetSnapshot();
    auto hazards = externalHazards_ ? externalHazards_() : std::vector<std::string>{};
    auto a = IncidentIntelligenceEngine::instance().analyzeIncident(inc, fleet, hazards);

    AiIncidentAssessment persisted;
    if (IncidentIntelligenceEngine::instance().loadAssessment(incidentId, persisted)) {
        a.humanDecision = persisted.humanDecision;
        a.humanOperator = persisted.humanOperator;
        a.decidedAt = persisted.decidedAt;
    }

    summaryHeader_->setText(
        QString("Incident #%1 | Current Severity: %2 | AI Recommended: %3 (Confidence: %4%) | Review: %5%6")
            .arg(inc.id)
            .arg(QString::fromStdString(getPriorityName(inc.priority)))
            .arg(QString::fromStdString(getPriorityName(a.recommendedSeverity)))
            .arg(static_cast<int>(a.confidence * 100))
            .arg(QString::fromStdString(a.humanDecision))
            .arg(inc.duplicateOfId > 0 ? QString(" [Linked to #%1]").arg(inc.duplicateOfId) : "")
    );

    std::ostringstream oss;
    oss << "=== STRUCTURED EXTRACTION ===\n"
        << "Detected Type: " << a.detectedType << "\n"
        << "Detected Location: " << a.detectedLocation << "\n"
        << "People Affected: " << (a.extractedPeopleAffected > 0
                                        ? std::to_string(a.extractedPeopleAffected) +
                                              (a.peopleEstimatedFromPhrase ? " (qualitative estimate)" : "")
                                        : "Not specified")
        << "\nInjuries / Casualties Detected: " << (a.casualtiesOrInjuriesDetected ? "Yes" : "None explicitly reported") << "\n"
        << "Analysis Method: " << a.analysisMethod << "\n\n"
        << "=== EXPLAINABILITY ===\n"
        << "What Was Detected: " << a.whatDetected << "\n"
        << "Why Detected: " << a.whyDetected << "\n"
        << "Influencing Data: " << a.influencingData << "\n"
        << "Confidence Basis: " << a.confidenceExplanation << "\n\n"
        << "=== IMMEDIATE RISKS ===\n";
    if (a.immediateRisks.empty()) oss << "- No critical escalation phrases detected.\n";
    for (const auto& r : a.immediateRisks) oss << "- " << r << "\n";

    oss << "\n=== REQUIRED SERVICES & LIVE FLEET AVAILABILITY ===\n";
    for (const auto& f : a.fleetAvailabilityNotes) oss << "- " << f << "\n";

    oss << "\n=== MISSING OR UNCLEAR INFORMATION ===\n";
    if (a.missingInformation.empty()) oss << "- All core operational fields supplied.\n";
    for (const auto& m : a.missingInformation) oss << "- " << m << "\n";

    oss << "\n=== RECOMMENDED NEXT ACTIONS (REQUIRES HUMAN APPROVAL) ===\n";
    for (const auto& act : a.recommendedActions) oss << "- " << act << "\n";

    if (!a.humanOperator.empty()) {
        oss << "\nLast Human Decision: " << a.humanDecision << " by " << a.humanOperator
            << " at " << a.decidedAt << "\n";
    }

    explanationBox_->setPlainText(QString::fromStdString(oss.str()));

    auto dups = IncidentIntelligenceEngine::instance().detectDuplicates(inc, getIncidentsSnapshot());
    duplicateTable_->setRowCount(static_cast<int>(dups.size()));
    for (int i = 0; i < static_cast<int>(dups.size()); i++) {
        const auto& d = dups[i];
        duplicateTable_->setItem(i, 0, new QTableWidgetItem(QString::number(d.candidateIncidentId)));
        duplicateTable_->setItem(i, 1, new QTableWidgetItem(QString("%1%").arg(static_cast<int>(d.similarityScore * 100))));
        duplicateTable_->setItem(i, 2, new QTableWidgetItem(QString::fromStdString(d.candidateType + " @ " + d.candidateLocation)));
        duplicateTable_->setItem(i, 3, new QTableWidgetItem(QString::fromStdString(d.reason)));
    }
}
