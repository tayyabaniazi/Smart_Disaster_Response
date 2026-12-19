#include "fleet_panel.h"
#include "../resources/manager.h"
#include <algorithm>
#include "../fleet/fleet.h"
#include "../fleet/round_robin.h"
#include "../fleet/sjf.h"
#include "../incident/incident.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLineEdit>
#include <QMessageBox>
#include <QSplitter>
#include <QTabWidget>
#include <QVBoxLayout>

namespace {
QFrame* makeCard(const QString& title, const QString& color, QLabel*& valLabel) {
    QFrame* card = new QFrame;
    card->setStyleSheet("QFrame { background-color: #FFFFFF; border: 1px solid #E2E8F0; border-radius: 10px; }");
    QVBoxLayout* lay = new QVBoxLayout(card);
    lay->setContentsMargins(14, 10, 14, 10);
    QLabel* t = new QLabel(title);
    t->setStyleSheet("color: #64748B; font-size: 10px; font-weight: bold; border: none;");
    valLabel = new QLabel("0");
    valLabel->setStyleSheet("color: " + color + "; font-size: 22px; font-weight: bold; border: none;");
    lay->addWidget(t);
    lay->addWidget(valLabel);
    return card;
}

QPushButton* makeBtn(const QString& text, const QString& bg) {
    QPushButton* b = new QPushButton(text);
    b->setCursor(Qt::PointingHandCursor);
    b->setStyleSheet("background-color: " + bg + "; color: white; padding: 8px 14px; border-radius: 6px; font-weight: bold;");
    return b;
}

void initFleetTable(QTableWidget* tbl) {
    tbl->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    tbl->verticalHeader()->setVisible(false);
    tbl->verticalHeader()->setDefaultSectionSize(28);
    tbl->setEditTriggers(QAbstractItemView::NoEditTriggers);
    tbl->setSelectionBehavior(QAbstractItemView::SelectRows);
    tbl->setSelectionMode(QAbstractItemView::SingleSelection);
}
}  // namespace

