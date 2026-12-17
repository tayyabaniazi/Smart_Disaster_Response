#include <QAbstractItemView>
#include <QApplication>
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSocketNotifier>
#include <QSpinBox>
#include <QSplitter>
#include <QStackedWidget>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTextEdit>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

#include <csignal>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <string>
#include <unistd.h>
#include <vector>

#include "../common/logging/event_logger.h"
#include "../fleet/fleet.h"
#include "../incident/fifo_manager.h"
#include "../incident/incident.h"
#include "../incident/incident_manager.h"
#include "../incident/process_manager.h"
#include "../incident/scheduler.h"
#include "../incident/signal_manager.h"
#include "../incident/thread_manager.h"
#include "chart_widgets.h"
#include "fleet_panel.h"

namespace {

struct Alert {
    int id = 0;
    int incidentId = 0;
    QString type;
    QString severity;
    QString location;
    QString description;
    QString status;
    QString date;
};

std::vector<Alert> gAlerts;

void saveAlerts() {
    std::ofstream file("data/alerts.txt");
    if (!file.is_open()) return;

    for (const auto& a : gAlerts) {
        file << a.id << " "
             << a.incidentId << " "
             << std::quoted(a.type.toStdString()) << " "
             << std::quoted(a.severity.toStdString()) << " "
             << std::quoted(a.location.toStdString()) << " "
             << std::quoted(a.description.toStdString()) << " "
             << std::quoted(a.status.toStdString()) << " "
             << std::quoted(a.date.toStdString()) << "\n";
    }
}

void loadAlerts() {
    gAlerts.clear();
    std::ifstream file("data/alerts.txt");
    if (!file.is_open()) return;

    std::string line;
    while (std::getline(file, line)) {
        std::stringstream row(line);
        int id = 0, incidentId = 0;
        std::string type, severity, location, description, status, date;

        if (!(row >> id)) continue;
        row >> std::ws;

        if (row.peek() == '"') {
            if (!(row >> std::quoted(type) >> std::quoted(severity) >> std::quoted(location) >>
                  std::quoted(description) >> std::quoted(status) >> std::quoted(date))) {
                continue;
            }
        } else {
            if (!(row >> incidentId >> std::quoted(type) >> std::quoted(severity) >>
                  std::quoted(location) >> std::quoted(description) >> std::quoted(status) >>
                  std::quoted(date))) {
                continue;
            }
        }

        gAlerts.push_back({
            id,
            incidentId,
            QString::fromStdString(type),
            QString::fromStdString(severity),
            QString::fromStdString(location),
            QString::fromStdString(description),
            QString::fromStdString(status),
            QString::fromStdString(date)
        });
    }
}

QFrame* createKpiCard(const QString& titleText, const QString& accentHex, QLabel*& valueLabelOut) {
    QFrame* card = new QFrame;
    card->setStyleSheet(
        "QFrame { background-color: #18243C; border: 1px solid #263754; border-radius: 10px; }"
    );
    QVBoxLayout* lay = new QVBoxLayout(card);
    lay->setContentsMargins(16, 12, 16, 12);
    lay->setSpacing(4);

    QLabel* title = new QLabel(titleText);
    title->setStyleSheet("color: #94A3B8; font-size: 11px; font-weight: bold; border: none;");

    valueLabelOut = new QLabel("0");
    valueLabelOut->setStyleSheet("color: " + accentHex + "; font-size: 26px; font-weight: bold; border: none;");

    lay->addWidget(title);
    lay->addWidget(valueLabelOut);
    return card;
}

QPushButton* createNavButton(const QString& text) {
    QPushButton* btn = new QPushButton(text);
    btn->setCheckable(true);
    btn->setCursor(Qt::PointingHandCursor);
    btn->setStyleSheet(
        "QPushButton {"
        "  background-color: transparent;"
        "  color: #CBD5E1;"
        "  font-size: 13px;"
        "  font-weight: 500;"
        "  text-align: left;"
        "  padding: 11px 14px;"
        "  border-radius: 8px;"
        "  border: none;"
        "}"
        "QPushButton:hover {"
        "  background-color: #1D2D49;"
        "  color: #FFFFFF;"
        "}"
        "QPushButton:checked {"
        "  background-color: #0F766E;"
        "  color: #FFFFFF;"
        "  font-weight: bold;"
        "}"
    );
    return btn;
}

QPushButton* createActionButton(const QString& text, const QString& bgHex) {
    QPushButton* btn = new QPushButton(text);
    btn->setCursor(Qt::PointingHandCursor);
    btn->setStyleSheet(
        "QPushButton {"
        "  background-color: " + bgHex + ";"
        "  color: white;"
        "  font-size: 12px;"
        "  font-weight: bold;"
        "  padding: 8px 14px;"
        "  border-radius: 6px;"
        "  border: none;"
        "}"
        "QPushButton:hover { opacity: 0.9; background-color: #1E40AF; }"
    );
    return btn;
}

QColor colorForPriorityName(Priority p) {
    switch (p) {
        case CRITICAL: return QColor("#EF4444");
        case HIGH: return QColor("#F59E0B");
        case MEDIUM: return QColor("#38BDB0");
        case LOW: return QColor("#60A5FA");
        default: return QColor("#94A3B8");
    }
}

QColor colorForStatusName(Status s) {
    switch (s) {
        case PENDING: return QColor("#F59E0B");
        case IN_PROGRESS: return QColor("#38BDF8");
        case RESOLVED: return QColor("#10B981");
        default: return QColor("#94A3B8");
    }
}

void styleTable(QTableWidget* table) {
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table->verticalHeader()->setVisible(false);
    table->verticalHeader()->setDefaultSectionSize(30);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setAlternatingRowColors(true);
}

}  // namespace

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);

    app.setStyleSheet(
        "QWidget { font-family: 'Segoe UI', 'Ubuntu', sans-serif; color: #E2E8F0; }"
        "QMainWindow, QDialog { background-color: #111A2E; }"
        "QLineEdit, QTextEdit, QComboBox, QSpinBox {"
        "  background-color: #1A2742; color: #F8FAFC; border: 1px solid #334155;"
        "  border-radius: 6px; padding: 6px 10px; selection-background-color: #0D9488;"
        "}"
        "QComboBox QAbstractItemView { background-color: #1A2742; color: #F8FAFC; selection-background-color: #0D9488; }"
        "QTableWidget {"
        "  background-color: #162238; alternate-background-color: #1B2942;"
        "  color: #E2E8F0; gridline-color: #263754; border: 1px solid #263754; border-radius: 8px;"
        "}"
        "QTableWidget::item:selected { background-color: #0F766E; color: white; }"
        "QHeaderView::section {"
        "  background-color: #1E2E4A; color: #38BDB0; padding: 8px;"
        "  border: none; border-bottom: 1px solid #2D4163; font-weight: bold; font-size: 12px;"
        "}"
        "QMessageBox { background-color: #111A2E; }"
        "QMessageBox QPushButton, QDialogButtonBox QPushButton {"
        "  background-color: #0D9488; color: white; padding: 7px 14px; border-radius: 5px; font-weight: bold;"
        "}"
    );

    setupSignalHandlers();
    loadIncidents();
    loadVehicles();
    loadAlerts();

    IncidentThreadManager threadManager;
    std::string tmErr;
    threadManager.start(&tmErr);

    QWidget window;
    window.setWindowTitle("Smart Disaster Response & Rescue Coordination Centre");
    window.resize(1380, 840);

    QHBoxLayout* rootLayout = new QHBoxLayout(&window);
    rootLayout->setContentsMargins(0, 0, 0, 0);
    rootLayout->setSpacing(0);

    // ================= SIDEBAR =================
    QWidget* sidebar = new QWidget;
    sidebar->setFixedWidth(235);
    sidebar->setStyleSheet("background-color: #0B1220; border-right: 1px solid #1E293B;");
    QVBoxLayout* sideLayout = new QVBoxLayout(sidebar);
    sideLayout->setContentsMargins(14, 22, 14, 16);
    sideLayout->setSpacing(6);

    QLabel* logo = new QLabel("DISASTER\nRESPONSE EOC");
    logo->setStyleSheet("color: #38BDB0; font-size: 19px; font-weight: bold; letter-spacing: 0.5px;");
    QLabel* subLogo = new QLabel("Linux OS Coordination Suite");
    subLogo->setStyleSheet("color: #64748B; font-size: 11px; margin-bottom: 14px;");

    QPushButton* navDashboard = createNavButton("  Dashboard Overview");
    QPushButton* navIncidents = createNavButton("  Incident Management");
    QPushButton* navFleet = createNavButton("  Fleet & Dispatch");
    QPushButton* navAlerts = createNavButton("  Emergency Alerts");
    QPushButton* navScheduling = createNavButton("  Scheduling & Benchmarks");
    QPushButton* navProcesses = createNavButton("  OS Process / IPC / Threads");
    QPushButton* navLogs = createNavButton("  System Activity Log");

    std::vector<QPushButton*> navButtons = {
        navDashboard, navIncidents, navFleet, navAlerts, navScheduling, navProcesses, navLogs
    };
    navDashboard->setChecked(true);

    sideLayout->addWidget(logo);
    sideLayout->addWidget(subLogo);
    for (auto* b : navButtons) sideLayout->addWidget(b);
    sideLayout->addStretch();

    QLabel* pidFooter = new QLabel(
        "Parent PID: " + QString::number(::getpid()) + "\nFIFO: " DISASTER_FIFO_PATH
    );
    pidFooter->setStyleSheet("color: #64748B; font-size: 11px; padding-top: 8px;");
    sideLayout->addWidget(pidFooter);

    // ================= MAIN AREA =================
    QWidget* mainContainer = new QWidget;
    mainContainer->setStyleSheet("background-color: #111A2E;");
    QVBoxLayout* mainCol = new QVBoxLayout(mainContainer);
    mainCol->setContentsMargins(24, 18, 24, 18);
    mainCol->setSpacing(14);

    // Top Header Bar
    QHBoxLayout* topBar = new QHBoxLayout;
    QLabel* pageHeading = new QLabel("Emergency Operations Dashboard");
    pageHeading->setStyleSheet("color: #F8FAFC; font-size: 22px; font-weight: bold;");
    QLabel* statusPill = new QLabel("● OS KERNEL IPC & THREADS ONLINE");
    statusPill->setStyleSheet(
        "background-color: #064E3B; color: #34D399; font-size: 11px; font-weight: bold;"
        "padding: 6px 12px; border-radius: 12px;"
    );
    topBar->addWidget(pageHeading);
    topBar->addStretch();
    topBar->addWidget(statusPill);
    mainCol->addLayout(topBar);

    QStackedWidget* stack = new QStackedWidget;
    mainCol->addWidget(stack);

    rootLayout->addWidget(sidebar);
    rootLayout->addWidget(mainContainer);

    // =========================================================================
    // PAGE 0: DASHBOARD OVERVIEW
    // =========================================================================
    QWidget* dashPage = new QWidget;
    QVBoxLayout* dashLay = new QVBoxLayout(dashPage);
    dashLay->setContentsMargins(0, 0, 0, 0);
    dashLay->setSpacing(14);

    QGridLayout* kpiGrid = new QGridLayout;
    kpiGrid->setSpacing(12);
    QLabel *kpiTotal, *kpiActive, *kpiCritical, *kpiPending;
    QLabel *kpiResolved, *kpiAvailVeh, *kpiAssignedVeh, *kpiPendingDispatch;

    kpiGrid->addWidget(createKpiCard("TOTAL INCIDENTS", "#38BDB0", kpiTotal), 0, 0);
    kpiGrid->addWidget(createKpiCard("ACTIVE INCIDENTS", "#38BDF8", kpiActive), 0, 1);
    kpiGrid->addWidget(createKpiCard("CRITICAL INCIDENTS", "#EF4444", kpiCritical), 0, 2);
    kpiGrid->addWidget(createKpiCard("PENDING QUEUE", "#F59E0B", kpiPending), 0, 3);
    kpiGrid->addWidget(createKpiCard("RESOLVED", "#10B981", kpiResolved), 1, 0);
    kpiGrid->addWidget(createKpiCard("AVAILABLE VEHICLES", "#10B981", kpiAvailVeh), 1, 1);
    kpiGrid->addWidget(createKpiCard("ASSIGNED VEHICLES", "#F87171", kpiAssignedVeh), 1, 2);
    kpiGrid->addWidget(createKpiCard("PENDING DISPATCHES", "#FBBF24", kpiPendingDispatch), 1, 3);
    dashLay->addLayout(kpiGrid);

    QHBoxLayout* quickBar = new QHBoxLayout;
    QPushButton* qAddInc = createActionButton("+ Register Incident", "#0D9488");
    QPushButton* qFcfs = createActionButton("Process Next (FCFS)", "#2563EB");
    QPushButton* qPrio = createActionButton("Process Next (Priority)", "#7C3AED");
    QPushButton* qWorker = createActionButton("Run Worker (fork/exec)", "#0284C7");
    QPushButton* qFifo = createActionButton("Dispatch via FIFO", "#D97706");
    QPushButton* qComplete = createActionButton("Complete Selected", "#059669");
    quickBar->addWidget(qAddInc);
    quickBar->addWidget(qFcfs);
    quickBar->addWidget(qPrio);
    quickBar->addWidget(qWorker);
    quickBar->addWidget(qFifo);
    quickBar->addWidget(qComplete);
    quickBar->addStretch();
    dashLay->addLayout(quickBar);

    QTableWidget* dashTable = new QTableWidget(0, 6);
    dashTable->setHorizontalHeaderLabels({"ID", "Type", "Location", "Priority", "Status", "Registered"});
    styleTable(dashTable);
    dashLay->addWidget(dashTable, 1);

    QFrame* noticeBox = new QFrame;
    noticeBox->setStyleSheet("background-color: #2E1D2B; border: 1px solid #7F1D1D; border-radius: 8px;");
    QVBoxLayout* noticeLay = new QVBoxLayout(noticeBox);
    QLabel* noticeTitle = new QLabel("EMERGENCY RESPONSE STATUS");
    noticeTitle->setStyleSheet("color: #FCA5A5; font-size: 12px; font-weight: bold; border: none;");
    QLabel* noticeText = new QLabel("Monitoring critical incidents, IPC pipes/FIFOs, and rescue fleet readiness.");
    noticeText->setWordWrap(true);
    noticeText->setStyleSheet("color: #E2E8F0; font-size: 12px; border: none;");
    noticeLay->addWidget(noticeTitle);
    noticeLay->addWidget(noticeText);
    dashLay->addWidget(noticeBox);
    stack->addWidget(dashPage);

    // =========================================================================
    // PAGE 1: INCIDENT MANAGEMENT
    // =========================================================================
    QWidget* incPage = new QWidget;
    QVBoxLayout* incLay = new QVBoxLayout(incPage);
    incLay->setContentsMargins(0, 0, 0, 0);
    incLay->setSpacing(12);

    QHBoxLayout* filterBar = new QHBoxLayout;
    QLineEdit* incSearch = new QLineEdit;
    incSearch->setPlaceholderText("Search by type, location, or description...");
    QComboBox* incPrioFilter = new QComboBox;
    incPrioFilter->addItems({"All Priorities", "Critical", "High", "Medium", "Low"});
    QComboBox* incStatusFilter = new QComboBox;
    incStatusFilter->addItems({"All Statuses", "Pending", "In Progress", "Resolved"});
    QPushButton* incAddBtn = createActionButton("+ New Incident", "#0D9488");
    QPushButton* incStartBtn = createActionButton("Start Selected", "#2563EB");
    QPushButton* incResolveBtn = createActionButton("Mark Resolved", "#059669");
    QPushButton* incEnqueueBtn = createActionButton("Enqueue to Intake Thread", "#7C3AED");

    filterBar->addWidget(incSearch, 2);
    filterBar->addWidget(incPrioFilter);
    filterBar->addWidget(incStatusFilter);
    filterBar->addWidget(incAddBtn);
    filterBar->addWidget(incStartBtn);
    filterBar->addWidget(incResolveBtn);
    filterBar->addWidget(incEnqueueBtn);
    incLay->addLayout(filterBar);

    QSplitter* incSplit = new QSplitter(Qt::Vertical);
    QTableWidget* incTable = new QTableWidget(0, 7);
    incTable->setHorizontalHeaderLabels(
        {"ID", "Type", "Location", "Priority", "Status", "Registered At", "Est. Burst (s)"}
    );
    styleTable(incTable);
    incTable->setSortingEnabled(true);
    incSplit->addWidget(incTable);

    QFrame* detailCard = new QFrame;
    detailCard->setStyleSheet("QFrame { background-color: #18243C; border: 1px solid #263754; border-radius: 8px; }");
    QVBoxLayout* detailLay = new QVBoxLayout(detailCard);
    QLabel* detailTitle = new QLabel("Selected Incident Inspector");
    detailTitle->setStyleSheet("color: #38BDB0; font-size: 13px; font-weight: bold; border: none;");
    QLabel* detailBody = new QLabel("Select an incident row above to view full description, timestamps, waiting time, and turnaround time.");
    detailBody->setWordWrap(true);
    detailBody->setStyleSheet("color: #CBD5E1; font-size: 12px; border: none;");
    detailLay->addWidget(detailTitle);
    detailLay->addWidget(detailBody);
    incSplit->addWidget(detailCard);
    incSplit->setStretchFactor(0, 3);
    incSplit->setStretchFactor(1, 1);
    incLay->addWidget(incSplit);
    stack->addWidget(incPage);

    // =========================================================================
    // PAGE 2: FLEET & DISPATCH MANAGEMENT
    // =========================================================================
    QWidget* fleetPage = new QWidget;
    QVBoxLayout* fleetPageLay = new QVBoxLayout(fleetPage);
    fleetPageLay->setContentsMargins(0, 0, 0, 0);
    FleetPanel* fleetPanel = nullptr;
    stack->addWidget(fleetPage);

    // =========================================================================
    // PAGE 3: EMERGENCY ALERTS
    // =========================================================================
    QWidget* alertPage = new QWidget;
    QVBoxLayout* alertPageLay = new QVBoxLayout(alertPage);
    alertPageLay->setContentsMargins(0, 0, 0, 0);
    alertPageLay->setSpacing(12);

    QHBoxLayout* alertActions = new QHBoxLayout;
    QComboBox* alertFilter = new QComboBox;
    alertFilter->addItems({"All Alerts", "Active Only", "Acknowledged", "Resolved"});
    QPushButton* createAlertBtn = createActionButton("+ Create Alert", "#0D9488");
    QPushButton* ackAlertBtn = createActionButton("Acknowledge Alert", "#D97706");
    QPushButton* resolveAlertBtn = createActionButton("Resolve Alert", "#059669");
    alertActions->addWidget(alertFilter);
    alertActions->addStretch();
    alertActions->addWidget(createAlertBtn);
    alertActions->addWidget(ackAlertBtn);
    alertActions->addWidget(resolveAlertBtn);
    alertPageLay->addLayout(alertActions);

    QTableWidget* alertTable = new QTableWidget(0, 8);
    alertTable->setHorizontalHeaderLabels(
        {"Alert ID", "Incident ID", "Type", "Severity", "Location", "Status", "Timestamp", "Description"}
    );
    styleTable(alertTable);
    alertPageLay->addWidget(alertTable);
    stack->addWidget(alertPage);

    // =========================================================================
    // PAGE 4: SCHEDULING & PERFORMANCE LAB
    // =========================================================================
    QWidget* schedPage = new QWidget;
    QVBoxLayout* schedLay = new QVBoxLayout(schedPage);
    schedLay->setContentsMargins(0, 0, 0, 0);
    schedLay->setSpacing(10);

    QHBoxLayout* schedCtrl = new QHBoxLayout;
    QComboBox* algCombo = new QComboBox;
    algCombo->addItems({"FCFS", "Priority Scheduling", "Round Robin", "Shortest Job First (SJF)"});
    QSpinBox* quantumSpin = new QSpinBox;
    quantumSpin->setRange(1, 20);
    quantumSpin->setValue(4);
    quantumSpin->setPrefix("Quantum: ");
    QComboBox* dataSourceCombo = new QComboBox;
    dataSourceCombo->addItems({"Current Live Incidents", "Benchmark Sample (12 Incidents)"});
    QPushButton* runSimBtn = createActionButton("Run Schedule Simulation", "#2563EB");
    QPushButton* runExpBtn = createActionButton("Run X-vs-Y Performance Experiment", "#0D9488");

    schedCtrl->addWidget(algCombo);
    schedCtrl->addWidget(quantumSpin);
    schedCtrl->addWidget(dataSourceCombo);
    schedCtrl->addWidget(runSimBtn);
    schedCtrl->addWidget(runExpBtn);
    schedLay->addLayout(schedCtrl);

    QHBoxLayout* schedMetrics = new QHBoxLayout;
    QLabel *simAvgWaitLbl, *simAvgTurnLbl, *simTotalDurLbl, *expBestLbl;
    schedMetrics->addWidget(createKpiCard("AVG WAITING TIME (s)", "#38BDF8", simAvgWaitLbl));
    schedMetrics->addWidget(createKpiCard("AVG TURNAROUND (s)", "#A855F7", simAvgTurnLbl));
    schedMetrics->addWidget(createKpiCard("MAKESPAN (s)", "#F59E0B", simTotalDurLbl));
    schedMetrics->addWidget(createKpiCard("BEST ALGORITHM (X vs Y)", "#10B981", expBestLbl));
    schedLay->addLayout(schedMetrics);

    ScheduleGanttWidget* ganttChart = new ScheduleGanttWidget;
    schedLay->addWidget(ganttChart);

    QSplitter* schedBottomSplit = new QSplitter(Qt::Horizontal);
    QTableWidget* schedStepsTable = new QTableWidget(0, 7);
    schedStepsTable->setHorizontalHeaderLabels(
        {"ID", "Type", "Priority", "Burst", "Start-End", "Wait (s)", "Selection Reason"}
    );
    styleTable(schedStepsTable);
    schedBottomSplit->addWidget(schedStepsTable);

    QWidget* expRight = new QWidget;
    QVBoxLayout* expRightLay = new QVBoxLayout(expRight);
    expRightLay->setContentsMargins(0, 0, 0, 0);
    ExperimentComparisonChartWidget* expChart = new ExperimentComparisonChartWidget;
    QLabel* expSummaryLbl = new QLabel("Click 'Run X-vs-Y Performance Experiment' to compare FCFS, Priority, Round Robin, and SJF.");
    expSummaryLbl->setWordWrap(true);
    expSummaryLbl->setStyleSheet("background-color: #18243C; padding: 8px; border-radius: 6px; color: #CBD5E1; font-size: 11px;");
    expRightLay->addWidget(expChart, 1);
    expRightLay->addWidget(expSummaryLbl);
    schedBottomSplit->addWidget(expRight);
    schedLay->addWidget(schedBottomSplit, 1);
    stack->addWidget(schedPage);

    // =========================================================================
    // PAGE 5: OS PROCESS, IPC & THREAD MONITOR
    // =========================================================================
    QWidget* procPage = new QWidget;
    QVBoxLayout* procLay = new QVBoxLayout(procPage);
    procLay->setContentsMargins(0, 0, 0, 0);
    procLay->setSpacing(12);

    QGridLayout* osCards = new QGridLayout;
    QLabel *osParentPidLbl, *osStackLbl, *osQueueLbl, *osSemLbl;
    QLabel *osProcessedLbl, *osSigUsr1Lbl, *osSigIntLbl, *osBackpressureLbl;
    osCards->addWidget(createKpiCard("PARENT PID", "#38BDB0", osParentPidLbl), 0, 0);
    osCards->addWidget(createKpiCard("INTAKE STACK SIZE", "#A855F7", osStackLbl), 0, 1);
    osCards->addWidget(createKpiCard("SHARED QUEUE (cap 12)", "#38BDF8", osQueueLbl), 0, 2);
    osCards->addWidget(createKpiCard("SEMAPHORES (empty/filled)", "#F59E0B", osSemLbl), 0, 3);
    osCards->addWidget(createKpiCard("THREADS PROCESSED", "#10B981", osProcessedLbl), 1, 0);
    osCards->addWidget(createKpiCard("SIGUSR1 DELIVERED", "#EF4444", osSigUsr1Lbl), 1, 1);
    osCards->addWidget(createKpiCard("SIGINT DELIVERED", "#F97316", osSigIntLbl), 1, 2);
    osCards->addWidget(createKpiCard("SEM BACKPRESSURE WAITS", "#FBBF24", osBackpressureLbl), 1, 3);
    procLay->addLayout(osCards);

    QHBoxLayout* osActions = new QHBoxLayout;
    QPushButton* osRunWorkerBtn = createActionButton("Fork/Exec Worker (Latest Pending)", "#0284C7");
    QPushButton* osBatchThreadBtn = createActionButton("Stress-Test Threads (Enqueue Active)", "#7C3AED");
    QPushButton* osSigUsr1Btn = createActionButton("Send SIGUSR1 Alert", "#DC2626");
    QPushButton* osSendFifoBtn = createActionButton("Send Latest via Named FIFO", "#D97706");
    osActions->addWidget(osRunWorkerBtn);
    osActions->addWidget(osBatchThreadBtn);
    osActions->addWidget(osSigUsr1Btn);
    osActions->addWidget(osSendFifoBtn);
    osActions->addStretch();
    procLay->addLayout(osActions);

    QSplitter* osTablesSplit = new QSplitter(Qt::Vertical);
    QTableWidget* workerTable = new QTableWidget(0, 7);
    workerTable->setHorizontalHeaderLabels(
        {"Time", "Incident ID", "Parent PID", "Child PID", "Exit Code", "Duration (ms)", "Pipe Output / Error"}
    );
    styleTable(workerTable);
    osTablesSplit->addWidget(workerTable);

    QTableWidget* fifoTable = new QTableWidget(0, 4);
    fifoTable->setHorizontalHeaderLabels({"Time", "FIFO Path", "Result", "Message Payload / Error"});
    styleTable(fifoTable);
    osTablesSplit->addWidget(fifoTable);
    procLay->addWidget(osTablesSplit, 1);
    stack->addWidget(procPage);

    // =========================================================================
    // PAGE 6: SYSTEM ACTIVITY / EVENT LOG
    // =========================================================================
    QWidget* logPage = new QWidget;
    QVBoxLayout* logLay = new QVBoxLayout(logPage);
    logLay->setContentsMargins(0, 0, 0, 0);
    logLay->setSpacing(10);

    QHBoxLayout* logTop = new QHBoxLayout;
    QComboBox* logCategoryFilter = new QComboBox;
    logCategoryFilter->addItems({"ALL", "INCIDENT", "SCHEDULER", "PROCESS", "IPC", "SIGNAL", "THREAD", "SYNC", "FLEET", "ERROR"});
    QPushButton* logClearBtn = createActionButton("Clear In-Memory Feed", "#475569");
    logTop->addWidget(new QLabel("Category Filter:"));
    logTop->addWidget(logCategoryFilter);
    logTop->addStretch();
    logTop->addWidget(logClearBtn);
    logLay->addLayout(logTop);

    QTableWidget* logTable = new QTableWidget(0, 5);
    logTable->setHorizontalHeaderLabels({"Seq", "Timestamp", "Category", "Level", "Event Details"});
    styleTable(logTable);
    logLay->addWidget(logTable);
    stack->addWidget(logPage);

    // =========================================================================
    // SHARED REFRESH & HELPER LOGIC
    // =========================================================================
    auto refreshAll = [&]() {
        auto incidents = getIncidentsSnapshot();
        const Vehicle* vehicles = getVehicles();
        int totalVehicles = getVehicleCount();

        int totalInc = static_cast<int>(incidents.size());
        int activeInc = 0, criticalInc = 0, pendingInc = 0, resolvedInc = 0;
        for (const auto& inc : incidents) {
            if (inc.status != RESOLVED) activeInc++;
            if (inc.status == PENDING) pendingInc++;
            if (inc.status == RESOLVED) resolvedInc++;
            if (inc.priority == CRITICAL && inc.status != RESOLVED) criticalInc++;
        }

        int availVeh = 0, assignedVeh = 0;
        for (int i = 0; i < totalVehicles; i++) {
            if (vehicles[i].status == AVAILABLE) availVeh++;
            else assignedVeh++;
        }

        int activeAlertsCount = 0;
        for (const auto& a : gAlerts) {
            if (a.status != "Resolved") activeAlertsCount++;
        }

        int pendingDispatches = fleetPanel ? fleetPanel->dispatchManager().getStatistics().pendingRequests : 0;

        kpiTotal->setText(QString::number(totalInc));
        kpiActive->setText(QString::number(activeInc));
        kpiCritical->setText(QString::number(criticalInc));
        kpiPending->setText(QString::number(pendingInc));
        kpiResolved->setText(QString::number(resolvedInc));
        kpiAvailVeh->setText(QString::number(availVeh));
        kpiAssignedVeh->setText(QString::number(assignedVeh));
        kpiPendingDispatch->setText(QString::number(pendingDispatches));

        noticeText->setText(
            QString("%1 active incident(s) (%2 critical), %3 vehicle(s) ready, %4 pending dispatch(es), %5 active alert(s).")
                .arg(activeInc)
                .arg(criticalInc)
                .arg(availVeh)
                .arg(pendingDispatches)
                .arg(activeAlertsCount)
        );

        // Dashboard Table
        dashTable->setRowCount(totalInc);
        for (int i = 0; i < totalInc; i++) {
            const auto& inc = incidents[i];
            dashTable->setItem(i, 0, new QTableWidgetItem(QString::number(inc.id)));
            dashTable->setItem(i, 1, new QTableWidgetItem(QString::fromStdString(inc.type)));
            dashTable->setItem(i, 2, new QTableWidgetItem(QString::fromStdString(inc.location)));

            auto* pItem = new QTableWidgetItem(QString::fromStdString(getPriorityName(inc.priority)));
            pItem->setForeground(colorForPriorityName(inc.priority));
            dashTable->setItem(i, 3, pItem);

            auto* sItem = new QTableWidgetItem(QString::fromStdString(getStatusName(inc.status)));
            sItem->setForeground(colorForStatusName(inc.status));
            dashTable->setItem(i, 4, sItem);

            dashTable->setItem(i, 5, new QTableWidgetItem(QString::fromStdString(inc.registrationTime)));
        }

        // Incident Management Table (filtered)
        incTable->setSortingEnabled(false);
        QString q = incSearch->text().trimmed().toLower();
        QString pf = incPrioFilter->currentText();
        QString sf = incStatusFilter->currentText();

        std::vector<Incident> filtered;
        for (const auto& inc : incidents) {
            if (pf != "All Priorities" && QString::fromStdString(getPriorityName(inc.priority)) != pf) continue;
            if (sf != "All Statuses" && QString::fromStdString(getStatusName(inc.status)) != sf) continue;
            if (!q.isEmpty()) {
                QString hay = QString::fromStdString(inc.type + " " + inc.location + " " + inc.description).toLower();
                if (!hay.contains(q)) continue;
            }
            filtered.push_back(inc);
        }

        incTable->setRowCount(static_cast<int>(filtered.size()));
        for (int i = 0; i < static_cast<int>(filtered.size()); i++) {
            const auto& inc = filtered[i];
            auto* idItem = new QTableWidgetItem;
            idItem->setData(Qt::DisplayRole, inc.id);
            incTable->setItem(i, 0, idItem);
            incTable->setItem(i, 1, new QTableWidgetItem(QString::fromStdString(inc.type)));
            incTable->setItem(i, 2, new QTableWidgetItem(QString::fromStdString(inc.location)));

            auto* pItem = new QTableWidgetItem(QString::fromStdString(getPriorityName(inc.priority)));
            pItem->setForeground(colorForPriorityName(inc.priority));
            incTable->setItem(i, 3, pItem);

            auto* sItem = new QTableWidgetItem(QString::fromStdString(getStatusName(inc.status)));
            sItem->setForeground(colorForStatusName(inc.status));
            incTable->setItem(i, 4, sItem);

            incTable->setItem(i, 5, new QTableWidgetItem(QString::fromStdString(inc.registrationTime)));
            incTable->setItem(i, 6, new QTableWidgetItem(QString::number(inc.estimatedBurstSec)));
        }
        incTable->setSortingEnabled(true);

        // Alerts Table
        QString af = alertFilter->currentText();
        std::vector<Alert> visibleAlerts;
        for (const auto& a : gAlerts) {
            if (af == "Active Only" && a.status != "Active") continue;
            if (af == "Acknowledged" && a.status != "Acknowledged") continue;
            if (af == "Resolved" && a.status != "Resolved") continue;
            visibleAlerts.push_back(a);
        }
        alertTable->setRowCount(static_cast<int>(visibleAlerts.size()));
        for (int i = 0; i < static_cast<int>(visibleAlerts.size()); i++) {
            const auto& a = visibleAlerts[i];
            alertTable->setItem(i, 0, new QTableWidgetItem(QString::number(a.id)));
            alertTable->setItem(i, 1, new QTableWidgetItem(a.incidentId == 0 ? "Manual" : QString::number(a.incidentId)));
            alertTable->setItem(i, 2, new QTableWidgetItem(a.type));
            auto* sevItem = new QTableWidgetItem(a.severity);
            if (a.severity == "Critical") sevItem->setForeground(QColor("#EF4444"));
            else if (a.severity == "High") sevItem->setForeground(QColor("#F59E0B"));
            alertTable->setItem(i, 3, sevItem);
            alertTable->setItem(i, 4, new QTableWidgetItem(a.location));
            auto* stItem = new QTableWidgetItem(a.status);
            if (a.status == "Resolved") stItem->setForeground(QColor("#10B981"));
            else if (a.status == "Acknowledged") stItem->setForeground(QColor("#38BDF8"));
            else stItem->setForeground(QColor("#EF4444"));
            alertTable->setItem(i, 5, stItem);
            alertTable->setItem(i, 6, new QTableWidgetItem(a.date));
            alertTable->setItem(i, 7, new QTableWidgetItem(a.description));
        }

        // OS Telemetry
        auto tel = threadManager.getTelemetry();
        osParentPidLbl->setText(QString::number(::getpid()));
        osStackLbl->setText(QString::number(tel.intakeStackSizeBytes / 1024) + " KB");
        osQueueLbl->setText(QString("%1 / %2").arg(tel.currentQueueSize).arg(tel.queueCapacity));
        osSemLbl->setText(QString("%1 / %2").arg(tel.emptySlotsCount).arg(tel.filledSlotsCount));
        osProcessedLbl->setText(QString::number(tel.processedTotal));
        osSigUsr1Lbl->setText(QString::number(getSigusr1Count()));
        osSigIntLbl->setText(QString::number(getSigintCount()));
        osBackpressureLbl->setText(QString::number(tel.backpressureWaitCount));

        auto procHist = getWorkerProcessHistory();
        workerTable->setRowCount(static_cast<int>(procHist.size()));
        for (int i = 0; i < static_cast<int>(procHist.size()); i++) {
            const auto& r = procHist[procHist.size() - 1 - i];
            workerTable->setItem(i, 0, new QTableWidgetItem(QString::fromStdString(r.timestamp)));
            workerTable->setItem(i, 1, new QTableWidgetItem(QString::number(r.incidentId)));
            workerTable->setItem(i, 2, new QTableWidgetItem(QString::number(r.parentPid)));
            workerTable->setItem(i, 3, new QTableWidgetItem(QString::number(r.childPid)));
            workerTable->setItem(i, 4, new QTableWidgetItem(QString::number(r.exitCode)));
            workerTable->setItem(i, 5, new QTableWidgetItem(QString::number(r.durationMs)));
            workerTable->setItem(i, 6, new QTableWidgetItem(QString::fromStdString(r.success ? r.workerOutput : r.errorMessage)));
        }

        auto fifoHist = getFifoSendHistory();
        fifoTable->setRowCount(static_cast<int>(fifoHist.size()));
        for (int i = 0; i < static_cast<int>(fifoHist.size()); i++) {
            const auto& f = fifoHist[fifoHist.size() - 1 - i];
            fifoTable->setItem(i, 0, new QTableWidgetItem(QString::fromStdString(f.timestamp)));
            fifoTable->setItem(i, 1, new QTableWidgetItem(QString::fromStdString(f.fifoPath)));
            auto* resItem = new QTableWidgetItem(f.success ? "SENT" : "ERROR");
            resItem->setForeground(f.success ? QColor("#10B981") : QColor("#EF4444"));
            fifoTable->setItem(i, 2, resItem);
            fifoTable->setItem(i, 3, new QTableWidgetItem(QString::fromStdString(f.success ? f.payload : f.errorMessage)));
        }

        // Event Logs
        auto events = EventLogger::instance().getEvents(250);
        QString catFilter = logCategoryFilter->currentText();
        std::vector<SystemEvent> filtEvents;
        for (auto it = events.rbegin(); it != events.rend(); ++it) {
            if (catFilter != "ALL" && QString::fromStdString(it->category) != catFilter &&
                !(catFilter == "ERROR" && it->level == "ERROR")) {
                continue;
            }
            filtEvents.push_back(*it);
        }
        logTable->setRowCount(static_cast<int>(filtEvents.size()));
        for (int i = 0; i < static_cast<int>(filtEvents.size()); i++) {
            const auto& ev = filtEvents[i];
            logTable->setItem(i, 0, new QTableWidgetItem(QString::number(ev.sequenceId)));
            logTable->setItem(i, 1, new QTableWidgetItem(QString::fromStdString(ev.timestamp)));
            logTable->setItem(i, 2, new QTableWidgetItem(QString::fromStdString(ev.category)));
            auto* lvlItem = new QTableWidgetItem(QString::fromStdString(ev.level));
            if (ev.level == "ERROR") lvlItem->setForeground(QColor("#EF4444"));
            else if (ev.level == "WARN") lvlItem->setForeground(QColor("#F59E0B"));
            else lvlItem->setForeground(QColor("#38BDB0"));
            logTable->setItem(i, 3, lvlItem);
            logTable->setItem(i, 4, new QTableWidgetItem(QString::fromStdString(ev.message)));
        }

        if (fleetPanel) fleetPanel->refresh();
    };

    // Instantiate FleetPanel now that refreshAll is defined
    fleetPanel = new FleetPanel([&]() { refreshAll(); });
    fleetPageLay->addWidget(fleetPanel);

    // Helper: Get Selected Incident ID from either Dashboard or Incident table
    auto getSelectedIdFromTable = [&](QTableWidget* tbl) -> int {
        int r = tbl->currentRow();
        if (r < 0 || !tbl->item(r, 0)) return -1;
        return tbl->item(r, 0)->text().toInt();
    };

    // Helper: Add Incident Dialog
    auto openAddIncidentDialog = [&]() {
        QDialog dlg(&window);
        dlg.setWindowTitle("Register New Emergency Incident");
        dlg.resize(450, 380);
        QVBoxLayout* lay = new QVBoxLayout(&dlg);
        QFormLayout* form = new QFormLayout;

        QComboBox* typeInput = new QComboBox;
        typeInput->setEditable(true);
        typeInput->addItems({"Fire", "Medical Emergency", "Earthquake", "Flood", "Accident", "Landslide", "Other"});
        QLineEdit* locInput = new QLineEdit;
        QTextEdit* descInput = new QTextEdit;
        descInput->setMaximumHeight(95);
        QComboBox* prioInput = new QComboBox;
        prioInput->addItems({"Critical", "High", "Medium", "Low"});
        QSpinBox* burstInput = new QSpinBox;
        burstInput->setRange(1, 60);
        burstInput->setValue(8);
        burstInput->setSuffix(" sec");

        form->addRow("Incident Type:", typeInput);
        form->addRow("Location:", locInput);
        form->addRow("Description:", descInput);
        form->addRow("Priority:", prioInput);
        form->addRow("Est. Service Burst:", burstInput);
        lay->addLayout(form);

        QDialogButtonBox* btns = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
        lay->addWidget(btns);
        QObject::connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        QObject::connect(btns, &QDialogButtonBox::accepted, [&]() {
            Incident item;
            item.type = typeInput->currentText().trimmed().toStdString();
            item.location = locInput->text().trimmed().toStdString();
            item.description = descInput->toPlainText().trimmed().toStdString();
            item.priority = static_cast<Priority>(prioInput->currentIndex() + 1);
            item.estimatedBurstSec = burstInput->value();

            int newId = 0;
            bool sigSent = false;
            std::string err;
            if (!registerIncidentWithAlerts(item, &newId, &sigSent, &err)) {
                QMessageBox::warning(&dlg, "Validation Error", QString::fromStdString(err));
                return;
            }

            if (item.priority == CRITICAL || item.priority == HIGH) {
                int newAlertId = 1;
                for (const auto& a : gAlerts) {
                    if (a.id >= newAlertId) newAlertId = a.id + 1;
                }
                gAlerts.push_back({
                    newAlertId,
                    newId,
                    QString::fromStdString(item.type),
                    QString::fromStdString(getPriorityName(item.priority)),
                    QString::fromStdString(item.location),
                    QString::fromStdString(item.description),
                    "Active",
                    QDateTime::currentDateTime().toString("dd-MM-yyyy hh:mm AP")
                });
                saveAlerts();
            }

            refreshAll();
            dlg.accept();
        });
        dlg.exec();
    };

    // ================= NAVIGATION CONNECTIONS =================
    struct NavBinding { QPushButton* btn; int idx; QString title; };
    std::vector<NavBinding> bindings = {
        {navDashboard, 0, "Emergency Operations Dashboard"},
        {navIncidents, 1, "Incident Management & Triage"},
        {navFleet, 2, "Rescue Fleet & Dispatch Control"},
        {navAlerts, 3, "Emergency Alerts & Notifications"},
        {navScheduling, 4, "Scheduling & Performance Analysis Lab"},
        {navProcesses, 5, "Linux Process, IPC & Thread Monitor"},
        {navLogs, 6, "System Activity & Event Log"}
    };
    for (const auto& nb : bindings) {
        QObject::connect(nb.btn, &QPushButton::clicked, [&, nb]() {
            for (auto* b : navButtons) b->setChecked(b == nb.btn);
            pageHeading->setText(nb.title);
            stack->setCurrentIndex(nb.idx);
            refreshAll();
        });
    }

    // ================= DASHBOARD & INCIDENT ACTIONS =================
    QObject::connect(qAddInc, &QPushButton::clicked, openAddIncidentDialog);
    QObject::connect(incAddBtn, &QPushButton::clicked, openAddIncidentDialog);

    QObject::connect(qFcfs, &QPushButton::clicked, [&]() {
        Incident chosen;
        std::string reason;
        if (processNextFCFS(chosen, &reason)) {
            refreshAll();
            QMessageBox::information(&window, "FCFS Scheduling", QString::fromStdString(reason));
        } else {
            QMessageBox::information(&window, "FCFS Scheduling", "No pending incidents available.");
        }
    });

    QObject::connect(qPrio, &QPushButton::clicked, [&]() {
        Incident chosen;
        std::string reason;
        if (processNextPriority(chosen, &reason)) {
            refreshAll();
            QMessageBox::information(&window, "Priority Scheduling", QString::fromStdString(reason));
        } else {
            QMessageBox::information(&window, "Priority Scheduling", "No pending incidents available.");
        }
    });

    QObject::connect(qWorker, &QPushButton::clicked, [&]() {
        int id = getSelectedIdFromTable(dashTable);
        if (id <= 0) {
            QMessageBox::warning(&window, "No Selection", "Please select an incident from the table first.");
            return;
        }
        Incident inc;
        if (!getIncidentById(id, inc)) return;
        auto res = runIncidentWorkerDetailed(inc);
        refreshAll();
        if (res.success) {
            QMessageBox::information(
                &window, "Worker Process Completed",
                QString("Parent PID: %1\nChild PID: %2\nExit Code: %3\nDuration: %4 ms\n\nPipe Payload:\n%5")
                    .arg(res.parentPid).arg(res.childPid).arg(res.exitCode)
                    .arg(res.durationMs).arg(QString::fromStdString(res.workerOutput))
            );
        } else {
            QMessageBox::warning(&window, "Worker Process Error", QString::fromStdString(res.errorMessage));
        }
    });

    QObject::connect(qFifo, &QPushButton::clicked, [&]() {
        int id = getSelectedIdFromTable(dashTable);
        if (id <= 0) {
            QMessageBox::warning(&window, "No Selection", "Please select an incident from the table first.");
            return;
        }
        Incident inc;
        if (!getIncidentById(id, inc)) return;
        auto res = sendIncidentToFleetDetailed(inc, DISASTER_FIFO_PATH);
        refreshAll();
        if (res.success) {
            QMessageBox::information(&window, "Named FIFO IPC Sent",
                                     QString("Sent via %1:\n%2").arg(QString::fromStdString(res.fifoPath),
                                                                     QString::fromStdString(res.payload)));
        } else {
            QMessageBox::warning(&window, "Named FIFO Offline / Error",
                                 QString::fromStdString(res.errorMessage) +
                                     "\n\nTip: Start ./fifo_receiver or the Fleet Dispatcher receiver.");
        }
    });

    auto completeByIdWithFeedback = [&](int id) {
        if (id <= 0) {
            QMessageBox::warning(&window, "No Selection", "Please select an incident row first.");
            return;
        }
        std::string err;
        if (completeIncidentById(id, &err)) {
            refreshAll();
            QMessageBox::information(&window, "Incident Resolved",
                                     QString("Incident #%1 marked as Resolved.").arg(id));
        } else {
            QMessageBox::warning(&window, "Cannot Complete", QString::fromStdString(err));
        }
    };

    QObject::connect(qComplete, &QPushButton::clicked, [&]() {
        completeByIdWithFeedback(getSelectedIdFromTable(dashTable));
    });
    QObject::connect(incResolveBtn, &QPushButton::clicked, [&]() {
        completeByIdWithFeedback(getSelectedIdFromTable(incTable));
    });

    QObject::connect(incStartBtn, &QPushButton::clicked, [&]() {
        int id = getSelectedIdFromTable(incTable);
        if (id <= 0) {
            QMessageBox::warning(&window, "No Selection", "Select an incident row first.");
            return;
        }
        if (updateIncidentStatusById(id, IN_PROGRESS)) refreshAll();
    });

    QObject::connect(incEnqueueBtn, &QPushButton::clicked, [&]() {
        int id = getSelectedIdFromTable(incTable);
        if (id <= 0) {
            QMessageBox::warning(&window, "No Selection", "Select an incident row first.");
            return;
        }
        std::string err;
        if (!threadManager.submitIncidentForProcessing(id, &err)) {
            QMessageBox::warning(&window, "Thread Queue Error", QString::fromStdString(err));
        } else {
            QTimer::singleShot(120, [&]() { refreshAll(); });
        }
    });

    QObject::connect(incSearch, &QLineEdit::textChanged, [&](const QString&) { refreshAll(); });
    QObject::connect(incPrioFilter, &QComboBox::currentTextChanged, [&](const QString&) { refreshAll(); });
    QObject::connect(incStatusFilter, &QComboBox::currentTextChanged, [&](const QString&) { refreshAll(); });

    QObject::connect(incTable, &QTableWidget::itemSelectionChanged, [&]() {
        int id = getSelectedIdFromTable(incTable);
        Incident inc;
        if (id > 0 && getIncidentById(id, inc)) {
            detailBody->setText(
                QString("<b>Incident #%1 — %2</b> (%3)<br>"
                        "<b>Location:</b> %4 &nbsp;|&nbsp; <b>Status:</b> %5 &nbsp;|&nbsp; <b>Registered:</b> %6<br>"
                        "<b>Description:</b> %7<br>"
                        "<b>Waiting Time:</b> %8 s &nbsp;|&nbsp; <b>Turnaround Time:</b> %9 s")
                    .arg(inc.id)
                    .arg(QString::fromStdString(inc.type))
                    .arg(QString::fromStdString(getPriorityName(inc.priority)))
                    .arg(QString::fromStdString(inc.location))
                    .arg(QString::fromStdString(getStatusName(inc.status)))
                    .arg(QString::fromStdString(inc.registrationTime))
                    .arg(QString::fromStdString(inc.description))
                    .arg(inc.waitingTimeSec, 0, 'f', 1)
                    .arg(inc.turnaroundTimeSec, 0, 'f', 1)
            );
        }
    });

    // ================= ALERTS ACTIONS =================
    QObject::connect(alertFilter, &QComboBox::currentTextChanged, [&](const QString&) { refreshAll(); });
    QObject::connect(createAlertBtn, &QPushButton::clicked, [&]() {
        QDialog dlg(&window);
        dlg.setWindowTitle("Create Emergency Alert");
        dlg.resize(420, 340);
        QVBoxLayout* lay = new QVBoxLayout(&dlg);
        QFormLayout* form = new QFormLayout;
        QComboBox* typeBox = new QComboBox;
        typeBox->addItems({"Flood", "Fire", "Earthquake", "Landslide", "Storm", "Medical", "Other"});
        QComboBox* sevBox = new QComboBox;
        sevBox->addItems({"Critical", "High", "Medium", "Low"});
        QLineEdit* locIn = new QLineEdit;
        QTextEdit* descIn = new QTextEdit;
        descIn->setMaximumHeight(90);
        form->addRow("Disaster Type:", typeBox);
        form->addRow("Severity:", sevBox);
        form->addRow("Location:", locIn);
        form->addRow("Description:", descIn);
        lay->addLayout(form);
        QDialogButtonBox* btns = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
        lay->addWidget(btns);
        QObject::connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        QObject::connect(btns, &QDialogButtonBox::accepted, [&]() {
            if (locIn->text().trimmed().isEmpty() || descIn->toPlainText().trimmed().isEmpty()) {
                QMessageBox::warning(&dlg, "Missing Fields", "Location and description are required.");
                return;
            }
            int newId = 1;
            for (const auto& a : gAlerts) {
                if (a.id >= newId) newId = a.id + 1;
            }
            gAlerts.push_back({
                newId, 0, typeBox->currentText(), sevBox->currentText(),
                locIn->text().trimmed(), descIn->toPlainText().trimmed(),
                "Active", QDateTime::currentDateTime().toString("dd-MM-yyyy hh:mm AP")
            });
            saveAlerts();
            if (sevBox->currentText() == "Critical" || sevBox->currentText() == "High") {
                sendPriorityAlert();
            }
            refreshAll();
            dlg.accept();
        });
        dlg.exec();
    });

    auto updateAlertStatus = [&](const QString& targetStatus) {
        int r = alertTable->currentRow();
        if (r < 0 || !alertTable->item(r, 0)) {
            QMessageBox::warning(&window, "No Selection", "Select an alert first.");
            return;
        }
        int aid = alertTable->item(r, 0)->text().toInt();
        for (auto& a : gAlerts) {
            if (a.id == aid) {
                a.status = targetStatus;
                saveAlerts();
                EventLogger::instance().log("INCIDENT", "INFO",
                                            "Alert #" + std::to_string(aid) + " marked " + targetStatus.toStdString());
                refreshAll();
                return;
            }
        }
    };
    QObject::connect(ackAlertBtn, &QPushButton::clicked, [&]() { updateAlertStatus("Acknowledged"); });
    QObject::connect(resolveAlertBtn, &QPushButton::clicked, [&]() { updateAlertStatus("Resolved"); });

    // ================= SCHEDULING & BENCHMARKS ACTIONS =================
    QObject::connect(runSimBtn, &QPushButton::clicked, [&]() {
        std::vector<Incident> source = (dataSourceCombo->currentIndex() == 0)
            ? getIncidentsSnapshot()
            : generateExperimentWorkload(12, 77);
        if (source.empty()) {
            QMessageBox::information(&window, "No Incidents", "Add incidents or switch to Benchmark Sample.");
            return;
        }
        ScheduleExecutionResult res;
        int q = quantumSpin->value();
        switch (algCombo->currentIndex()) {
            case 0: res = simulateFCFSSchedule(source); break;
            case 1: res = simulatePrioritySchedule(source); break;
            case 2: res = simulateRoundRobinSchedule(source, q); break;
            default: res = simulateSJFSchedule(source); break;
        }

        simAvgWaitLbl->setText(QString::number(res.averageWaitingTime, 'f', 2));
        simAvgTurnLbl->setText(QString::number(res.averageTurnaroundTime, 'f', 2));
        simTotalDurLbl->setText(QString::number(res.totalDuration));
        ganttChart->setScheduleResult(res);

        schedStepsTable->setRowCount(static_cast<int>(res.steps.size()));
        for (int i = 0; i < static_cast<int>(res.steps.size()); i++) {
            const auto& s = res.steps[i];
            schedStepsTable->setItem(i, 0, new QTableWidgetItem("#" + QString::number(s.incidentId)));
            schedStepsTable->setItem(i, 1, new QTableWidgetItem(QString::fromStdString(s.type)));
            schedStepsTable->setItem(i, 2, new QTableWidgetItem(QString::fromStdString(getPriorityName(s.priority))));
            schedStepsTable->setItem(i, 3, new QTableWidgetItem(QString::number(s.burstTime) + "s"));
            schedStepsTable->setItem(i, 4, new QTableWidgetItem(QString("%1-%2").arg(s.startTime).arg(s.completionTime)));
            schedStepsTable->setItem(i, 5, new QTableWidgetItem(QString::number(s.waitingTime)));
            schedStepsTable->setItem(i, 6, new QTableWidgetItem(QString::fromStdString(s.reason)));
        }
        refreshAll();
    });

    QObject::connect(runExpBtn, &QPushButton::clicked, [&]() {
        auto report = runSchedulingComparisonExperiment({5, 10, 15, 25, 40, 60}, quantumSpin->value());
        expBestLbl->setText(QString::fromStdString(report.bestAlgorithm));
        expChart->setExperimentReport(report);
        expSummaryLbl->setText(QString::fromStdString(report.analysisExplanation));
        refreshAll();
    });

    // ================= PROCESS, IPC & THREAD MONITOR ACTIONS =================
    QObject::connect(osRunWorkerBtn, &QPushButton::clicked, [&]() {
        auto list = getIncidentsSnapshot();
        if (list.empty()) return;
        Incident target = list.back();
        for (const auto& inc : list) {
            if (inc.status == PENDING) { target = inc; break; }
        }
        runIncidentWorkerDetailed(target);
        refreshAll();
    });

    QObject::connect(osBatchThreadBtn, &QPushButton::clicked, [&]() {
        auto list = getIncidentsSnapshot();
        int submitted = 0;
        for (const auto& inc : list) {
            std::string err;
            if (threadManager.submitIncidentForProcessing(inc.id, &err)) submitted++;
        }
        EventLogger::instance().log("THREAD", "INFO",
                                    "Submitted " + std::to_string(submitted) + " incident(s) to Intake Thread.");
        QTimer::singleShot(150, [&]() { refreshAll(); });
    });

    QObject::connect(osSigUsr1Btn, &QPushButton::clicked, [&]() {
        sendPriorityAlert();
    });

    QObject::connect(osSendFifoBtn, &QPushButton::clicked, [&]() {
        auto list = getIncidentsSnapshot();
        if (list.empty()) return;
        sendIncidentToFleetDetailed(list.back(), DISASTER_FIFO_PATH);
        refreshAll();
    });

    // ================= EVENT LOG ACTIONS =================
    QObject::connect(logCategoryFilter, &QComboBox::currentTextChanged, [&](const QString&) { refreshAll(); });
    QObject::connect(logClearBtn, &QPushButton::clicked, [&]() {
        EventLogger::instance().clear();
        refreshAll();
    });

    // ================= ASYNC-SAFE SIGNAL NOTIFIER & TIMERS =================
    int sigFd = getSignalReadFd();
    QSocketNotifier* sigNotifier = nullptr;
    if (sigFd >= 0) {
        sigNotifier = new QSocketNotifier(sigFd, QSocketNotifier::Read, &window);
        QObject::connect(sigNotifier, &QSocketNotifier::activated, [&](int) {
            int sig = 0;
            while (readPendingSignalByte(sig)) {
                if (sig == SIGUSR1) {
                    consumePriorityAlertFlag();
                    recordSignalEvent(SIGUSR1, "High/Critical incident priority alert delivered to process.");
                } else if (sig == SIGINT) {
                    recordSignalEvent(SIGINT, "Controlled shutdown requested via SIGINT.");
                    threadManager.stop();
                    saveIncidents();
                    saveVehicles();
                    saveAlerts();
                    app.quit();
                }
            }
            refreshAll();
        });
    }

    QObject::connect(&app, &QApplication::aboutToQuit, [&]() {
        threadManager.stop();
        saveIncidents();
        saveVehicles();
        saveAlerts();
        cleanupSignalManager();
    });

    QTimer* liveRefreshTimer = new QTimer(&window);
    QObject::connect(liveRefreshTimer, &QTimer::timeout, [&]() {
        if (stack->currentIndex() == 5 || stack->currentIndex() == 6) {
            refreshAll();
        }
    });
    liveRefreshTimer->start(1000);

    refreshAll();
    window.show();
    return app.exec();
}
