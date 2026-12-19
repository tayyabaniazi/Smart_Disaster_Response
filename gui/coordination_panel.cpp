#include "coordination_panel.h"
#include "../coordination/agency_coordinator.h"
#include "../incident/incident.h"
#include "../security/auth_manager.h"

#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QSplitter>
#include <QVBoxLayout>

namespace {
QPushButton* coordBtn(const QString& txt, const QString& bg) {
    QPushButton* b = new QPushButton(txt);
    b->setCursor(Qt::PointingHandCursor);
    b->setStyleSheet("background-color: " + bg + "; color: white; padding: 7px 12px; border-radius: 6px; font-weight: bold;");
    return b;
}

void initCoordTable(QTableWidget* t) {
    t->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    t->verticalHeader()->setVisible(false);
    t->verticalHeader()->setDefaultSectionSize(28);
    t->setEditTriggers(QAbstractItemView::NoEditTriggers);
    t->setSelectionBehavior(QAbstractItemView::SelectRows);
    t->setSelectionMode(QAbstractItemView::SingleSelection);
}
}  // namespace

CoordinationPanel::CoordinationPanel(std::function<void()> onDataChanged, QWidget* parent)
    : QWidget(parent), onDataChanged_(std::move(onDataChanged)) {
    QVBoxLayout* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(10);

    QHBoxLayout* bar = new QHBoxLayout;
    incidentCombo_ = new QComboBox;
    agencyCombo_ = new QComboBox;
    requestInput_ = new QLineEdit;
    requestInput_->setPlaceholderText("Assistance request / coordination note...");

    QPushButton* shareBtn = coordBtn("Share with Agency", "#0D9488");
    QPushButton* ackBtn = coordBtn("Acknowledge Selected Share", "#2563EB");
    QPushButton* noteBtn = coordBtn("Add Update Note", "#7C3AED");
    QPushButton* escBtn = coordBtn("Escalate Incident", "#DC2626");

    bar->addWidget(new QLabel("Incident:"));
    bar->addWidget(incidentCombo_);
    bar->addWidget(new QLabel("Target Agency:"));
    bar->addWidget(agencyCombo_);
    bar->addWidget(requestInput_, 1);
    bar->addWidget(shareBtn);
    bar->addWidget(ackBtn);
    bar->addWidget(noteBtn);
    bar->addWidget(escBtn);
    root->addLayout(bar);

    QSplitter* split = new QSplitter(Qt::Vertical);
    sharesTable_ = new QTableWidget(0, 7);
    sharesTable_->setHorizontalHeaderLabels(
        {"Incident ID", "Owner Agency", "Shared With", "Status", "Assistance Request", "Shared By", "Acknowledged By / At"}
    );
    initCoordTable(sharesTable_);
    split->addWidget(sharesTable_);

    timelineTable_ = new QTableWidget(0, 6);
    timelineTable_->setHorizontalHeaderLabels(
        {"Timestamp", "Incident ID", "Actor", "Role / Agency", "Event Type", "Coordination Details"}
    );
    initCoordTable(timelineTable_);
    split->addWidget(timelineTable_);
    root->addWidget(split, 1);

    QObject::connect(shareBtn, &QPushButton::clicked, [this]() {
        int incId = incidentCombo_->currentData().toInt();
        QString targetAg = agencyCombo_->currentData().toString();
        if (incId <= 0 || targetAg.isEmpty()) return;

        std::string err;
        std::string owner = AuthManager::instance().currentUser().agencyId;
        if (AgencyCoordinator::instance().shareIncidentWithAgency(
                incId, owner, targetAg.toStdString(), requestInput_->text().trimmed().toStdString(), err)) {
            requestInput_->clear();
            refresh();
            if (onDataChanged_) onDataChanged_();
        } else {
            QMessageBox::warning(this, "Share Blocked / Failed", QString::fromStdString(err));
        }
    });

    QObject::connect(ackBtn, &QPushButton::clicked, [this]() {
        int r = sharesTable_->currentRow();
        if (r < 0 || !sharesTable_->item(r, 0)) {
            QMessageBox::information(this, "Acknowledge", "Select a shared incident row first.");
            return;
        }
        int incId = sharesTable_->item(r, 0)->text().toInt();
        QString ag = sharesTable_->item(r, 2)->text();
        std::string err;
        if (AgencyCoordinator::instance().acknowledgeShare(incId, ag.toStdString(), "Unit notified and responding", err)) {
            refresh();
            if (onDataChanged_) onDataChanged_();
        } else {
            QMessageBox::warning(this, "Acknowledge Blocked", QString::fromStdString(err));
        }
    });

    QObject::connect(noteBtn, &QPushButton::clicked, [this]() {
        int incId = incidentCombo_->currentData().toInt();
        if (incId <= 0) return;
        bool ok = false;
        QString note = QInputDialog::getText(this, "Coordination Update", "Enter operational note:", QLineEdit::Normal, "", &ok);
        if (!ok || note.trimmed().isEmpty()) return;
        std::string err;
        if (AgencyCoordinator::instance().addCoordinationUpdate(incId, "STATUS_UPDATE", note.trimmed().toStdString(), err)) {
            refresh();
            if (onDataChanged_) onDataChanged_();
        } else {
            QMessageBox::warning(this, "Update Blocked", QString::fromStdString(err));
        }
    });

    QObject::connect(escBtn, &QPushButton::clicked, [this]() {
        int incId = incidentCombo_->currentData().toInt();
        if (incId <= 0) return;
        bool ok = false;
        QString reason = QInputDialog::getText(this, "Escalate Incident", "Escalation justification:", QLineEdit::Normal, "", &ok);
        if (!ok || reason.trimmed().isEmpty()) return;
        std::string err;
        if (AgencyCoordinator::instance().escalateIncident(incId, reason.trimmed().toStdString(), err)) {
            refresh();
            if (onDataChanged_) onDataChanged_();
        } else {
            QMessageBox::warning(this, "Escalation Blocked", QString::fromStdString(err));
        }
    });

    refresh();
}