FleetPanel::FleetPanel(std::function<void()> onDataChanged, QWidget* parent)
    : QWidget(parent), onDataChanged_(std::move(onDataChanged)) {
    QVBoxLayout* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(12);

    // KPI Cards
    QGridLayout* kpi = new QGridLayout;
    kpi->setSpacing(10);
    kpi->addWidget(makeCard("TOTAL VEHICLES", "#38BDB0", totalLabel_), 0, 0);
    kpi->addWidget(makeCard("AVAILABLE", "#10B981", availLabel_), 0, 1);
    kpi->addWidget(makeCard("ASSIGNED", "#EF4444", assignedLabel_), 0, 2);
    kpi->addWidget(makeCard("COMPLETED DISPATCHES", "#38BDF8", completedLabel_), 0, 3);
    kpi->addWidget(makeCard("WAITING RESOURCES", "#F59E0B", pendingLabel_), 0, 4);
    kpi->addWidget(makeCard("AVG RESPONSE (min)", "#A855F7", avgRespLabel_), 0, 5);
    root->addLayout(kpi);

    // Controls Toolbar
    QHBoxLayout* toolbar = new QHBoxLayout;
    QPushButton* addBtn = makeBtn("+ Add Vehicle", "#0D9488");
    QPushButton* assignBtn = makeBtn("Assign Vehicle", "#2563EB");
    QPushButton* releaseBtn = makeBtn("Release & Retry Queue", "#D97706");

    policyCombo_ = new QComboBox;
    policyCombo_->addItems({"Policy: Round Robin", "Policy: Shortest Job First (SJF)"});
    quantumSpin_ = new QSpinBox;
    quantumSpin_->setRange(1, 30);
    quantumSpin_->setValue(4);
    quantumSpin_->setPrefix("RR Quantum: ");

    fifoToggleBtn_ = makeBtn("Start FIFO Receiver", "#7C3AED");
    fifoStatusLabel_ = new QLabel("FIFO: Stopped");
    fifoStatusLabel_->setStyleSheet("color: #F59E0B; font-weight: bold; padding: 0 8px;");

    toolbar->addWidget(addBtn);
    toolbar->addWidget(assignBtn);
    toolbar->addWidget(releaseBtn);
    toolbar->addSpacing(8);
    toolbar->addWidget(policyCombo_);
    toolbar->addWidget(quantumSpin_);
    toolbar->addWidget(fifoToggleBtn_);
    toolbar->addWidget(fifoStatusLabel_);
    toolbar->addStretch();
    root->addLayout(toolbar);

    // Tabs for Vehicles / Dispatch Queue & History / RR & SJF Scheduler
    QTabWidget* tabs = new QTabWidget;
    tabs->setStyleSheet(
        "QTabWidget::pane { border: 1px solid #263754; border-radius: 6px; background: #111A2E; }"
        "QTabBar::tab { background: #18243C; color: #94A3B8; padding: 9px 18px; margin-right: 4px; border-top-left-radius: 6px; border-top-right-radius: 6px; }"
        "QTabBar::tab:selected { background: #0F766E; color: white; font-weight: bold; }"
    );

    // Tab 1: Vehicles
    QWidget* vehTab = new QWidget;
    QVBoxLayout* vehLay = new QVBoxLayout(vehTab);
    vehicleTable_ = new QTableWidget(0, 7);
    vehicleTable_->setHorizontalHeaderLabels(
        {"ID", "Vehicle Type", "Location", "Status", "Assigned Incident", "Est. Resp (min)", "Completed"}
    );
    initFleetTable(vehicleTable_);
    vehLay->addWidget(vehicleTable_);
    tabs->addTab(vehTab, "Registered Fleet");

    // Tab 2: Dispatch Queue & FIFO History
    QWidget* histTab = new QWidget;
    QVBoxLayout* histLay = new QVBoxLayout(histTab);
    dispatchHistoryTable_ = new QTableWidget(0, 8);
    dispatchHistoryTable_->setHorizontalHeaderLabels(
        {"Time", "Req ID", "Incident ID", "Type", "Location", "Requirement", "Status", "Dispatch Notes"}
    );
    initFleetTable(dispatchHistoryTable_);
    histLay->addWidget(dispatchHistoryTable_);
    tabs->addTab(histTab, "FIFO Dispatch Queue & History");

    // Tab 3: Round Robin & SJF Dispatch Scheduler
    QWidget* schedTab = new QWidget;
    QVBoxLayout* schedLay = new QVBoxLayout(schedTab);
    QHBoxLayout* schedBar = new QHBoxLayout;
    QPushButton* runRRBtn = makeBtn("Run Round Robin Dispatch", "#7C3AED");
    QPushButton* runSJFBtn = makeBtn("Run SJF Dispatch", "#059669");
    schedSummaryLabel_ = new QLabel("Run Round Robin or SJF on active/sample dispatch jobs to inspect execution order, waiting time, and turnaround time.");
    schedSummaryLabel_->setWordWrap(true);
    schedBar->addWidget(runRRBtn);
    schedBar->addWidget(runSJFBtn);
    schedBar->addWidget(schedSummaryLabel_, 1);
    schedLay->addLayout(schedBar);

    schedTable_ = new QTableWidget(0, 7);
    schedTable_->setHorizontalHeaderLabels(
        {"Job / Incident", "Type / Label", "Arrival", "Burst (min)", "Wait (min)", "Turnaround (min)", "Scheduling Decision"}
    );
    initFleetTable(schedTable_);
    schedLay->addWidget(schedTable_);
    tabs->addTab(schedTab, "Round Robin & SJF Dispatch Lab");

    root->addWidget(tabs, 1);

    dispatchManager_.setDispatchCallback([this](const IncomingDispatchRequest&) {
        dirtyFlag_.store(true);
    });

    pollTimer_ = new QTimer(this);
    QObject::connect(pollTimer_, &QTimer::timeout, [this]() {
        if (dirtyFlag_.exchange(false)) {
            refresh();
            if (onDataChanged_) onDataChanged_();
        }
    });
    pollTimer_->start(400);

    // Signals
    QObject::connect(policyCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), [this](int idx) {
        dispatchManager_.setPolicy(idx == 0 ? DISPATCH_ROUND_ROBIN : DISPATCH_SJF);
    });
    QObject::connect(quantumSpin_, QOverload<int>::of(&QSpinBox::valueChanged), [this](int q) {
        dispatchManager_.setTimeQuantum(q);
    });

    QObject::connect(fifoToggleBtn_, &QPushButton::clicked, [this]() {
        if (dispatchManager_.isFifoReceiverRunning()) {
            dispatchManager_.stopFifoReceiver();
            fifoToggleBtn_->setText("Start FIFO Receiver");
            fifoStatusLabel_->setText("FIFO: Stopped");
            fifoStatusLabel_->setStyleSheet("color: #F59E0B; font-weight: bold; padding: 0 8px;");
        } else {
            std::string err;
            if (dispatchManager_.startFifoReceiver(DISASTER_FIFO_PATH, &err)) {
                fifoToggleBtn_->setText("Stop FIFO Receiver");
                fifoStatusLabel_->setText("FIFO: Listening (" DISASTER_FIFO_PATH ")");
                fifoStatusLabel_->setStyleSheet("color: #10B981; font-weight: bold; padding: 0 8px;");
            } else {
                QMessageBox::warning(this, "FIFO Error", QString::fromStdString(err));
            }
        }
    });

    QObject::connect(addBtn, &QPushButton::clicked, [this]() {
        QDialog dlg(this);
        dlg.setWindowTitle("Register Rescue Vehicle");
        dlg.resize(400, 240);
        QVBoxLayout* lay = new QVBoxLayout(&dlg);
        QFormLayout* form = new QFormLayout;
        QComboBox* typeBox = new QComboBox;
        typeBox->setEditable(true);
        typeBox->addItems({"Ambulance", "Fire Truck", "Rescue Vehicle", "Police Vehicle", "Disaster Response Unit"});
        QLineEdit* locIn = new QLineEdit;
        QDoubleSpinBox* respSpin = new QDoubleSpinBox;
        respSpin->setRange(1.0, 120.0);
        respSpin->setValue(6.0);
        respSpin->setSuffix(" min");
        form->addRow("Vehicle Type:", typeBox);
        form->addRow("Station / Location:", locIn);
        form->addRow("Est. Response Time:", respSpin);
        lay->addLayout(form);

        QDialogButtonBox* btns = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
        lay->addWidget(btns);
        QObject::connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        QObject::connect(btns, &QDialogButtonBox::accepted, [&]() {
            Vehicle v;
            v.type = typeBox->currentText().trimmed().toStdString();
            v.location = locIn->text().trimmed().toStdString();
            v.estimatedResponseMin = respSpin->value();
            std::string err;
            if (!validateVehicleInput(v.type, v.location, v.estimatedResponseMin, err)) {
                QMessageBox::warning(&dlg, "Validation Error", QString::fromStdString(err));
                return;
            }
            if (addVehicleRecord(v)) {
                dispatchManager_.retryWaitingRequests();
                refresh();
                if (onDataChanged_) onDataChanged_();
                dlg.accept();
            } else {
                QMessageBox::warning(&dlg, "Error", "Vehicle registration limit reached.");
            }
        });
        dlg.exec();
    });

    QObject::connect(assignBtn, &QPushButton::clicked, [this]() {
        int r = vehicleTable_->currentRow();
        if (r < 0 || !vehicleTable_->item(r, 0)) {
            QMessageBox::information(this, "No Selection", "Select a vehicle row first.");
            return;
        }
        int vid = vehicleTable_->item(r, 0)->text().toInt();
        bool ok = false;
        int iid = QInputDialog::getInt(this, "Assign Vehicle", "Enter Incident ID:", 1, 1, 9999, 1, &ok);
        if (!ok) return;

        if (assignVehicleRecord(vid, iid, false)) {
            refresh();
            if (onDataChanged_) onDataChanged_();
        } else {
            QMessageBox::warning(this, "Assignment Rejected",
                                 "Vehicle is already assigned or Incident ID does not exist.");
        }
    });

    QObject::connect(releaseBtn, &QPushButton::clicked, [this]() {
        int r = vehicleTable_->currentRow();
        if (r < 0 || !vehicleTable_->item(r, 0)) {
            QMessageBox::information(this, "No Selection", "Select a vehicle row first.");
            return;
        }
        int vid = vehicleTable_->item(r, 0)->text().toInt();
        if (dispatchManager_.releaseVehicleAndRetry(vid)) {
            refresh();
            if (onDataChanged_) onDataChanged_();
        } else {
            QMessageBox::warning(this, "Release Failed", "Selected vehicle is already available.");
        }
    });

    auto buildJobsForLab = [this]() -> std::vector<FleetDispatchJob> {
        auto jobs = dispatchManager_.buildActiveDispatchJobs();
        if (!jobs.empty()) return jobs;

        // Build jobs from active incidents if dispatch queue is empty
        const Incident* incs = getIncidents();
        int cnt = getIncidentCount();
        int idx = 0;
        for (int i = 0; i < cnt; i++) {
            if (incs[i].status != RESOLVED) {
                FleetDispatchJob j;
                j.jobId = idx + 1;
                j.incidentId = incs[i].id;
                j.label = incs[i].type + " (" + incs[i].location + ")";
                j.location = incs[i].location;
                j.arrivalTime = idx * 2;
                j.burstTime = 3 + ((incs[i].id * 5) % 10);
                j.priority = static_cast<int>(incs[i].priority);
                jobs.push_back(j);
                idx++;
            }
        }
        return jobs;
    };

    QObject::connect(runRRBtn, &QPushButton::clicked, [this, buildJobsForLab]() {
        auto jobs = buildJobsForLab();
        if (jobs.empty()) {
            QMessageBox::information(this, "Round Robin", "No active incidents or pending dispatches to schedule.");
            return;
        }
        auto res = runFleetRoundRobin(jobs, quantumSpin_->value());
        schedSummaryLabel_->setText(
            QString("Round Robin (q=%1) | Avg Wait: %2m | Avg Turnaround: %3m | Order: %4")
                .arg(res.timeQuantum)
                .arg(res.averageWaitingTime, 0, 'f', 2)
                .arg(res.averageTurnaroundTime, 0, 'f', 2)
                .arg(QString::fromStdString(res.executionOrder))
        );
        schedTable_->setRowCount(static_cast<int>(res.completedJobs.size()));
        for (int i = 0; i < static_cast<int>(res.completedJobs.size()); i++) {
            const auto& j = res.completedJobs[i];
            schedTable_->setItem(i, 0, new QTableWidgetItem("Inc #" + QString::number(j.incidentId)));
            schedTable_->setItem(i, 1, new QTableWidgetItem(QString::fromStdString(j.label)));
            schedTable_->setItem(i, 2, new QTableWidgetItem(QString::number(j.arrivalTime)));
            schedTable_->setItem(i, 3, new QTableWidgetItem(QString::number(j.burstTime)));
            schedTable_->setItem(i, 4, new QTableWidgetItem(QString::number(j.waitingTime)));
            schedTable_->setItem(i, 5, new QTableWidgetItem(QString::number(j.turnaroundTime)));
            schedTable_->setItem(i, 6, new QTableWidgetItem(
                QString("First start t=%1, completed t=%2 (q=%3)").arg(j.firstStartTime).arg(j.completionTime).arg(res.timeQuantum)
            ));
        }
    });

    QObject::connect(runSJFBtn, &QPushButton::clicked, [this, buildJobsForLab]() {
        auto jobs = buildJobsForLab();
        if (jobs.empty()) {
            QMessageBox::information(this, "SJF", "No active incidents or pending dispatches to schedule.");
            return;
        }
        auto res = runFleetSJF(jobs);
        schedSummaryLabel_->setText(
            QString("Non-Preemptive SJF | Avg Wait: %1m | Avg Turnaround: %2m | Order: %3")
                .arg(res.averageWaitingTime, 0, 'f', 2)
                .arg(res.averageTurnaroundTime, 0, 'f', 2)
                .arg(QString::fromStdString(res.executionOrder))
        );
        schedTable_->setRowCount(static_cast<int>(res.schedule.size()));
        for (int i = 0; i < static_cast<int>(res.schedule.size()); i++) {
            const auto& d = res.schedule[i];
            schedTable_->setItem(i, 0, new QTableWidgetItem("Inc #" + QString::number(d.incidentId)));
            schedTable_->setItem(i, 1, new QTableWidgetItem(QString::fromStdString(d.label)));
            schedTable_->setItem(i, 2, new QTableWidgetItem(QString::number(d.arrivalTime)));
            schedTable_->setItem(i, 3, new QTableWidgetItem(QString::number(d.burstTime)));
            schedTable_->setItem(i, 4, new QTableWidgetItem(QString::number(d.waitingTime)));
            schedTable_->setItem(i, 5, new QTableWidgetItem(QString::number(d.turnaroundTime)));
            schedTable_->setItem(i, 6, new QTableWidgetItem(QString::fromStdString(d.decisionReason)));
        }
    });

    refresh();
}

