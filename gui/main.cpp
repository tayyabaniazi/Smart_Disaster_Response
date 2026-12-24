#include <QAbstractItemView>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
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
#include <QTabWidget>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTextEdit>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

#include <csignal>
#include <fstream>
#include <iomanip>
#include <map>
#include <sstream>
#include <string>
#include <unistd.h>
#include <vector>

#include "../ai/incident_intelligence.h"
#include "../common/config/env_config.h"
#include "../common/database/eoc_database.h"
#include "../common/logging/event_logger.h"
#include "../coordination/agency_coordinator.h"
#include "../copilot/emergency_copilot.h"
#include "../fleet/fleet.h"
#include "../incident/fifo_manager.h"
#include "../incident/incident.h"
#include "../incident/incident_manager.h"
#include "../incident/process_manager.h"
#include "../incident/scheduler.h"
#include "../incident/signal_manager.h"
#include "../incident/thread_manager.h"
#include "../integrations/external_data_service.h"
#include "../notifications/notification_center.h"
#include "../security/auth_manager.h"

#include "ai_intelligence_panel.h"
#include "auth_admin_panel.h"
#include "chart_widgets.h"
#include "command_map_panel.h"
#include "coordination_panel.h"
#include "copilot_panel.h"
#include "fleet_panel.h"
#include "resource_panel.h"
#include "live_intel_panel.h"
#include "notifications_panel.h"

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
            id, incidentId, QString::fromStdString(type), QString::fromStdString(severity),
            QString::fromStdString(location), QString::fromStdString(description),
            QString::fromStdString(status), QString::fromStdString(date)
        });
    }
}

QFrame* createKpiCard(const QString& titleText, const QString& accentHex, QLabel*& valueLabelOut) {
    QFrame* card = new QFrame;
    card->setStyleSheet(
        "QFrame { background-color: #FFFFFF; border: 1px solid #E2E8F0; border-radius: 10px; }"
    );
    QVBoxLayout* lay = new QVBoxLayout(card);
    lay->setContentsMargins(16, 12, 16, 12);
    lay->setSpacing(4);

    QLabel* title = new QLabel(titleText);
    title->setStyleSheet("color: #64748B; font-size: 10px; font-weight: 700; letter-spacing: 0.4px; border: none;");

    valueLabelOut = new QLabel("0");
    valueLabelOut->setStyleSheet("color: " + accentHex + "; font-size: 24px; font-weight: 700; border: none;");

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
        "  background-color: transparent; color: #475569; font-size: 12px; font-weight: 500;"
        "  text-align: left; padding: 8px 12px; border-radius: 8px; border: none;"
        "}"
        "QPushButton:hover { background-color: #F1F5F9; color: #0F172A; }"
        "QPushButton:checked { background-color: #2563EB; color: #FFFFFF; font-weight: 600; }"
    );
    return btn;
}