void CoordinationPanel::refresh() {
    int prevInc = incidentCombo_->currentData().toInt();
    incidentCombo_->clear();
    const Incident* arr = getIncidents();
    int cnt = getIncidentCount();
    for (int i = 0; i < cnt; i++) {
        const auto& inc = arr[i];
        incidentCombo_->addItem(
            QString("#%1 %2 (%3)").arg(inc.id).arg(QString::fromStdString(inc.type),
                                                 QString::fromStdString(inc.location)),
            inc.id
        );
    }
    int idx = incidentCombo_->findData(prevInc);
    if (idx >= 0) incidentCombo_->setCurrentIndex(idx);

    QString prevAg = agencyCombo_->currentData().toString();
    agencyCombo_->clear();
    for (const auto& ag : AgencyCoordinator::instance().listAgencies()) {
        agencyCombo_->addItem(
            QString::fromStdString(ag.agencyId + " — " + ag.name),
            QString::fromStdString(ag.agencyId)
        );
    }
    int agIdx = agencyCombo_->findData(prevAg);
    if (agIdx >= 0) agencyCombo_->setCurrentIndex(agIdx);

    auto shares = AgencyCoordinator::instance().getAllShares();
    sharesTable_->setRowCount(static_cast<int>(shares.size()));
    for (int i = 0; i < static_cast<int>(shares.size()); i++) {
        const auto& s = shares[i];
        sharesTable_->setItem(i, 0, new QTableWidgetItem(QString::number(s.incidentId)));
        sharesTable_->setItem(i, 1, new QTableWidgetItem(QString::fromStdString(s.ownerAgency)));
        sharesTable_->setItem(i, 2, new QTableWidgetItem(QString::fromStdString(s.targetAgency)));
        auto* stItem = new QTableWidgetItem(QString::fromStdString(s.status));
        stItem->setForeground(s.status == "Acknowledged" ? QColor("#10B981") : QColor("#F59E0B"));
        sharesTable_->setItem(i, 3, stItem);
        sharesTable_->setItem(i, 4, new QTableWidgetItem(QString::fromStdString(s.assistanceRequest)));
        sharesTable_->setItem(i, 5, new QTableWidgetItem(QString::fromStdString(s.sharedBy)));
        sharesTable_->setItem(i, 6, new QTableWidgetItem(
            s.acknowledgedBy.empty() ? "-" : QString::fromStdString(s.acknowledgedBy + " @ " + s.acknowledgedAt)
        ));
    }

    auto timeline = AgencyCoordinator::instance().getTimelineForIncident(0);
    timelineTable_->setRowCount(static_cast<int>(timeline.size()));
    for (int i = 0; i < static_cast<int>(timeline.size()); i++) {
        const auto& ev = timeline[i];
        timelineTable_->setItem(i, 0, new QTableWidgetItem(QString::fromStdString(ev.timestamp)));
        timelineTable_->setItem(i, 1, new QTableWidgetItem("#" + QString::number(ev.incidentId)));
        timelineTable_->setItem(i, 2, new QTableWidgetItem(QString::fromStdString(ev.actorUsername)));
        timelineTable_->setItem(i, 3, new QTableWidgetItem(QString::fromStdString(ev.actorRole + " / " + ev.actorAgency)));
        timelineTable_->setItem(i, 4, new QTableWidgetItem(QString::fromStdString(ev.eventType)));
        timelineTable_->setItem(i, 5, new QTableWidgetItem(QString::fromStdString(ev.details)));
    }
}
