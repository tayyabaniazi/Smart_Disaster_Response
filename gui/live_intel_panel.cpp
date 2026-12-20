#include "live_intel_panel.h"
#include "../common/logging/event_logger.h"
#include "../incident/incident_manager.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSplitter>
#include <QVBoxLayout>

namespace {
QPushButton* intelBtn(const QString& txt, const QString& bg) {
    QPushButton* b = new QPushButton(txt);
    b->setCursor(Qt::PointingHandCursor);
    b->setStyleSheet("background-color: " + bg + "; color: white; padding: 7px 13px; border-radius: 6px; font-weight: bold;");
    return b;
}

void initIntelTable(QTableWidget* t) {
    t->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    t->verticalHeader()->setVisible(false);
    t->verticalHeader()->setDefaultSectionSize(28);
    t->setEditTriggers(QAbstractItemView::NoEditTriggers);
    t->setSelectionBehavior(QAbstractItemView::SelectRows);
    t->setSelectionMode(QAbstractItemView::SingleSelection);
}
}  // namespace

LiveIntelPanel::LiveIntelPanel(ExternalDataService* extService,
                               std::function<void()> onDataChanged,
                               PermissionCheck canCreateIncident,
                               QWidget* parent)
    : QWidget(parent),
      extService_(extService),
      onDataChanged_(std::move(onDataChanged)),
      canCreateIncident_(std::move(canCreateIncident)) {

    QVBoxLayout* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(10);

    QHBoxLayout* bar = new QHBoxLayout;
    regionCombo_ = new QComboBox;
    regionCombo_->addItems({
        "Islamabad (33.68, 73.05)",
        "Rawalpindi (33.57, 73.02)",
        "Lahore (31.52, 74.36)",
        "Karachi (24.86, 67.00)",
        "Peshawar (34.02, 71.52)"
    });
    intervalSpin_ = new QSpinBox;
    intervalSpin_->setRange(30, 3600);
    intervalSpin_->setValue(extService_ ? extService_->pollingInterval() : 180);
    intervalSpin_->setPrefix("Poll: ");
    intervalSpin_->setSuffix("s");

    QPushButton* fetchBtn = intelBtn("Fetch Live Public Feeds", "#0D9488");
    QPushButton* createIncBtn = intelBtn("Create Incident from Selected Alert", "#2563EB");
    QPushButton* demoBtn = intelBtn("Add Simulated Drill Alert", "#7C3AED");

    bar->addWidget(regionCombo_);
    bar->addWidget(intervalSpin_);
    bar->addWidget(fetchBtn);
    bar->addWidget(createIncBtn);
    bar->addWidget(demoBtn);
    bar->addStretch();
    root->addLayout(bar);

    statusBanner_ = new QLabel(
        "External feeds clearly distinguish LIVE API data, CACHED records, NOT_CONFIGURED API-key providers, and SIMULATED_DEMO drills."
    );
    statusBanner_->setWordWrap(true);
    statusBanner_->setStyleSheet("background-color: #EFF6FF; border: 1px solid #BFDBFE; padding: 9px; border-radius: 6px; color: #1E40AF;");
    root->addWidget(statusBanner_);

    QSplitter* split = new QSplitter(Qt::Vertical);

    providerTable_ = new QTableWidget(0, 6);
    providerTable_->setHorizontalHeaderLabels(
        {"External Provider", "Category", "Status", "Data Mode", "Last Success", "Error / Configuration Note"}
    );
    initIntelTable(providerTable_);
    split->addWidget(providerTable_);

    eventsTable_ = new QTableWidget(0, 9);
    eventsTable_->setHorizontalHeaderLabels(
        {"ID", "Source", "Category", "Title", "Location", "Severity", "Metric", "Data Mode", "Fetched / Linked"}
    );
    initIntelTable(eventsTable_);
    split->addWidget(eventsTable_);

    split->setStretchFactor(0, 1);
    split->setStretchFactor(1, 2);
    root->addWidget(split, 1);

    QObject::connect(intervalSpin_, QOverload<int>::of(&QSpinBox::valueChanged), [this](int val) {
        if (extService_) extService_->setPollingInterval(val);
    });

    QObject::connect(fetchBtn, &QPushButton::clicked, [this]() {
        if (!extService_) return;
        static const double coords[][2] = {
            {33.6844, 73.0479},
            {33.5651, 73.0169},
            {31.5204, 74.3587},
            {24.8607, 67.0011},
            {34.0151, 71.5249}
        };
        int idx = regionCombo_->currentIndex();
        if (idx < 0 || idx > 4) idx = 0;
        statusBanner_->setText("Fetching Open-Meteo Weather, Open-Meteo Flood, and USGS Earthquake feeds...");
        extService_->fetchAllPublicFeeds(coords[idx][0], coords[idx][1]);
    });

    QObject::connect(demoBtn, &QPushButton::clicked, [this]() {
        if (!extService_) return;
        QDialog dlg(this);
        dlg.setWindowTitle("Add Explicitly Labelled Simulation Drill Alert");
        dlg.resize(400, 230);
        QVBoxLayout* lay = new QVBoxLayout(&dlg);
        QFormLayout* form = new QFormLayout;
        QComboBox* cat = new QComboBox;
        cat->addItems({"Flood", "Weather", "Earthquake", "Traffic"});
        QLineEdit* title = new QLineEdit("Flash Flood Warning — Nullah Lai");
        QLineEdit* loc = new QLineEdit("Rawalpindi");
        QComboBox* sev = new QComboBox;
        sev->addItems({"Critical", "High", "Medium", "Low"});
        form->addRow("Category:", cat);
        form->addRow("Title:", title);
        form->addRow("Location:", loc);
        form->addRow("Severity:", sev);
        lay->addLayout(form);
        QDialogButtonBox* btns = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        lay->addWidget(btns);
        QObject::connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        QObject::connect(btns, &QDialogButtonBox::accepted, [&]() {
            if (title->text().trimmed().isEmpty() || loc->text().trimmed().isEmpty()) return;
            GeoLookupResult geo;
            double lat = 33.5651, lon = 73.0169;
            if (extService_->lookupLocalVerifiedCity(loc->text().trimmed().toStdString(), geo)) {
                lat = geo.latitude;
                lon = geo.longitude;
            }
            extService_->injectExplicitDemoEvent(
                cat->currentText().toStdString(),
                title->text().trimmed().toStdString(),
                loc->text().trimmed().toStdString(),
                lat, lon,
                sev->currentText().toStdString(),
                "Simulated Drill Trigger"
            );
            refresh();
            if (onDataChanged_) onDataChanged_();
            dlg.accept();
        });
        dlg.exec();
    });

    QObject::connect(createIncBtn, &QPushButton::clicked, [this]() {
        if (canCreateIncident_ && !canCreateIncident_("create_incident")) {
            QMessageBox::warning(this, "Permission Denied",
                                 "Your current role cannot create incidents from external alerts.");
            return;
        }
        int r = eventsTable_->currentRow();
        if (r < 0 || !eventsTable_->item(r, 0) || !extService_) {
            QMessageBox::information(this, "Select Alert", "Select an external alert row first.");
            return;
        }
        int evId = eventsTable_->item(r, 0)->text().toInt();
        auto events = extService_->getEvents();
        for (const auto& ev : events) {
            if (ev.id == evId) {
                auto confirm = QMessageBox::question(
                    this, "Confirm Operational Incident Creation",
                    QString("Convert external alert [%1] '%2' (%3) into a tracked EOC Incident?\n"
                            "Note: External alerts do NOT auto-dispatch vehicles without operator approval.")
                        .arg(QString::fromStdString(ev.dataMode),
                             QString::fromStdString(ev.title),
                             QString::fromStdString(ev.location))
                );
                if (confirm != QMessageBox::Yes) return;

                Incident inc;
                inc.type = ev.category;
                inc.location = ev.location;
                inc.description = "[" + ev.source + " / " + ev.dataMode + "] " + ev.title + " (" + ev.metricValue + ")";
                if (ev.severity == "Critical") inc.priority = CRITICAL;
                else if (ev.severity == "High") inc.priority = HIGH;
                else if (ev.severity == "Medium") inc.priority = MEDIUM;
                else inc.priority = LOW;
                if (ev.latitude != 0.0 || ev.longitude != 0.0) {
                    inc.latitude = ev.latitude;
                    inc.longitude = ev.longitude;
                    inc.hasCoordinates = true;
                }

                int newIncId = 0;
                bool sigSent = false;
                std::string err;
                if (registerIncidentWithAlerts(inc, &newIncId, &sigSent, &err)) {
                    extService_->linkEventToIncident(evId, newIncId);
                    refresh();
                    if (onDataChanged_) onDataChanged_();
                    QMessageBox::information(this, "Incident Created",
                                             QString("Created Incident #%1 from external alert #%2.").arg(newIncId).arg(evId));
                } else {
                    QMessageBox::warning(this, "Error", QString::fromStdString(err));
                }
                return;
            }
        }
    });

    refresh();
}