FleetPanel::~FleetPanel() {
    dispatchManager_.stopFifoReceiver();
}

void FleetPanel::refresh() {
    auto stats = dispatchManager_.getStatistics();
    totalLabel_->setText(QString::number(stats.totalVehicles));
    availLabel_->setText(QString::number(stats.availableVehicles));
    assignedLabel_->setText(QString::number(stats.assignedVehicles));
    completedLabel_->setText(QString::number(stats.completedDispatches));
    pendingLabel_->setText(QString::number(stats.pendingRequests));
    avgRespLabel_->setText(QString::number(stats.averageResponseTimeMin, 'f', 1));

    auto vehicles = getVehiclesSnapshot();
    vehicleTable_->setRowCount(static_cast<int>(vehicles.size()));
    for (int i = 0; i < static_cast<int>(vehicles.size()); i++) {
        const auto& v = vehicles[i];
        vehicleTable_->setItem(i, 0, new QTableWidgetItem(QString::number(v.id)));
        vehicleTable_->setItem(i, 1, new QTableWidgetItem(QString::fromStdString(v.type)));
        vehicleTable_->setItem(i, 2, new QTableWidgetItem(QString::fromStdString(v.location)));

        auto* stItem = new QTableWidgetItem(v.status == AVAILABLE ? "Available" : "Assigned");
        stItem->setForeground(v.status == AVAILABLE ? QColor("#10B981") : QColor("#EF4444"));
        vehicleTable_->setItem(i, 3, stItem);

        vehicleTable_->setItem(i, 4, new QTableWidgetItem(v.incidentId > 0 ? "#" + QString::number(v.incidentId) : "-"));
        vehicleTable_->setItem(i, 5, new QTableWidgetItem(QString::number(v.estimatedResponseMin, 'f', 1)));
        vehicleTable_->setItem(i, 6, new QTableWidgetItem(QString::number(v.completedDispatches)));
    }

    auto hist = dispatchManager_.getDispatchHistory();
    // Supply destinations and manifests inherit the shelter agency's scope.
    const std::string prefix = "Supply delivery #";
    auto supply = [&](const auto& r) { return r.incidentType.rfind(prefix, 0) == 0; };
    if (std::any_of(hist.begin(), hist.end(), supply)) {
        relief::Snapshot permitted;
        try { permitted = relief::Manager::read(); }
        catch (const std::exception&) { /* Hide supply tickets if access cannot be verified. */ }
        hist.erase(std::remove_if(hist.begin(), hist.end(), [&](auto& r) {
            if (!supply(r)) return false;
            int id = QString::fromStdString(r.incidentType.substr(prefix.size())).toInt();
            if (!permitted.orders.contains(id)) return true;
            r.notes += " • " + permitted.orders.value(id).manifest().toStdString();
            return false;
        }), hist.end());
    }
    dispatchHistoryTable_->setRowCount(static_cast<int>(hist.size()));
    for (int i = 0; i < static_cast<int>(hist.size()); i++) {
        const auto& d = hist[hist.size() - 1 - i];
        dispatchHistoryTable_->setItem(i, 0, new QTableWidgetItem(QString::fromStdString(d.timestamp)));
        dispatchHistoryTable_->setItem(i, 1, new QTableWidgetItem(QString::number(d.requestId)));
        dispatchHistoryTable_->setItem(i, 2, new QTableWidgetItem("#" + QString::number(d.incidentId)));
        dispatchHistoryTable_->setItem(i, 3, new QTableWidgetItem(QString::fromStdString(d.incidentType)));
        dispatchHistoryTable_->setItem(i, 4, new QTableWidgetItem(QString::fromStdString(d.location)));
        dispatchHistoryTable_->setItem(i, 5, new QTableWidgetItem(QString::fromStdString(d.requiredVehicleType)));

        auto* stItem = new QTableWidgetItem(QString::fromStdString(d.status));
        if (d.status == "Dispatched") stItem->setForeground(QColor("#10B981"));
        else stItem->setForeground(QColor("#F59E0B"));
        dispatchHistoryTable_->setItem(i, 6, stItem);

        dispatchHistoryTable_->setItem(i, 7, new QTableWidgetItem(QString::fromStdString(d.notes)));
    }
}