QPushButton* createActionButton(const QString& text, const QString& bgHex) {
    QPushButton* btn = new QPushButton(text);
    btn->setCursor(Qt::PointingHandCursor);
    btn->setStyleSheet(
        "QPushButton { background-color: " + bgHex + "; color: #FFFFFF; font-size: 12px; font-weight: 600;"
        " padding: 8px 14px; border-radius: 6px; border: none; }"
        "QPushButton:hover { opacity: 0.92; }"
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
    table->verticalHeader()->setDefaultSectionSize(28);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setAlternatingRowColors(true);
}

bool showLoginDialog(QWidget* parent) {
    QDialog dlg(parent);
    dlg.setWindowTitle("Emergency Operations Centre — Operator Sign In");
    dlg.resize(420, 240);
    QVBoxLayout* lay = new QVBoxLayout(&dlg);
    QLabel* title = new QLabel("SMART DISASTER RESPONSE EOC");
    title->setStyleSheet("color: #38BDB0; font-size: 16px; font-weight: bold;");
    lay->addWidget(title);

    QFormLayout* form = new QFormLayout;
    QLineEdit* userIn = new QLineEdit("admin");
    QLineEdit* passIn = new QLineEdit;
    passIn->setEchoMode(QLineEdit::Password);
    passIn->setPlaceholderText("Enter operator password");
    form->addRow("Username:", userIn);
    form->addRow("Password:", passIn);
    lay->addLayout(form);

    QLabel* hint = new QLabel(
        "Seeded Accounts: admin (Admin@1234), commander (Cmdr@1234), tayyaba (Tayyaba@123), "
        "natasha (Natasha@123), rescue_op (Rescue@123), analyst (Analyst@123), viewer (Viewer@123)"
    );
    hint->setWordWrap(true);
    hint->setStyleSheet("color: #94A3B8; font-size: 10px;");
    lay->addWidget(hint);

    QDialogButtonBox* btns = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    lay->addWidget(btns);
    QObject::connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    QObject::connect(btns, &QDialogButtonBox::accepted, [&]() {
        std::string err;
        if (AuthManager::instance().login(userIn->text().trimmed().toStdString(),
                                          passIn->text().toStdString(), err)) {
            dlg.accept();
        } else {
            QMessageBox::warning(&dlg, "Authentication Failed", QString::fromStdString(err));
        }
    });
    return dlg.exec() == QDialog::Accepted;
}

}  // namespace

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);

    app.setStyleSheet(
        "QWidget { font-family: 'Inter', 'Segoe UI', 'Ubuntu', sans-serif; color: #1E293B; }"
        "QMainWindow, QDialog { background-color: #F8FAFC; }"
        "QLineEdit, QTextEdit, QComboBox, QSpinBox, QDoubleSpinBox {"
        "  background-color: #FFFFFF; color: #0F172A; border: 1px solid #CBD5E1;"
        "  border-radius: 6px; padding: 6px 10px; selection-background-color: #2563EB; selection-color: #FFFFFF;"
        "}"
        "QComboBox QAbstractItemView { background-color: #FFFFFF; color: #0F172A; selection-background-color: #2563EB; selection-color: #FFFFFF; }"
        "QTableWidget {"
        "  background-color: #FFFFFF; alternate-background-color: #F8FAFC;"
        "  color: #1E293B; gridline-color: #E2E8F0; border: 1px solid #E2E8F0; border-radius: 8px;"
        "}"
        "QTableWidget::item:selected { background-color: #EFF6FF; color: #1D4ED8; }"
        "QHeaderView::section {"
        "  background-color: #F1F5F9; color: #475569; padding: 8px;"
        "  border: none; border-bottom: 1px solid #E2E8F0; font-weight: 700; font-size: 11px;"
        "}"
        "QTabWidget::pane { border: 1px solid #E2E8F0; border-radius: 8px; background: #FFFFFF; }"
        "QTabBar::tab { background: #F1F5F9; color: #64748B; padding: 8px 16px; border-top-left-radius: 6px; border-top-right-radius: 6px; margin-right: 2px; }"
        "QTabBar::tab:selected { background: #2563EB; color: #FFFFFF; font-weight: 600; }"
        "QMessageBox { background-color: #FFFFFF; }"
        "QMessageBox QPushButton, QDialogButtonBox QPushButton {"
        "  background-color: #2563EB; color: #FFFFFF; padding: 7px 14px; border-radius: 6px; font-weight: 600; border: none;"
        "}"
    );

    EnvConfig::instance().loadDotEnvIfPresent();
    const std::string dbPath = EnvConfig::instance().databasePath();
    EocDatabase::instance().initialize(dbPath);
    AuthManager::instance().initialize(dbPath);

    try {
        relief::Manager::initialize();
    } catch (const std::exception& e) {
        QMessageBox::warning(nullptr, "Resource database unavailable", e.what());
    }
    setupSignalHandlers();
    loadIncidents();
    loadVehicles();
    loadAlerts();

    // Optional CLI login for automated verification (never bypasses AuthManager password check)
    bool authenticatedCli = false;
    for (int i = 1; i + 2 < argc; i++) {
        if (std::string(argv[i]) == "--login") {
            std::string err;
            authenticatedCli = AuthManager::instance().login(argv[i + 1], argv[i + 2], err);
            break;
        }
    }
    if (!authenticatedCli) {
        if (!showLoginDialog(nullptr)) {
            cleanupSignalManager();
            AuthManager::instance().close();
            EocDatabase::instance().close();
            return 0;
        }
    }

    IncidentThreadManager threadManager;
    std::string tmErr;
    threadManager.start(&tmErr);

    ExternalDataService externalService;
    externalService.loadCachedEventsFromDb();
    externalService.startAutoPolling(EnvConfig::instance().externalRefreshIntervalSec());

    QWidget window;
    window.setWindowTitle("Smart Disaster Response — AI-Powered Emergency Operations Platform");
    window.resize(1460, 880);

    QHBoxLayout* rootLayout = new QHBoxLayout(&window);
    rootLayout->setContentsMargins(0, 0, 0, 0);
    rootLayout->setSpacing(0);

    // ================= SIDEBAR (14 SECTIONS) =================
    QWidget* sidebar = new QWidget;
    sidebar->setFixedWidth(235);
    sidebar->setStyleSheet("background-color: #FFFFFF; border-right: 1px solid #E2E8F0;");
    QVBoxLayout* sideLayout = new QVBoxLayout(sidebar);
    sideLayout->setContentsMargins(14, 18, 14, 14);
    sideLayout->setSpacing(3);

    QLabel* logo = new QLabel("DISASTER EOC");
    logo->setStyleSheet("color: #2563EB; font-size: 18px; font-weight: 800; letter-spacing: 0.4px;");
    QLabel* subLogo = new QLabel("Emergency Operations Platform");
    subLogo->setStyleSheet("color: #64748B; font-size: 11px; margin-bottom: 10px;");

    QPushButton* nav0 = createNavButton("  1. Overview Dashboard");
    QPushButton* nav1 = createNavButton("  2. Incident Management");
    QPushButton* nav2 = createNavButton("  3. AI Intelligence Centre");
    QPushButton* nav3 = createNavButton("  4. Live Intelligence");
    QPushButton* nav4 = createNavButton("  5. Emergency Command Map");
    QPushButton* nav5 = createNavButton("  6. AI Emergency Copilot");
    QPushButton* nav6 = createNavButton("  7. Fleet & Dispatch");
    QPushButton* nav7 = createNavButton("  8. Multi-Agency Coordination");
    QPushButton* nav8 = createNavButton("  9. Analytics & Reports");
    QPushButton* nav9 = createNavButton(" 10. Notifications");
    QPushButton* nav10 = createNavButton(" 11. User & Role Management");
    QPushButton* nav11 = createNavButton(" 12. System Health & OS");
    QPushButton* nav12 = createNavButton(" 13. Settings");

    QPushButton* nav13 = createNavButton(" 14. Resources && Shelters");
    std::vector<QPushButton*> navButtons = {
        nav0, nav1, nav2, nav3, nav4, nav5, nav6, nav7, nav8, nav9, nav10, nav11, nav12, nav13
    };
    nav0->setChecked(true);

    sideLayout->addWidget(logo);
    sideLayout->addWidget(subLogo);
    for (auto* b : navButtons) sideLayout->addWidget(b);
    sideLayout->addStretch();

    QLabel* pidFooter = new QLabel(
        "PID: " + QString::number(::getpid()) + "\nFIFO: " DISASTER_FIFO_PATH
    );
    pidFooter->setStyleSheet("color: #64748B; font-size: 10px; padding-top: 6px;");
    sideLayout->addWidget(pidFooter);

    // ================= MAIN CONTENT =================
    QWidget* mainContainer = new QWidget;
    mainContainer->setStyleSheet("background-color: #F8FAFC;");
    QVBoxLayout* mainCol = new QVBoxLayout(mainContainer);
    mainCol->setContentsMargins(24, 18, 24, 18);
    mainCol->setSpacing(14);

    QHBoxLayout* topBar = new QHBoxLayout;
    QLabel* pageHeading = new QLabel("Overview Dashboard");
    pageHeading->setStyleSheet("color: #0F172A; font-size: 20px; font-weight: 700;");
    QLabel* operatorPill = new QLabel;
    operatorPill->setStyleSheet(
        "background-color: #EFF6FF; color: #1D4ED8; border: 1px solid #BFDBFE; font-size: 11px; font-weight: 600;"
        "padding: 6px 12px; border-radius: 12px;"
    );
    QLabel* notifPill = new QLabel("Unread: 0");
    notifPill->setStyleSheet(
        "background-color: #FEF3C7; color: #B45309; border: 1px solid #FDE68A; font-size: 11px; font-weight: 600;"
        "padding: 6px 12px; border-radius: 12px;"
    );
    QPushButton* demoDataBtn = createActionButton("Load Demo Data", "#4F46E5");
    QPushButton* emergencyModeBtn = createActionButton("Activate Coordinated Emergency Mode", "#DC2626");
    emergencyModeBtn->setCheckable(true);
    QPushButton* logoutBtn = createActionButton("Switch User", "#64748B");

    topBar->addWidget(pageHeading);
    topBar->addStretch();
    topBar->addWidget(demoDataBtn);
    topBar->addWidget(emergencyModeBtn);
    topBar->addWidget(notifPill);
    topBar->addWidget(operatorPill);
    topBar->addWidget(logoutBtn);
    mainCol->addLayout(topBar);

    QLabel* globalEmergencyBanner = new QLabel(
        "SYSTEM STATUS: NORMAL OPERATIONS — All modules (Incident, Fleet, Resource) running normally."
    );
    globalEmergencyBanner->setStyleSheet(
        "background-color: #ECFDF5; color: #065F46; border: 1px solid #A7F3D0;"
        "padding: 6px 12px; border-radius: 6px; font-weight: bold; font-size: 11px;"
    );
    mainCol->addWidget(globalEmergencyBanner);

    QStackedWidget* stack = new QStackedWidget;
    mainCol->addWidget(stack, 1);
    rootLayout->addWidget(sidebar);
    rootLayout->addWidget(mainContainer);

    // Helper permission & operator callbacks
    auto canPerform = [&](const std::string& perm) -> bool {
        AuthManager::instance().touchSession();
        return AuthManager::instance().hasPermission(perm);
    };
    auto currentOpName = [&]() -> std::string {
        return AuthManager::instance().currentUser().username;
    };
    auto getExtHazardStrings = [&]() -> std::vector<std::string> {
        return externalService.getActiveHazardSummaries();
    };
    auto getCopilotExtBriefs = [&]() -> std::vector<CopilotExternalAlertBrief> {
        std::vector<CopilotExternalAlertBrief> out;
        for (const auto& e : externalService.getEvents(true)) {
            out.push_back({e.source, e.category, e.title, e.location, e.severity, e.dataMode, e.fetchedAt});
        }
        return out;
    };

    // =========================================================================
    // PAGE 0: OVERVIEW DASHBOARD
    // =========================================================================
    QWidget* dashPage = new QWidget;
    QVBoxLayout* dashLay = new QVBoxLayout(dashPage);
    dashLay->setContentsMargins(0, 0, 0, 0);
    dashLay->setSpacing(12);

    QGridLayout* kpiGrid = new QGridLayout;
    kpiGrid->setSpacing(10);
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
    noticeBox->setStyleSheet("background-color: #EFF6FF; border: 1px solid #BFDBFE; border-radius: 8px; padding: 4px;");
    QVBoxLayout* noticeLay = new QVBoxLayout(noticeBox);
    QLabel* noticeText = new QLabel("Emergency Operations Centre ready.");
    noticeText->setWordWrap(true);
    noticeLay->addWidget(noticeText);
    dashLay->addWidget(noticeBox);
    stack->addWidget(dashPage);  // Index 0

    // =========================================================================
    // PAGE 1: INCIDENT MANAGEMENT + EMERGENCY ALERTS TAB
    // =========================================================================
    QWidget* incPage = new QWidget;
    QVBoxLayout* incLay = new QVBoxLayout(incPage);
    incLay->setContentsMargins(0, 0, 0, 0);
    incLay->setSpacing(10);

    QTabWidget* incTabs = new QTabWidget;
    incTabs->setStyleSheet(
        "QTabWidget::pane { border: 1px solid #263754; border-radius: 6px; background: #111A2E; }"
        "QTabBar::tab { background: #18243C; color: #94A3B8; padding: 8px 16px; border-top-left-radius: 6px; border-top-right-radius: 6px; }"
        "QTabBar::tab:selected { background: #0F766E; color: white; font-weight: bold; }"
    );

    QWidget* incTab = new QWidget;
    QVBoxLayout* incTabLay = new QVBoxLayout(incTab);

    QHBoxLayout* filterBar = new QHBoxLayout;
    QLineEdit* incSearch = new QLineEdit;
    incSearch->setPlaceholderText("Search ID, type, location, agency, or description...");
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
    incTabLay->addLayout(filterBar);

    QSplitter* incSplit = new QSplitter(Qt::Vertical);
    QTableWidget* incTable = new QTableWidget(0, 8);
    incTable->setHorizontalHeaderLabels(
        {"ID", "Type", "Location", "Priority", "Status", "Agency", "Registered At", "Burst (s)"}
    );
    styleTable(incTable);
    incTable->setSortingEnabled(true);
    incSplit->addWidget(incTable);

    QLabel* detailBody = new QLabel("Select an incident row above to inspect full details, coordinates, and AI summary.");
    detailBody->setWordWrap(true);
    detailBody->setStyleSheet("background-color: #18243C; border: 1px solid #263754; border-radius: 8px; padding: 10px;");
    incSplit->addWidget(detailBody);
    incSplit->setStretchFactor(0, 3);
    incSplit->setStretchFactor(1, 1);
    incTabLay->addWidget(incSplit);
    auto supplyBtn = createActionButton("Request supplies for selected incident", "#0F766E");
    incTabLay->addWidget(supplyBtn);
    incTabs->addTab(incTab, "Incident Queue & Triage");

    // Alerts Sub-tab (preserved)
    QWidget* alertTab = new QWidget;
    QVBoxLayout* alertTabLay = new QVBoxLayout(alertTab);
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
    alertTabLay->addLayout(alertActions);
    QTableWidget* alertTable = new QTableWidget(0, 8);
    alertTable->setHorizontalHeaderLabels({"Alert ID", "Incident ID", "Type", "Severity", "Location", "Status", "Date", "Description"});
    styleTable(alertTable);
    alertTabLay->addWidget(alertTable);
    incTabs->addTab(alertTab, "Emergency Alerts History");

    incLay->addWidget(incTabs);
    stack->addWidget(incPage);  // Index 1

    // Forward-declare panels so refreshAll can refresh all of them
    AiIntelligencePanel* aiPanel = nullptr;
    LiveIntelPanel* liveIntelPanel = nullptr;
    CommandMapPanel* mapPanel = nullptr;
    CopilotPanel* copilotPanel = nullptr;
    FleetPanel* fleetPanel = nullptr;
    ResourcePanel* resources = nullptr;
    CoordinationPanel* coordPanel = nullptr;
    NotificationsPanel* notifPanel = nullptr;
    AuthAdminPanel* authPanel = nullptr;

    // Declare widgets for Analytics (8), System Health (11), Settings (12)
    QLabel *anAvgWaitLbl, *anAvgRespLbl, *anDelayedLbl, *anFleetUtilLbl;
    QTableWidget* anBreakdownTable = nullptr;
    QLabel *simAvgWaitLbl, *simAvgTurnLbl, *simTotalDurLbl, *expBestLbl;
    ScheduleGanttWidget* ganttChart = nullptr;
    QTableWidget* schedStepsTable = nullptr;
    ExperimentComparisonChartWidget* expChart = nullptr;
    QLabel* expSummaryLbl = nullptr;

    QLabel *osParentPidLbl, *osStackLbl, *osQueueLbl, *osSemLbl;
    QLabel *osProcessedLbl, *osSigUsr1Lbl, *osSigIntLbl, *osDbHealthLbl;
    QTableWidget *workerTable = nullptr, *fifoTable = nullptr, *logTable = nullptr;
    QComboBox* logCategoryFilter = nullptr;

    QTableWidget* settingsProvidersTable = nullptr;

    // =========================================================================
    // SHARED REFRESH LOGIC
    // =========================================================================
    std::function<void()> refreshIncidentDetail;
    auto refreshAll = [&]() {
        if (resources) resources->refresh();
        supplyBtn->setEnabled(AuthManager::instance().hasPermission("request_supplies"));
        auto curUser = AuthManager::instance().currentUser();
        operatorPill->setText(
            QString("%1 (%2 @ %3)")
                .arg(QString::fromStdString(curUser.username),
                     QString::fromStdString(AuthManager::roleToString(curUser.role)),
                     QString::fromStdString(curUser.agencyId))
        );
        std::string agScope = (curUser.role == UserRole::SUPER_ADMIN ||
                               curUser.role == UserRole::EMERGENCY_COMMANDER ||
                               curUser.agencyId == "EOC_CENTRAL")
                                  ? "ALL"
                                  : curUser.agencyId;
        notifPill->setText(QString("Unread Alerts: %1").arg(NotificationCenter::instance().unreadCount(agScope)));

        auto allInc = getIncidentsSnapshot();
        // Enforce agency scoping for AGENCY_OPERATOR
        std::vector<Incident> incidents;
        for (const auto& inc : allInc) {
            auto shared = AgencyCoordinator::instance().getSharedAgencyIds(inc.id);
            if (AuthManager::instance().canAccessAgencyRecord(inc.agencyId, shared)) {
                incidents.push_back(inc);
            }
        }

        const Vehicle* vehicles = getVehicles();
        int totalVehicles = getVehicleCount();

        int totalInc = static_cast<int>(incidents.size());
        int activeInc = 0, criticalInc = 0, pendingInc = 0, resolvedInc = 0, delayedCount = 0;
        double waitSum = 0.0;
        int waitCount = 0;
        long long nowEp = static_cast<long long>(std::time(nullptr));

        std::map<std::string, int> byType, bySev;
        for (const auto& inc : incidents) {
            byType[inc.type]++;
            bySev[getPriorityName(inc.priority)]++;
            if (inc.status != RESOLVED) activeInc++;
            if (inc.status == PENDING) {
                pendingInc++;
                if (inc.registrationEpoch > 0 && (nowEp - inc.registrationEpoch) > 600) delayedCount++;
            }
            if (inc.status == RESOLVED) resolvedInc++;
            if (inc.priority == CRITICAL && inc.status != RESOLVED) criticalInc++;
            if (inc.waitingTimeSec > 0.0) { waitSum += inc.waitingTimeSec; waitCount++; }
        }

        int availVeh = 0, assignedVeh = 0;
        for (int i = 0; i < totalVehicles; i++) {
            if (vehicles[i].status == AVAILABLE) availVeh++;
            else assignedVeh++;
        }

        int pendingDispatches = fleetPanel ? fleetPanel->dispatchManager().getStatistics().pendingRequests : 0;
        double avgRespMin = fleetPanel ? fleetPanel->dispatchManager().getStatistics().averageResponseTimeMin : 0.0;

        kpiTotal->setText(QString::number(totalInc));
        kpiActive->setText(QString::number(activeInc));
        kpiCritical->setText(QString::number(criticalInc));
        kpiPending->setText(QString::number(pendingInc));
        kpiResolved->setText(QString::number(resolvedInc));
        kpiAvailVeh->setText(QString::number(availVeh));
        kpiAssignedVeh->setText(QString::number(assignedVeh));
        kpiPendingDispatch->setText(QString::number(pendingDispatches));

        noticeText->setText(
            QString("Permitted Scope: %1 active (%2 critical), %3 vehicle(s) available, %4 pending dispatch(es), %5 delayed >10m.")
                .arg(activeInc).arg(criticalInc).arg(availVeh).arg(pendingDispatches).arg(delayedCount)
        );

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

        // Incident Management table
        incTable->setSortingEnabled(false);
        QString q = incSearch->text().trimmed().toLower();
        QString pf = incPrioFilter->currentText();
        QString sf = incStatusFilter->currentText();
        std::vector<Incident> filtered;
        for (const auto& inc : incidents) {
            if (pf != "All Priorities" && QString::fromStdString(getPriorityName(inc.priority)) != pf) continue;
            if (sf != "All Statuses" && QString::fromStdString(getStatusName(inc.status)) != sf) continue;
            if (!q.isEmpty()) {
                QString hay = QString::fromStdString(std::to_string(inc.id) + " " + inc.type + " " +
                                                 inc.location + " " + inc.agencyId + " " + inc.description).toLower();
                if (!hay.contains(q)) continue;
            }
            filtered.push_back(inc);
        }
        incTable->setRowCount(static_cast<int>(filtered.size()));
        for (int i = 0; i < static_cast<int>(filtered.size()); i++) {
            const auto& inc = filtered[i];
            auto* idIt = new QTableWidgetItem;
            idIt->setData(Qt::DisplayRole, inc.id);
            incTable->setItem(i, 0, idIt);
            incTable->setItem(i, 1, new QTableWidgetItem(QString::fromStdString(inc.type)));
            incTable->setItem(i, 2, new QTableWidgetItem(QString::fromStdString(inc.location)));
            auto* pIt = new QTableWidgetItem(QString::fromStdString(getPriorityName(inc.priority)));
            pIt->setForeground(colorForPriorityName(inc.priority));
            incTable->setItem(i, 3, pIt);
            auto* sIt = new QTableWidgetItem(QString::fromStdString(getStatusName(inc.status)));
            sIt->setForeground(colorForStatusName(inc.status));
            incTable->setItem(i, 4, sIt);
            incTable->setItem(i, 5, new QTableWidgetItem(QString::fromStdString(inc.agencyId)));
            incTable->setItem(i, 6, new QTableWidgetItem(QString::fromStdString(inc.registrationTime)));
            incTable->setItem(i, 7, new QTableWidgetItem(QString::number(inc.estimatedBurstSec)));
        }
        incTable->setSortingEnabled(true);

        if (refreshIncidentDetail) refreshIncidentDetail();

        // Alerts Table
        QString af = alertFilter->currentText();
        std::vector<Alert> visAlerts;
        for (const auto& a : gAlerts) {
            if (af == "Active Only" && a.status != "Active") continue;
            if (af == "Acknowledged" && a.status != "Acknowledged") continue;
            if (af == "Resolved" && a.status != "Resolved") continue;
            visAlerts.push_back(a);
        }
        alertTable->setRowCount(static_cast<int>(visAlerts.size()));
        for (int i = 0; i < static_cast<int>(visAlerts.size()); i++) {
            const auto& a = visAlerts[i];
            alertTable->setItem(i, 0, new QTableWidgetItem(QString::number(a.id)));
            alertTable->setItem(i, 1, new QTableWidgetItem(a.incidentId == 0 ? "Manual" : QString::number(a.incidentId)));
            alertTable->setItem(i, 2, new QTableWidgetItem(a.type));
            alertTable->setItem(i, 3, new QTableWidgetItem(a.severity));
            alertTable->setItem(i, 4, new QTableWidgetItem(a.location));
            alertTable->setItem(i, 5, new QTableWidgetItem(a.status));
            alertTable->setItem(i, 6, new QTableWidgetItem(a.date));
            alertTable->setItem(i, 7, new QTableWidgetItem(a.description));
        }

        // Analytics KPIs & breakdown
        if (anAvgWaitLbl) {
            anAvgWaitLbl->setText(waitCount > 0 ? QString::number(waitSum / waitCount, 'f', 1) + " s" : "0.0 s");
            anAvgRespLbl->setText(QString::number(avgRespMin, 'f', 1) + " m");
            anDelayedLbl->setText(QString::number(delayedCount));
            double util = totalVehicles > 0 ? (static_cast<double>(assignedVeh) * 100.0 / totalVehicles) : 0.0;
            anFleetUtilLbl->setText(QString::number(util, 'f', 0) + "%");
        }
        if (anBreakdownTable) {
            anBreakdownTable->setRowCount(static_cast<int>(byType.size() + bySev.size()));
            int row = 0;
            for (const auto& kv : bySev) {
                anBreakdownTable->setItem(row, 0, new QTableWidgetItem("Severity"));
                anBreakdownTable->setItem(row, 1, new QTableWidgetItem(QString::fromStdString(kv.first)));
                anBreakdownTable->setItem(row, 2, new QTableWidgetItem(QString::number(kv.second)));
                row++;
            }
            for (const auto& kv : byType) {
                anBreakdownTable->setItem(row, 0, new QTableWidgetItem("Incident Type"));
                anBreakdownTable->setItem(row, 1, new QTableWidgetItem(QString::fromStdString(kv.first)));
                anBreakdownTable->setItem(row, 2, new QTableWidgetItem(QString::number(kv.second)));
                row++;
            }
        }

        // OS & System Health Telemetry
        auto tel = threadManager.getTelemetry();
        if (osParentPidLbl) {
            osParentPidLbl->setText(QString::number(::getpid()));
            osStackLbl->setText(QString::number(tel.intakeStackSizeBytes / 1024) + " KB");
            osQueueLbl->setText(QString("%1 / %2").arg(tel.currentQueueSize).arg(tel.queueCapacity));
            osSemLbl->setText(QString("%1 / %2").arg(tel.emptySlotsCount).arg(tel.filledSlotsCount));
            osProcessedLbl->setText(QString::number(tel.processedTotal));
            osSigUsr1Lbl->setText(QString::number(getSigusr1Count()));
            osSigIntLbl->setText(QString::number(getSigintCount()));
            osDbHealthLbl->setText(EocDatabase::instance().isOpen() ? "SQLite ONLINE" : "OFFLINE");
        }
        if (workerTable) {
            auto ph = getWorkerProcessHistory();
            workerTable->setRowCount(static_cast<int>(ph.size()));
            for (int i = 0; i < static_cast<int>(ph.size()); i++) {
                const auto& r = ph[ph.size() - 1 - i];
                workerTable->setItem(i, 0, new QTableWidgetItem(QString::fromStdString(r.timestamp)));
                workerTable->setItem(i, 1, new QTableWidgetItem(QString::number(r.incidentId)));
                workerTable->setItem(i, 2, new QTableWidgetItem(QString::number(r.parentPid)));
                workerTable->setItem(i, 3, new QTableWidgetItem(QString::number(r.childPid)));
                workerTable->setItem(i, 4, new QTableWidgetItem(QString::number(r.exitCode)));
                workerTable->setItem(i, 5, new QTableWidgetItem(QString::number(r.durationMs)));
                workerTable->setItem(i, 6, new QTableWidgetItem(QString::fromStdString(r.success ? r.workerOutput : r.errorMessage)));
            }
        }
        if (fifoTable) {
            auto fh = getFifoSendHistory();
            fifoTable->setRowCount(static_cast<int>(fh.size()));
            for (int i = 0; i < static_cast<int>(fh.size()); i++) {
                const auto& f = fh[fh.size() - 1 - i];
                fifoTable->setItem(i, 0, new QTableWidgetItem(QString::fromStdString(f.timestamp)));
                fifoTable->setItem(i, 1, new QTableWidgetItem(QString::fromStdString(f.fifoPath)));
                fifoTable->setItem(i, 2, new QTableWidgetItem(f.success ? "SENT" : "ERROR"));
                fifoTable->setItem(i, 3, new QTableWidgetItem(QString::fromStdString(f.success ? f.payload : f.errorMessage)));
            }
        }
        if (logTable && logCategoryFilter) {
            auto events = EventLogger::instance().getEvents(200);
            QString catF = logCategoryFilter->currentText();
            std::vector<SystemEvent> filtEv;
            for (auto it = events.rbegin(); it != events.rend(); ++it) {
                if (catF != "ALL" && QString::fromStdString(it->category) != catF) continue;
                filtEv.push_back(*it);
            }
            logTable->setRowCount(static_cast<int>(filtEv.size()));
            for (int i = 0; i < static_cast<int>(filtEv.size()); i++) {
                const auto& ev = filtEv[i];
                logTable->setItem(i, 0, new QTableWidgetItem(QString::number(ev.sequenceId)));
                logTable->setItem(i, 1, new QTableWidgetItem(QString::fromStdString(ev.timestamp)));
                logTable->setItem(i, 2, new QTableWidgetItem(QString::fromStdString(ev.category)));
                logTable->setItem(i, 3, new QTableWidgetItem(QString::fromStdString(ev.level)));
                logTable->setItem(i, 4, new QTableWidgetItem(QString::fromStdString(ev.message)));
            }
        }

        if (settingsProvidersTable) {
            auto provs = EnvConfig::instance().getProviderStatuses();
            settingsProvidersTable->setRowCount(static_cast<int>(provs.size()));
            for (int i = 0; i < static_cast<int>(provs.size()); i++) {
                const auto& p = provs[i];
                settingsProvidersTable->setItem(i, 0, new QTableWidgetItem(QString::fromStdString(p.providerName)));
                settingsProvidersTable->setItem(i, 1, new QTableWidgetItem(QString::fromStdString(p.category)));
                settingsProvidersTable->setItem(i, 2, new QTableWidgetItem(p.requiresKey ? QString::fromStdString(p.envVarName) : "Public (No Key)"));
                auto* cfgIt = new QTableWidgetItem(p.configured ? "CONFIGURED / READY" : "NOT CONFIGURED");
                cfgIt->setForeground(p.configured ? QColor("#10B981") : QColor("#F59E0B"));
                settingsProvidersTable->setItem(i, 3, cfgIt);
                settingsProvidersTable->setItem(i, 4, new QTableWidgetItem(QString::fromStdString(p.notes)));
            }
        }

        if (aiPanel) aiPanel->refresh();
        if (liveIntelPanel) liveIntelPanel->refresh();
        if (mapPanel) mapPanel->refresh();
        if (copilotPanel) copilotPanel->refreshContextIncidents();
        if (fleetPanel) fleetPanel->refresh();
        if (coordPanel) coordPanel->refresh();
        if (notifPanel) notifPanel->refresh();
        if (authPanel) authPanel->refresh();
    };

    // =========================================================================
    // PAGES 2..7 (Modular Panels)
    // =========================================================================
    aiPanel = new AiIntelligencePanel(refreshAll, canPerform, currentOpName, getExtHazardStrings);
    stack->addWidget(aiPanel);  // Index 2

    liveIntelPanel = new LiveIntelPanel(&externalService, refreshAll, canPerform);
    stack->addWidget(liveIntelPanel);  // Index 3

    mapPanel = new CommandMapPanel(&externalService);
    stack->addWidget(mapPanel);  // Index 4

    copilotPanel = new CopilotPanel(refreshAll, getCopilotExtBriefs);
    stack->addWidget(copilotPanel);  // Index 5

    fleetPanel = new FleetPanel(refreshAll);
    stack->addWidget(fleetPanel);  // Index 6

    coordPanel = new CoordinationPanel(refreshAll);
    stack->addWidget(coordPanel);  // Index 7

    // =========================================================================
    // PAGE 8: ANALYTICS & REPORTS (Scheduling Lab + Operational Analytics)
    // =========================================================================
    QWidget* analyticsPage = new QWidget;
    QVBoxLayout* anLay = new QVBoxLayout(analyticsPage);
    anLay->setContentsMargins(0, 0, 0, 0);
    QTabWidget* anTabs = new QTabWidget;
    anTabs->setStyleSheet(incTabs->styleSheet());

    QWidget* schedTab = new QWidget;
    QVBoxLayout* schedLay = new QVBoxLayout(schedTab);
    QHBoxLayout* schedCtrl = new QHBoxLayout;
    QComboBox* algCombo = new QComboBox;
    algCombo->addItems({"FCFS", "Priority Scheduling", "Round Robin", "Shortest Job First (SJF)"});
    QSpinBox* quantumSpin = new QSpinBox;
    quantumSpin->setRange(1, 20); quantumSpin->setValue(4); quantumSpin->setPrefix("Quantum: ");
    QComboBox* dataSourceCombo = new QComboBox;
    dataSourceCombo->addItems({"Current Live Incidents", "Benchmark Sample (12 Incidents)"});
    QPushButton* runSimBtn = createActionButton("Run Schedule Simulation", "#2563EB");
    QPushButton* runExpBtn = createActionButton("Run X-vs-Y Performance Experiment", "#0D9488");
    schedCtrl->addWidget(algCombo); schedCtrl->addWidget(quantumSpin); schedCtrl->addWidget(dataSourceCombo);
    schedCtrl->addWidget(runSimBtn); schedCtrl->addWidget(runExpBtn);
    schedLay->addLayout(schedCtrl);

    QHBoxLayout* schedMetrics = new QHBoxLayout;
    schedMetrics->addWidget(createKpiCard("AVG WAITING (s)", "#38BDF8", simAvgWaitLbl));
    schedMetrics->addWidget(createKpiCard("AVG TURNAROUND (s)", "#A855F7", simAvgTurnLbl));
    schedMetrics->addWidget(createKpiCard("MAKESPAN (s)", "#F59E0B", simTotalDurLbl));
    schedMetrics->addWidget(createKpiCard("BEST ALGORITHM (X vs Y)", "#10B981", expBestLbl));
    schedLay->addLayout(schedMetrics);

    ganttChart = new ScheduleGanttWidget;
    schedLay->addWidget(ganttChart);
    QSplitter* schedBottomSplit = new QSplitter(Qt::Horizontal);
    schedStepsTable = new QTableWidget(0, 7);
    schedStepsTable->setHorizontalHeaderLabels({"ID", "Type", "Priority", "Burst", "Start-End", "Wait (s)", "Reason"});
    styleTable(schedStepsTable);
    schedBottomSplit->addWidget(schedStepsTable);
    QWidget* expRight = new QWidget;
    QVBoxLayout* expRightLay = new QVBoxLayout(expRight);
    expRightLay->setContentsMargins(0, 0, 0, 0);
    expChart = new ExperimentComparisonChartWidget;
    expSummaryLbl = new QLabel("Run X-vs-Y experiment to compare FCFS, Priority, Round Robin, and SJF.");
    expSummaryLbl->setWordWrap(true);
    expRightLay->addWidget(expChart, 1);
    expRightLay->addWidget(expSummaryLbl);
    schedBottomSplit->addWidget(expRight);
    schedLay->addWidget(schedBottomSplit, 1);
    anTabs->addTab(schedTab, "CPU & Incident Scheduling Benchmarks");

    QWidget* repTab = new QWidget;
    QVBoxLayout* repLay = new QVBoxLayout(repTab);
    QHBoxLayout* repCards = new QHBoxLayout;
    repCards->addWidget(createKpiCard("AVG INCIDENT WAIT", "#38BDF8", anAvgWaitLbl));
    repCards->addWidget(createKpiCard("AVG FLEET RESPONSE", "#A855F7", anAvgRespLbl));
    repCards->addWidget(createKpiCard("DELAYED (>10 min)", "#EF4444", anDelayedLbl));
    repCards->addWidget(createKpiCard("FLEET UTILISATION", "#10B981", anFleetUtilLbl));
    repLay->addLayout(repCards);
    anBreakdownTable = new QTableWidget(0, 3);
    anBreakdownTable->setHorizontalHeaderLabels({"Dimension", "Category", "Actual Record Count"});
    styleTable(anBreakdownTable);
    repLay->addWidget(anBreakdownTable, 1);
    anTabs->addTab(repTab, "Operational Analytics");

    anLay->addWidget(anTabs);
    stack->addWidget(analyticsPage);  // Index 8

    // =========================================================================
    // PAGE 9: NOTIFICATIONS, PAGE 10: USER & ROLE MANAGEMENT
    // =========================================================================
    notifPanel = new NotificationsPanel(refreshAll);
    stack->addWidget(notifPanel);  // Index 9

    authPanel = new AuthAdminPanel(refreshAll);
    stack->addWidget(authPanel);  // Index 10

    // =========================================================================
    // PAGE 11: SYSTEM HEALTH & OS PROCESS/IPC/THREAD MONITOR
    // =========================================================================
    QWidget* healthPage = new QWidget;
    QVBoxLayout* procLay = new QVBoxLayout(healthPage);
    procLay->setContentsMargins(0, 0, 0, 0);
    procLay->setSpacing(10);

    QGridLayout* osCards = new QGridLayout;
    osCards->addWidget(createKpiCard("PARENT PID", "#38BDB0", osParentPidLbl), 0, 0);
    osCards->addWidget(createKpiCard("INTAKE STACK SIZE", "#A855F7", osStackLbl), 0, 1);
    osCards->addWidget(createKpiCard("SHARED QUEUE (cap 12)", "#38BDF8", osQueueLbl), 0, 2);
    osCards->addWidget(createKpiCard("SEMAPHORES (empty/filled)", "#F59E0B", osSemLbl), 0, 3);
    osCards->addWidget(createKpiCard("THREADS PROCESSED", "#10B981", osProcessedLbl), 1, 0);
    osCards->addWidget(createKpiCard("SIGUSR1 DELIVERED", "#EF4444", osSigUsr1Lbl), 1, 1);
    osCards->addWidget(createKpiCard("SIGINT DELIVERED", "#F97316", osSigIntLbl), 1, 2);
    osCards->addWidget(createKpiCard("DATABASE STATUS", "#10B981", osDbHealthLbl), 1, 3);
    procLay->addLayout(osCards);

    QHBoxLayout* osActions = new QHBoxLayout;
    QPushButton* osRunWorkerBtn = createActionButton("Fork/Exec Worker (Latest Pending)", "#0284C7");
    QPushButton* osBatchThreadBtn = createActionButton("Stress-Test Threads", "#7C3AED");
    QPushButton* osSigUsr1Btn = createActionButton("Send SIGUSR1 Alert", "#DC2626");
    QPushButton* osSendFifoBtn = createActionButton("Send Latest via Named FIFO", "#D97706");
    logCategoryFilter = new QComboBox;
    logCategoryFilter->addItems({"ALL", "INCIDENT", "AI", "INTEL", "SCHEDULER", "PROCESS", "IPC", "SIGNAL", "THREAD", "SYNC", "DATABASE", "ERROR"});
    osActions->addWidget(osRunWorkerBtn); osActions->addWidget(osBatchThreadBtn);
    osActions->addWidget(osSigUsr1Btn); osActions->addWidget(osSendFifoBtn);
    osActions->addStretch();
    osActions->addWidget(new QLabel("Log Filter:"));
    osActions->addWidget(logCategoryFilter);
    procLay->addLayout(osActions);

    QSplitter* osTablesSplit = new QSplitter(Qt::Vertical);
    workerTable = new QTableWidget(0, 7);
    workerTable->setHorizontalHeaderLabels({"Time", "Incident", "PPID", "Child PID", "Exit", "ms", "Pipe Payload / Error"});
    styleTable(workerTable);
    osTablesSplit->addWidget(workerTable);

    fifoTable = new QTableWidget(0, 4);
    fifoTable->setHorizontalHeaderLabels({"Time", "FIFO Path", "Result", "Payload / Error"});
    styleTable(fifoTable);
    osTablesSplit->addWidget(fifoTable);

    logTable = new QTableWidget(0, 5);
    logTable->setHorizontalHeaderLabels({"Seq", "Time", "Category", "Level", "Event Details"});
    styleTable(logTable);
    osTablesSplit->addWidget(logTable);
    procLay->addWidget(osTablesSplit, 1);
    stack->addWidget(healthPage);  // Index 11

    // =========================================================================
    // PAGE 12: SETTINGS & API INTEGRATIONS CONFIGURATION
    // =========================================================================
    QWidget* settingsPage = new QWidget;
    QVBoxLayout* setLay = new QVBoxLayout(settingsPage);
    setLay->setContentsMargins(0, 0, 0, 0);
    setLay->setSpacing(10);
    QLabel* setInfo = new QLabel(
        "API keys are loaded strictly from environment variables or an untracked local .env file (never hardcoded in source).\n"
        "Unconfigured credentialed providers remain clearly marked NOT CONFIGURED."
    );
    setInfo->setWordWrap(true);
    setInfo->setStyleSheet("background-color: #18243C; padding: 10px; border-radius: 8px; color: #CBD5E1;");
    setLay->addWidget(setInfo);

    settingsProvidersTable = new QTableWidget(0, 5);
    settingsProvidersTable->setHorizontalHeaderLabels({"Provider", "Category", "Env Variable", "Status", "Notes"});
    styleTable(settingsProvidersTable);
    setLay->addWidget(settingsProvidersTable, 1);
    stack->addWidget(settingsPage);  // Index 12
    resources = new ResourcePanel(fleetPanel->dispatchManager(), refreshAll);
    stack->addWidget(resources);  // Index 13

    // =========================================================================
    // NAVIGATION & CONNECTIONS
    // =========================================================================
    for (size_t idx = 0; idx < navButtons.size(); idx++) {
        QPushButton* btn = navButtons[idx];
        QObject::connect(btn, &QPushButton::clicked, [&, idx, btn]() {
            if (idx == 8 && !canPerform("view_analytics")) {
                QMessageBox::warning(&window, "Access Restricted", "VIEWER role does not have analytics/reporting permission.");
                nav0->setChecked(true);
                btn->setChecked(false);
                return;
            }
            for (auto* b : navButtons) b->setChecked(b == btn);
            pageHeading->setText(idx == 13 ? "Resource & Shelter Management" : btn->text().trimmed());
            stack->setCurrentIndex(static_cast<int>(idx));
            refreshAll();
        });
    }

    QObject::connect(logoutBtn, &QPushButton::clicked, [&]() {
        AuthManager::instance().logout();
        if (!showLoginDialog(&window)) {
            app.quit();
            return;
        }
        refreshAll();
    });

    auto getSelectedIdFromTable = [&](QTableWidget* tbl) -> int {
        int r = tbl->currentRow();
        if (r < 0 || !tbl->item(r, 0)) return -1;
        return tbl->item(r, 0)->text().toInt();
    };

    // WORKFLOW A: Register Incident -> Validate -> Save -> AI Analysis -> Notification -> Map/Dashboard
    auto openAddIncidentDialog = [&]() {
        if (!canPerform("create_incident")) {
            QMessageBox::warning(&window, "Permission Denied",
                                 "Only INCIDENT_MANAGER, EMERGENCY_COMMANDER, or SUPER_ADMIN can register incidents.");
            return;
        }
        QDialog dlg(&window);
        dlg.setWindowTitle("Register Emergency Incident (Workflow A)");
        dlg.resize(470, 440);
        QVBoxLayout* lay = new QVBoxLayout(&dlg);
        QFormLayout* form = new QFormLayout;

        QComboBox* typeInput = new QComboBox;
        typeInput->setEditable(true);
        typeInput->addItems({"Fire", "Medical Emergency", "Earthquake", "Flood", "Traffic Accident", "Landslide", "Other"});
        QLineEdit* locInput = new QLineEdit;
        QTextEdit* descInput = new QTextEdit;
        descInput->setMaximumHeight(95);
        QComboBox* prioInput = new QComboBox;
        prioInput->addItems({"Critical", "High", "Medium", "Low"});
        QDoubleSpinBox* latIn = new QDoubleSpinBox; latIn->setRange(-90.0, 90.0); latIn->setDecimals(5); latIn->setValue(0.0);
        QDoubleSpinBox* lonIn = new QDoubleSpinBox; lonIn->setRange(-180.0, 180.0); lonIn->setDecimals(5); lonIn->setValue(0.0);
        QCheckBox* useCoord = new QCheckBox("Attach explicit GPS coordinates");
        QSpinBox* burstInput = new QSpinBox; burstInput->setRange(1, 60); burstInput->setValue(8); burstInput->setSuffix(" s");

        form->addRow("Incident Type:", typeInput);
        form->addRow("Location:", locInput);
        form->addRow("Description:", descInput);
        form->addRow("Manual Priority:", prioInput);
        form->addRow(useCoord);
        form->addRow("Latitude / Longitude:", [&]() {
            QWidget* w = new QWidget;
            QHBoxLayout* h = new QHBoxLayout(w); h->setContentsMargins(0,0,0,0);
            h->addWidget(latIn); h->addWidget(lonIn);
            return w;
        }());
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
            item.agencyId = AuthManager::instance().currentUser().agencyId;
            item.hasCoordinates = useCoord->isChecked();
            item.latitude = latIn->value();
            item.longitude = lonIn->value();

            if (!item.hasCoordinates) {
                GeoLookupResult geo;
                if (externalService.lookupLocalVerifiedCity(item.location, geo)) {
                    item.latitude = geo.latitude;
                    item.longitude = geo.longitude;
                    item.hasCoordinates = true;
                }
            }

            int newId = 0;
            bool sigSent = false;
            std::string err;
            if (!registerIncidentWithAlerts(item, &newId, &sigSent, &err)) {
                QMessageBox::warning(&dlg, "Validation Error", QString::fromStdString(err));
                return;
            }

            Incident saved;
            getIncidentById(newId, saved);
            auto ai = IncidentIntelligenceEngine::instance().analyzeIncident(
                saved, getVehiclesSnapshot(), externalService.getActiveHazardSummaries()
            );
            IncidentIntelligenceEngine::instance().saveAssessment(ai);

            NotificationCenter::instance().pushNotification(
                "inc_reg_" + std::to_string(newId),
                getPriorityName(saved.priority),
                "INCIDENT",
                "New " + getPriorityName(saved.priority) + " Incident #" + std::to_string(newId) + " (" + saved.type + ")",
                "Location: " + saved.location + " | AI Suggested: " + getPriorityName(ai.recommendedSeverity) +
                    " (" + std::to_string(static_cast<int>(ai.confidence * 100)) + "% conf)",
                "ALL",
                newId
            );

            AuthManager::instance().recordAudit("CREATE_INCIDENT", "incident:" + std::to_string(newId),
                                                "", saved.type + "@" + saved.location, "SUCCESS");

            if (item.priority == CRITICAL || item.priority == HIGH) {
                int newAlertId = 1;
                for (const auto& a : gAlerts) { if (a.id >= newAlertId) newAlertId = a.id + 1; }
                gAlerts.push_back({
                    newAlertId, newId, QString::fromStdString(item.type),
                    QString::fromStdString(getPriorityName(item.priority)),
                    QString::fromStdString(item.location), QString::fromStdString(item.description),
                    "Active", QDateTime::currentDateTime().toString("dd-MM-yyyy hh:mm AP")
                });
                saveAlerts();
            }

            refreshAll();
            aiPanel->selectIncident(newId);
            QMessageBox::information(
                &dlg, "Incident Registered & AI Assessed",
                QString("Incident #%1 registered.\n\nAI Engine Assessment:\n- Recommended Severity: %2 (%3% confidence)\n- %4\n\nManual severity was preserved; review in AI Intelligence Centre.")
                    .arg(newId)
                    .arg(QString::fromStdString(getPriorityName(ai.recommendedSeverity)))
                    .arg(static_cast<int>(ai.confidence * 100))
                    .arg(QString::fromStdString(ai.whatDetected))
            );
            dlg.accept();
        });
        dlg.exec();
    };

    QObject::connect(qAddInc, &QPushButton::clicked, openAddIncidentDialog);
    QObject::connect(incAddBtn, &QPushButton::clicked, openAddIncidentDialog);

    QObject::connect(qFcfs, &QPushButton::clicked, [&]() {
        if (!canPerform("update_incident")) {
            QMessageBox::warning(&window, "Permission Denied", "Role lacks permission to schedule incidents.");
            return;
        }
        Incident chosen; std::string reason;
        if (processNextFCFS(chosen, &reason)) {
            refreshAll();
            QMessageBox::information(&window, "FCFS Scheduling", QString::fromStdString(reason));
        } else {
            QMessageBox::information(&window, "FCFS Scheduling", "No pending incidents available.");
        }
    });

    QObject::connect(qPrio, &QPushButton::clicked, [&]() {
        if (!canPerform("update_incident")) {
            QMessageBox::warning(&window, "Permission Denied", "Role lacks permission to schedule incidents.");
            return;
        }
        Incident chosen; std::string reason;
        if (processNextPriority(chosen, &reason)) {
            refreshAll();
            QMessageBox::information(&window, "Priority Scheduling", QString::fromStdString(reason));
        } else {
            QMessageBox::information(&window, "Priority Scheduling", "No pending incidents available.");
        }
    });

    QObject::connect(qWorker, &QPushButton::clicked, [&]() {
        int id = getSelectedIdFromTable(dashTable);
        if (id <= 0) { QMessageBox::warning(&window, "No Selection", "Select an incident row first."); return; }
        Incident inc;
        if (!getIncidentById(id, inc)) return;
        auto res = runIncidentWorkerDetailed(inc);
        refreshAll();
        if (res.success) {
            QMessageBox::information(&window, "Worker Process Completed",
                                     QString("PPID: %1 | Child PID: %2 | Exit: %3 | %4 ms\n%5")
                                         .arg(res.parentPid).arg(res.childPid).arg(res.exitCode)
                                         .arg(res.durationMs).arg(QString::fromStdString(res.workerOutput)));
        } else {
            QMessageBox::warning(&window, "Worker Process Error", QString::fromStdString(res.errorMessage));
        }
    });

    QObject::connect(qFifo, &QPushButton::clicked, [&]() {
        if (!canPerform("dispatch_vehicle") && !canPerform("update_incident")) {
            QMessageBox::warning(&window, "Permission Denied", "Role lacks permission to send FIFO dispatch requests.");
            return;
        }
        int id = getSelectedIdFromTable(dashTable);
        if (id <= 0) { QMessageBox::warning(&window, "No Selection", "Select an incident row first."); return; }
        Incident inc;
        if (!getIncidentById(id, inc)) return;
        auto res = sendIncidentToFleetDetailed(inc, DISASTER_FIFO_PATH);
        refreshAll();
        if (res.success) {
            QMessageBox::information(&window, "Named FIFO Sent",
                                     QString("Sent over %1:\n%2").arg(QString::fromStdString(res.fifoPath),
                                                                      QString::fromStdString(res.payload)));
        } else {
            QMessageBox::warning(&window, "Named FIFO Offline",
                                 QString::fromStdString(res.errorMessage) + "\n\nTip: Enable 'Start FIFO Receiver' in Fleet & Dispatch.");
        }
    });

    auto completeById = [&](int id) {
        if (!canPerform("complete_incident")) {
            QMessageBox::warning(&window, "Permission Denied", "Role lacks permission to complete incidents.");
            return;
        }
        if (id <= 0) { QMessageBox::warning(&window, "No Selection", "Select an incident row first."); return; }
        std::string err;
        if (completeIncidentById(id, &err)) {
            AuthManager::instance().recordAudit("COMPLETE_INCIDENT", "incident:" + std::to_string(id),
                                                "In Progress", "Resolved", "SUCCESS");
            refreshAll();
            QMessageBox::information(&window, "Incident Resolved", QString("Incident #%1 resolved.").arg(id));
        } else {
            QMessageBox::warning(&window, "Cannot Complete", QString::fromStdString(err));
        }
    };
    QObject::connect(qComplete, &QPushButton::clicked, [&]() { completeById(getSelectedIdFromTable(dashTable)); });
    QObject::connect(incResolveBtn, &QPushButton::clicked, [&]() { completeById(getSelectedIdFromTable(incTable)); });

    QObject::connect(incStartBtn, &QPushButton::clicked, [&]() {
        if (!canPerform("update_incident")) {
            QMessageBox::warning(&window, "Permission Denied", "Role lacks permission to start incidents.");
            return;
        }
        int id = getSelectedIdFromTable(incTable);
        if (id > 0 && updateIncidentStatusById(id, IN_PROGRESS)) refreshAll();
    });

    QObject::connect(incEnqueueBtn, &QPushButton::clicked, [&]() {
        int id = getSelectedIdFromTable(incTable);
        if (id <= 0) return;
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
    QObject::connect(supplyBtn, &QPushButton::clicked, [&]() {
        int id = getSelectedIdFromTable(incTable);
        if (id <= 0) {
            QMessageBox::information(&window, "Supplies", "Select an open incident first.");
            return;
        }
        nav13->click();
        resources->request(id);
    });
    refreshIncidentDetail = [&]() {
        int id = getSelectedIdFromTable(incTable);
        Incident inc;
        if (id > 0 && getIncidentById(id, inc)) {
            detailBody->setText(
                QString("<b>Incident #%1 — %2</b> (%3) | Agency: %4<br><b>Location:</b> %5%6<br><b>Description:</b> %7")
                    .arg(inc.id)
                    .arg(QString::fromStdString(inc.type), QString::fromStdString(getPriorityName(inc.priority)),
                         QString::fromStdString(inc.agencyId), QString::fromStdString(inc.location))
                    .arg(inc.hasCoordinates ? QString(" (%1, %2)").arg(inc.latitude, 0, 'f', 4).arg(inc.longitude, 0, 'f', 4) : "")
                    .arg(QString::fromStdString(inc.description))
                + "<br>" + resources->summary(id).toHtmlEscaped().replace("\n", "<br>")
            );
        } else {
            detailBody->setText("Select an incident to inspect its details and supply requests.");
        }
    };
    QObject::connect(incTable, &QTableWidget::itemSelectionChanged, refreshIncidentDetail);

    // Alerts tab actions
    QObject::connect(alertFilter, &QComboBox::currentTextChanged, [&](const QString&) { refreshAll(); });
    QObject::connect(createAlertBtn, &QPushButton::clicked, [&]() {
        if (!canPerform("create_incident")) {
            QMessageBox::warning(&window, "Permission Denied", "Role lacks permission to create alerts.");
            return;
        }
        QDialog dlg(&window);
        dlg.setWindowTitle("Create Emergency Alert");
        dlg.resize(400, 300);
        QVBoxLayout* lay = new QVBoxLayout(&dlg);
        QFormLayout* form = new QFormLayout;
        QComboBox* typeB = new QComboBox; typeB->addItems({"Flood", "Fire", "Earthquake", "Landslide", "Storm", "Other"});
        QComboBox* sevB = new QComboBox; sevB->addItems({"Critical", "High", "Medium", "Low"});
        QLineEdit* locI = new QLineEdit;
        QTextEdit* descI = new QTextEdit; descI->setMaximumHeight(85);
        form->addRow("Type:", typeB); form->addRow("Severity:", sevB);
        form->addRow("Location:", locI); form->addRow("Description:", descI);
        lay->addLayout(form);
        QDialogButtonBox* btns = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
        lay->addWidget(btns);
        QObject::connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        QObject::connect(btns, &QDialogButtonBox::accepted, [&]() {
            if (locI->text().trimmed().isEmpty() || descI->toPlainText().trimmed().isEmpty()) return;
            int nid = 1; for (const auto& a : gAlerts) { if (a.id >= nid) nid = a.id + 1; }
            gAlerts.push_back({nid, 0, typeB->currentText(), sevB->currentText(), locI->text().trimmed(),
                               descI->toPlainText().trimmed(), "Active",
                               QDateTime::currentDateTime().toString("dd-MM-yyyy hh:mm AP")});
            saveAlerts();
            if (sevB->currentText() == "Critical" || sevB->currentText() == "High") sendPriorityAlert();
            refreshAll();
            dlg.accept();
        });
        dlg.exec();
    });
    auto setAlertState = [&](const QString& st) {
        int r = alertTable->currentRow();
        if (r < 0 || !alertTable->item(r, 0)) return;
        int aid = alertTable->item(r, 0)->text().toInt();
        for (auto& a : gAlerts) {
            if (a.id == aid) { a.status = st; saveAlerts(); refreshAll(); return; }
        }
    };
    QObject::connect(ackAlertBtn, &QPushButton::clicked, [&]() { setAlertState("Acknowledged"); });
    QObject::connect(resolveAlertBtn, &QPushButton::clicked, [&]() { setAlertState("Resolved"); });

    // Scheduling Lab actions
    QObject::connect(runSimBtn, &QPushButton::clicked, [&]() {
        std::vector<Incident> src = (dataSourceCombo->currentIndex() == 0)
            ? getIncidentsSnapshot() : generateExperimentWorkload(12, 77);
        if (src.empty()) return;
        int q = quantumSpin->value();
        ScheduleExecutionResult res =
            (algCombo->currentIndex() == 0) ? simulateFCFSSchedule(src) :
            (algCombo->currentIndex() == 1) ? simulatePrioritySchedule(src) :
            (algCombo->currentIndex() == 2) ? simulateRoundRobinSchedule(src, q) :
                                              simulateSJFSchedule(src);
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
    });
    QObject::connect(runExpBtn, &QPushButton::clicked, [&]() {
        auto report = runSchedulingComparisonExperiment({5, 10, 15, 25, 40, 60}, quantumSpin->value());
        expBestLbl->setText(QString::fromStdString(report.bestAlgorithm));
        expChart->setExperimentReport(report);
        expSummaryLbl->setText(QString::fromStdString(report.analysisExplanation));
    });

    // Coordinated Emergency Mode button (Group Extra Feature)
    QObject::connect(emergencyModeBtn, &QPushButton::toggled, [&](bool active) {
        if (fleetPanel) {
            fleetPanel->dispatchManager().setEmergencyMode(active);
        }
        if (active) {
            emergencyModeBtn->setText("Deactivate Emergency Mode");
            emergencyModeBtn->setStyleSheet("background-color: #7F1D1D; color: white; padding: 8px 14px; border-radius: 6px; font-weight: bold;");
            globalEmergencyBanner->setText(
                "COORDINATED EMERGENCY MODE ACTIVE — Low/Medium dispatches paused | Critical/High incidents prioritized | Signal dispatched."
            );
            globalEmergencyBanner->setStyleSheet(
                "background-color: #FEE2E2; color: #991B1B; border: 2px solid #EF4444;"
                "padding: 7px 12px; border-radius: 6px; font-weight: bold; font-size: 11px;"
            );
            sendPriorityAlert();
            NotificationCenter::instance().pushNotification(
                "coord_emergency_active", "Critical", "SIGNAL",
                "Coordinated Emergency Mode Activated",
                "Low-priority dispatches paused; teams prioritized for Critical/High incidents.",
                "ALL", 0
            );
            EventLogger::instance().log("SIGNAL", "WARNING", "Coordinated Emergency Mode ACTIVATED from top bar.");
        } else {
            emergencyModeBtn->setText("Activate Coordinated Emergency Mode");
            emergencyModeBtn->setStyleSheet("background-color: #DC2626; color: white; padding: 8px 14px; border-radius: 6px; font-weight: bold;");
            globalEmergencyBanner->setText(
                "SYSTEM STATUS: NORMAL OPERATIONS — All modules (Incident, Fleet, Resource) running normally."
            );
            globalEmergencyBanner->setStyleSheet(
                "background-color: #ECFDF5; color: #065F46; border: 1px solid #A7F3D0;"
                "padding: 6px 12px; border-radius: 6px; font-weight: bold; font-size: 11px;"
            );
            EventLogger::instance().log("SIGNAL", "INFO", "Coordinated Emergency Mode DEACTIVATED.");
        }
        refreshAll();
    });

    // Safe Demo Data Loader (never overwrites real data without explicit confirmation)
    QObject::connect(demoDataBtn, &QPushButton::clicked, [&]() {
        auto reply = QMessageBox::question(
            &window,
            "Load Demonstration Data",
            "This will load labeled [DEMO] incidents, alerts, rescue vehicles, dispatch history, "
            "live drill intel, notifications, and experiment charts.\n\n"
            "Existing in-memory incident/vehicle/alert lists will be replaced with the demo dataset. Continue?",
            QMessageBox::Yes | QMessageBox::No
        );
        if (reply != QMessageBox::Yes) return;

        // 1. Seed 10 realistic interconnected incidents
        clearIncidentsInMemory();
        struct DemoInc { const char* type; const char* loc; const char* desc; Priority prio; Status st; };
        const DemoInc demoIncs[] = {
            {"Flood", "Muzaffarabad", "[DEMO] Flash flood rising near Neelum Bridge; 120 residents stranded.", CRITICAL, IN_PROGRESS},
            {"Earthquake", "Islamabad", "[DEMO] 5.6 magnitude tremor in Sector F-10; structural inspection needed.", CRITICAL, IN_PROGRESS},
            {"Fire", "Rawalpindi", "[DEMO] Commercial plaza fire on Murree Road; smoke on upper floors.", CRITICAL, PENDING},
            {"Medical Emergency", "Lahore", "[DEMO] Multi-vehicle collision on Ring Road; triage required.", HIGH, IN_PROGRESS},
            {"Building Collapse", "Karachi", "[DEMO] Partial warehouse roof collapse in SITE area; rescue team requested.", HIGH, PENDING},
            {"Gas Explosion", "Peshawar", "[DEMO] Pipeline rupture near Ring Road market; area cordoned.", HIGH, PENDING},
            {"Landslide", "Gilgit", "[DEMO] Karakoram Highway blocked near Danyore; ambulance route diverted.", MEDIUM, PENDING},
            {"Traffic Accident", "Multan", "[DEMO] Bus breakdown & minor injuries near Chowk Kumharanwala.", MEDIUM, IN_PROGRESS},
            {"Power Outage", "Quetta", "[DEMO] Feeder fault affecting clinic backup generator.", LOW, PENDING},
            {"Drainage Blockage", "Hyderabad", "[DEMO] Storm drain overflow cleared after pump deployment.", LOW, RESOLVED}
        };
        for (const auto& d : demoIncs) {
            Incident inc;
            inc.type = d.type; inc.location = d.loc; inc.description = d.desc;
            inc.priority = d.prio; inc.status = d.st;
            addIncidentRecord(inc);
        }

        // 2. Seed 6 interconnected emergency alerts
        gAlerts.clear();
        struct DemoAlert { int incId; const char* t; const char* s; const char* l; const char* m; const char* st; const char* ts; };
        const DemoAlert demoAlerts[] = {
            {1, "Flood", "Critical", "Muzaffarabad", "[DEMO] Evacuate low-lying riverbanks immediately.", "Active", "23-12-2026 09:10 AM"},
            {2, "Earthquake", "Critical", "Islamabad", "[DEMO] Aftershock advisory issued for Sector F-10.", "Active", "23-12-2026 09:18 AM"},
            {3, "Fire", "High", "Rawalpindi", "[DEMO] Fire Trucks requested on Murree Road.", "Active", "23-12-2026 09:24 AM"},
            {4, "Medical Emergency", "High", "Lahore", "[DEMO] Trauma units alerted on Ring Road.", "Acknowledged", "23-12-2026 09:30 AM"},
            {7, "Landslide", "Medium", "Gilgit", "[DEMO] Heavy machinery moving toward Danyore.", "Acknowledged", "23-12-2026 09:42 AM"},
            {10, "Drainage Blockage", "Low", "Hyderabad", "[DEMO] Drain cleared; normal traffic resumed.", "Resolved", "23-12-2026 08:50 AM"}
        };
        int aid = 1;
        for (const auto& a : demoAlerts) {
            gAlerts.push_back({aid++, a.incId, a.t, a.s, a.l, a.m, a.st, a.ts});
        }
        saveAlerts();

        // 3. Seed 10 realistic rescue vehicles
        clearVehiclesInMemory();
        struct DemoVeh { const char* type; const char* loc; double eta; int completed; };
        const DemoVeh demoVehs[] = {
            {"Disaster Response Unit", "Muzaffarabad", 9.0, 4},
            {"Rescue Vehicle", "Islamabad", 8.0, 6},
            {"Fire Truck", "Rawalpindi", 6.5, 5},
            {"Ambulance", "Lahore", 5.0, 9},
            {"Ambulance", "Islamabad", 5.5, 7},
            {"Fire Truck", "Karachi", 7.5, 3},
            {"Rescue Vehicle", "Peshawar", 8.5, 4},
            {"Police Vehicle", "Multan", 4.5, 8},
            {"Disaster Response Unit", "Gilgit", 11.0, 2},
            {"Police Vehicle", "Quetta", 5.0, 5}
        };
        for (const auto& dv : demoVehs) {
            Vehicle v;
            v.type = dv.type; v.location = dv.loc; v.estimatedResponseMin = dv.eta;
            int idOut = 0;
            addVehicleRecord(v, &idOut);
            (void)idOut;
        }

        // 4. Create realistic Fleet dispatch history linked to those incidents
        auto& fmgr = fleetPanel->dispatchManager();
        fmgr.setPolicy(DISPATCH_SJF);
        IncomingDispatchRequest rec;
        fmgr.dispatchIncidentRequest(1, "Flood", "Muzaffarabad", "Critical", "Disaster Response Unit", rec);
        fmgr.dispatchIncidentRequest(2, "Earthquake", "Islamabad", "Critical", "Rescue Vehicle", rec);
        fmgr.dispatchIncidentRequest(3, "Fire", "Rawalpindi", "Critical", "Fire Truck", rec);
        fmgr.dispatchIncidentRequest(4, "Medical Emergency", "Lahore", "High", "Ambulance", rec);
        fmgr.dispatchIncidentRequest(5, "Building Collapse", "Karachi", "High", "Fire Truck", rec);
        fmgr.dispatchIncidentRequest(6, "Gas Explosion", "Peshawar", "High", "Rescue Vehicle", rec);
        fmgr.dispatchIncidentRequest(7, "Landslide", "Gilgit", "Medium", "Disaster Response Unit", rec);
        fmgr.dispatchIncidentRequest(9, "Power Outage", "Quetta", "Low", "Police Vehicle", rec);

        // 5. Inject SIMULATED_DEMO live intel drill events
        externalService.injectExplicitDemoEvent("Flood", "[DEMO] Heavy Monsoon Surge Alert", "Muzaffarabad", 34.37, 73.47, "Critical", "145 mm / 6h");
        externalService.injectExplicitDemoEvent("Earthquake", "[DEMO] M5.6 Regional Tremor Bulletin", "Islamabad", 33.68, 73.04, "High", "5.6 Mw");
        externalService.injectExplicitDemoEvent("Fire", "[DEMO] Industrial Smoke Advisory", "Rawalpindi", 33.56, 73.01, "High", "AQI 290");
        externalService.injectExplicitDemoEvent("Landslide", "[DEMO] KKH Route Advisory", "Gilgit", 35.92, 74.31, "Medium", "Blocked 4h");

        // 6. Push interconnected notifications
        NotificationCenter::instance().pushNotification("demo_flood", "Critical", "INCIDENT", "[DEMO] Flash Flood in Muzaffarabad", "DRU dispatched to Neelum Bridge.", "ALL", 1);
        NotificationCenter::instance().pushNotification("demo_eq", "Critical", "DISPATCH", "[DEMO] Earthquake Response Islamabad", "Rescue Vehicle #2 assigned to Sector F-10.", "ALL", 2);
        NotificationCenter::instance().pushNotification("demo_fire", "High", "IPC", "[DEMO] Fire Truck Routed via FIFO", "Murree Road plaza response active.", "ALL", 3);

        // 7. Seed Resource & Shelter sample items (best-effort under active role)
        try {
            relief::Stock water;
            water.id = "DEMO-WTR-1"; water.name = "[DEMO] Drinking Water"; water.agency = "NDMA";
            water.location = "Islamabad"; water.category = "Water"; water.unit = "Liters";
            water.total = 5000; water.minimum = 1000; water.active = true;
            relief::Manager::save(water, false);

            relief::Stock med;
            med.id = "DEMO-MED-1"; med.name = "[DEMO] Trauma Medical Kits"; med.agency = "Rescue 1122";
            med.location = "Rawalpindi"; med.category = "Medical"; med.unit = "Kits";
            med.total = 250; med.minimum = 300; med.active = true;  // Low stock alert demo
            relief::Manager::save(med, false);

            relief::Shelter sh;
            sh.id = "DEMO-SHL-1"; sh.name = "[DEMO] F-9 Relief Camp"; sh.agency = "NDMA";
            sh.location = "Islamabad"; sh.type = "Temporary Camp"; sh.capacity = 400; sh.occupied = 180;
            sh.facilities = "Medical, Water, Power"; sh.contact = "051-1122"; sh.mode = "Open";
            relief::Manager::save(sh, false);
        } catch (const std::exception&) {
            // Silently skip if current operator role cannot write relief records or already seeded.
        }

        // 8. Run actual experiments so charts are populated immediately
        auto report = runSchedulingComparisonExperiment({5, 10, 15, 25, 40, 60}, quantumSpin->value());
        expBestLbl->setText(QString::fromStdString(report.bestAlgorithm));
        expChart->setExperimentReport(report);
        expSummaryLbl->setText(QString::fromStdString(report.analysisExplanation));
        fleetPanel->runExperimentChart();

        EventLogger::instance().log("DEMO", "INFO", "Loaded interconnected [DEMO] dataset across all EOC modules.");
        noticeText->setText("[DEMO DATA LOADED] 10 incidents, 6 alerts, 10 vehicles, 8 dispatches, 4 drill intel events, and experiment charts populated.");
        refreshAll();
    });

    // OS Monitor actions
    QObject::connect(osRunWorkerBtn, &QPushButton::clicked, [&]() {
        auto list = getIncidentsSnapshot();
        if (list.empty()) return;
        runIncidentWorkerDetailed(list.back());
        refreshAll();
    });
    QObject::connect(osBatchThreadBtn, &QPushButton::clicked, [&]() {
        for (const auto& inc : getIncidentsSnapshot()) {
            std::string err;
            threadManager.submitIncidentForProcessing(inc.id, &err);
        }
        QTimer::singleShot(150, [&]() { refreshAll(); });
    });
    QObject::connect(osSigUsr1Btn, &QPushButton::clicked, [&]() { sendPriorityAlert(); });
    QObject::connect(osSendFifoBtn, &QPushButton::clicked, [&]() {
        auto list = getIncidentsSnapshot();
        if (!list.empty()) {
            sendIncidentToFleetDetailed(list.back(), DISASTER_FIFO_PATH);
            refreshAll();
        }
    });
    QObject::connect(logCategoryFilter, &QComboBox::currentTextChanged, [&](const QString&) { refreshAll(); });

    // External Data update hook -> generate intelligence notifications (Workflow B)
    externalService.setDataUpdatedCallback([&]() {
        for (const auto& ev : externalService.getEvents(true)) {
            if (ev.severity == "Critical" || ev.severity == "High") {
                NotificationCenter::instance().pushNotification(
                    "ext_" + ev.externalKey,
                    ev.severity,
                    "INTEL",
                    ev.title,
                    "[" + ev.source + " / " + ev.dataMode + "] " + ev.metricValue + " @ " + ev.location,
                    "ALL",
                    ev.linkedIncidentId
                );
            }
        }
        refreshAll();
    });

    // Async-Safe Signal Self-Pipe Notifier
    int sigFd = getSignalReadFd();
    if (sigFd >= 0) {
        QSocketNotifier* sigNotifier = new QSocketNotifier(sigFd, QSocketNotifier::Read, &window);
        QObject::connect(sigNotifier, &QSocketNotifier::activated, [&](int) {
            int sig = 0;
            while (readPendingSignalByte(sig)) {
                if (sig == SIGUSR1) {
                    consumePriorityAlertFlag();
                    recordSignalEvent(SIGUSR1, "High/Critical priority alert signal delivered.");
                } else if (sig == SIGINT) {
                    recordSignalEvent(SIGINT, "Controlled shutdown requested via SIGINT.");
                    externalService.stopAutoPolling();
                    threadManager.stop();
                    saveIncidents();
                    saveVehicles();
                    saveAlerts();
                    app.quit();
                    return;
                }
            }
            refreshAll();
        });
    }

    QObject::connect(&app, &QApplication::aboutToQuit, [&]() {
        externalService.stopAutoPolling();
        threadManager.stop();
        saveIncidents();
        saveVehicles();
        saveAlerts();
        cleanupSignalManager();
    });

    QTimer* liveTimer = new QTimer(&window);
    QObject::connect(liveTimer, &QTimer::timeout, [&]() {
        if (stack->currentIndex() == 11) refreshAll();
    });
    liveTimer->start(1200);

    try { relief::Manager::refreshAlerts(); }
    catch (const std::exception& e) { qWarning("%s", e.what()); }
    refreshAll();
    window.show();
    int rc = app.exec();
    AuthManager::instance().close();
    EocDatabase::instance().close();
    return rc;
}