void LiveIntelPanel::refresh() {
    if (!extService_) return;

    auto health = extService_->getProviderHealth();
    providerTable_->setRowCount(static_cast<int>(health.size()));
    for (int i = 0; i < static_cast<int>(health.size()); i++) {
        const auto& h = health[i];
        providerTable_->setItem(i, 0, new QTableWidgetItem(QString::fromStdString(h.providerName)));
        providerTable_->setItem(i, 1, new QTableWidgetItem(QString::fromStdString(h.category)));

        auto* stItem = new QTableWidgetItem(QString::fromStdString(h.status));
        if (h.status == "ONLINE") stItem->setForeground(QColor("#10B981"));
        else if (h.status == "NOT_CONFIGURED" || h.status == "IDLE") stItem->setForeground(QColor("#F59E0B"));
        else stItem->setForeground(QColor("#EF4444"));
        providerTable_->setItem(i, 2, stItem);

        providerTable_->setItem(i, 3, new QTableWidgetItem(QString::fromStdString(h.dataMode)));
        providerTable_->setItem(i, 4, new QTableWidgetItem(QString::fromStdString(h.lastSuccess.empty() ? "-" : h.lastSuccess)));
        providerTable_->setItem(i, 5, new QTableWidgetItem(QString::fromStdString(h.lastError)));
    }

    auto events = extService_->getEvents(true);
    eventsTable_->setRowCount(static_cast<int>(events.size()));
    for (int i = 0; i < static_cast<int>(events.size()); i++) {
        const auto& ev = events[i];
        eventsTable_->setItem(i, 0, new QTableWidgetItem(QString::number(ev.id)));
        eventsTable_->setItem(i, 1, new QTableWidgetItem(QString::fromStdString(ev.source)));
        eventsTable_->setItem(i, 2, new QTableWidgetItem(QString::fromStdString(ev.category)));
        eventsTable_->setItem(i, 3, new QTableWidgetItem(QString::fromStdString(ev.title)));
        eventsTable_->setItem(i, 4, new QTableWidgetItem(QString::fromStdString(ev.location)));

        auto* sevItem = new QTableWidgetItem(QString::fromStdString(ev.severity));
        if (ev.severity == "Critical") sevItem->setForeground(QColor("#EF4444"));
        else if (ev.severity == "High") sevItem->setForeground(QColor("#F59E0B"));
        eventsTable_->setItem(i, 5, sevItem);

        eventsTable_->setItem(i, 6, new QTableWidgetItem(QString::fromStdString(ev.metricValue)));

        QString modeStr = QString::fromStdString(ev.dataMode) + (ev.stale ? " (STALE)" : "");
        auto* modeItem = new QTableWidgetItem(modeStr);
        if (ev.dataMode == "LIVE" && !ev.stale) modeItem->setForeground(QColor("#10B981"));
        else if (ev.dataMode == "SIMULATED_DEMO") modeItem->setForeground(QColor("#A855F7"));
        else modeItem->setForeground(QColor("#F59E0B"));
        eventsTable_->setItem(i, 7, modeItem);

        QString tail = QString::fromStdString(ev.fetchedAt);
        if (ev.linkedIncidentId > 0) tail += QString(" | Inc #%1").arg(ev.linkedIncidentId);
        eventsTable_->setItem(i, 8, new QTableWidgetItem(tail));
    }
}
