
#include <fstream>
#include <iomanip>
#include <vector>
#include <string>
#include <sstream>
#include <QDateTime>
#include <QApplication>
#include <QWidget>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QFrame>
#include <QTableWidget>
#include <QHeaderView>
#include <QTableWidgetItem>
#include <QAbstractItemView>
#include <QDialog>
#include <QLineEdit>
#include <QTextEdit>
#include <QComboBox>
#include <QFormLayout>
#include <QDialogButtonBox>
#include <QMessageBox>
#include <QInputDialog>
#include <QSpinBox>

#include "../incident/incident.h"
#include "../fleet/fleet.h"
#include "../incident/scheduler.h"
#include "../incident/process_manager.h"
#include "../incident/fifo_manager.h"

QFrame* createCard(QString heading, QString color, QLabel *&value)
{
    QFrame *card = new QFrame;
    card->setStyleSheet(
        "QFrame { background-color: #202D43; border-radius: 12px; }"
    );

    QVBoxLayout *layout = new QVBoxLayout(card);

    QLabel *title = new QLabel(heading);
    title->setStyleSheet("color: #AAB8CA; font-size: 14px;");

    value = new QLabel("0");
    value->setStyleSheet(
        "color: " + color + "; font-size: 30px; font-weight: bold;"
    );

    layout->addWidget(title);
    layout->addWidget(value);
    layout->addStretch();

    return card;
}

QPushButton* createButton(QString name)
{
    QPushButton *button = new QPushButton(name);

    button->setStyleSheet(
        "QPushButton {"
        "background-color: transparent;"
        "color: #D5DFEC;"
        "font-size: 15px;"
        "text-align: left;"
        "padding: 14px;"
        "border-radius: 7px;"
        "}"
        "QPushButton:hover {"
        "background-color: #287D79;"
        "color: white;"
        "}"
    );

    return button;
}

// Emergency Alert Structure

struct Alert {
    int id;
    int incidentId;
    QString type;
    QString severity;
    QString location;
    QString description;
    QString status;
    QString date;
};

std::vector<Alert> alerts;

// Save Alerts

void saveAlerts()
{
    std::ofstream file("data/alerts.txt");

    if (!file.is_open())
        return;

    for (const auto &a : alerts) {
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

// Load Alerts (supports old records without Incident ID)

void loadAlerts()
{
    alerts.clear();

    std::ifstream file("data/alerts.txt");

    if (!file.is_open())
        return;

    std::string line;

    while (std::getline(file, line)) {

        std::stringstream row(line);

        int id, incidentId = 0;
        std::string type, severity, location;
        std::string description, status, date;

        if (!(row >> id))
            continue;

        row >> std::ws;

        if (row.peek() == '"') {
            if (!(row >> std::quoted(type)
                      >> std::quoted(severity)
                      >> std::quoted(location)
                      >> std::quoted(description)
                      >> std::quoted(status)
                      >> std::quoted(date)))
                continue;
        }
        else {
            if (!(row >> incidentId
                      >> std::quoted(type)
                      >> std::quoted(severity)
                      >> std::quoted(location)
                      >> std::quoted(description)
                      >> std::quoted(status)
                      >> std::quoted(date)))
                continue;
        }

        alerts.push_back({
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

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);

    // Global Dialog Styling

    app.setStyleSheet(
        "QDialog { background-color: #172338; color: white; }"
        "QDialog QLabel { color: white; }"
        "QDialog QLineEdit, QDialog QTextEdit, QDialog QComboBox, "
        "QDialog QSpinBox {"
        "background-color: #263750;"
        "color: white;"
        "selection-background-color: #287D79;"
        "selection-color: white;"
        "border: 1px solid #38BDB0;"
        "padding: 8px;"
        "border-radius: 5px;"
        "}"
        "QDialog QComboBox QAbstractItemView {"
        "background-color: #263750;"
        "color: white;"
        "selection-background-color: #287D79;"
        "}"
        "QDialogButtonBox QPushButton, QMessageBox QPushButton {"
        "background-color: #287D79;"
        "color: white;"
        "padding: 8px 14px;"
        "border: none;"
        "border-radius: 5px;"
        "}"
        "QInputDialog QLabel { color: white; }"
        "QInputDialog QLineEdit {"
        "background-color: #263750;"
        "color: white;"
        "selection-background-color: #287D79;"
        "selection-color: white;"
        "border: 1px solid #38BDB0;"
        "padding: 8px;"
        "}"
        "QMessageBox { background-color: #172338; color: white; }"
        "QMessageBox QLabel { color: white; }"
        "QTableWidget {"
        "background-color: #202D43;"
        "color: white;"
        "gridline-color: #35435A;"
        "}"
        "QHeaderView::section {"
        "background-color: #263750;"
        "color: #38BDB0;"
        "padding: 8px;"
        "border: none;"
        "font-weight: bold;"
        "}"
    );

    QWidget window;
    window.setWindowTitle("Smart Disaster Response System");
    window.resize(1200, 750);

    QHBoxLayout *mainLayout = new QHBoxLayout(&window);
    mainLayout->setContentsMargins(0, 0, 0, 0);
    mainLayout->setSpacing(0);

    // Sidebar

    QWidget *sidebar = new QWidget;
    sidebar->setFixedWidth(220);
    sidebar->setStyleSheet("background-color: #111C2E;");

    QVBoxLayout *sideLayout = new QVBoxLayout(sidebar);
    sideLayout->setContentsMargins(15, 25, 15, 20);

    QLabel *logo = new QLabel("DISASTER\nRESPONSE");
    logo->setStyleSheet(
        "color: #38BDB0; font-size: 21px; font-weight: bold;"
    );

    QLabel *menuTitle = new QLabel("MAIN MENU");
    menuTitle->setStyleSheet(
        "color: #77869C; font-size: 11px; padding-top: 25px;"
    );

    QPushButton *dashboardButton = createButton("Dashboard");
    QPushButton *incidentButton = createButton("Incident Management");
    QPushButton *fleetButton = createButton("Fleet Management");
    QPushButton *alertButton = createButton("Emergency Alerts");
    QPushButton *fcfsButton = createButton("FCFS Scheduling");
    QPushButton *priorityButton = createButton("Priority Scheduling");
    QPushButton *processButton = createButton("Run Incident Worker");
    QPushButton *dispatchButton = createButton("Send to Fleet");
    QPushButton *completeButton = createButton("Complete Incident");
    sideLayout->addWidget(logo);
    sideLayout->addWidget(menuTitle);
    sideLayout->addSpacing(12);
    sideLayout->addWidget(dashboardButton);
    sideLayout->addWidget(incidentButton);
    sideLayout->addWidget(fleetButton);
    sideLayout->addWidget(alertButton);
    sideLayout->addWidget(fcfsButton);
    sideLayout->addWidget(priorityButton);
    sideLayout->addWidget(processButton);
    sideLayout->addWidget(dispatchButton);
    sideLayout->addWidget(completeButton);
    sideLayout->addStretch();

    QLabel *footer = new QLabel("SMART RESPONSE SYSTEM\nVersion 1.0");
    footer->setStyleSheet("color: #77869C; font-size: 11px;");
    sideLayout->addWidget(footer);

    // Main Content

    QWidget *content = new QWidget;
    content->setStyleSheet("background-color: #172338;");

    QVBoxLayout *contentLayout = new QVBoxLayout(content);
    contentLayout->setContentsMargins(30, 25, 30, 25);
    contentLayout->setSpacing(20);

    // Header

    QHBoxLayout *header = new QHBoxLayout;

    QLabel *heading = new QLabel("Dashboard Overview");
    heading->setStyleSheet(
        "color: white; font-size: 25px; font-weight: bold;"
    );

    QLabel *systemStatus = new QLabel("● SYSTEM ONLINE");
    systemStatus->setStyleSheet(
        "color: #39C69B; font-size: 13px; font-weight: bold;"
    );

    header->addWidget(heading);
    header->addStretch();
    header->addWidget(systemStatus);

    contentLayout->addLayout(header);

    QLabel *subtitle = new QLabel(
        "Monitor incidents, emergency resources and response operations."
    );
    subtitle->setStyleSheet("color: #9BAAC0; font-size: 13px;");
    contentLayout->addWidget(subtitle);

    // Statistics Cards

    QGridLayout *stats = new QGridLayout;
    stats->setSpacing(15);

    QLabel *totalValue;
    QLabel *activeValue;
    QLabel *availableValue;
    QLabel *assignedValue;

    stats->addWidget(
        createCard("TOTAL INCIDENTS", "#38BDB0", totalValue), 0, 0);

    stats->addWidget(
        createCard("ACTIVE INCIDENTS", "#F5B942", activeValue), 0, 1);

    stats->addWidget(
        createCard("AVAILABLE VEHICLES", "#39C69B", availableValue), 0, 2);

    stats->addWidget(
        createCard("ASSIGNED VEHICLES", "#E97979", assignedValue), 0, 3);

    contentLayout->addLayout(stats);

    // Recent Incidents

    QLabel *recentTitle = new QLabel("Recent Incidents");
    recentTitle->setStyleSheet(
        "color: white; font-size: 19px; font-weight: bold;"
    );

    contentLayout->addWidget(recentTitle);

    QTableWidget *table = new QTableWidget(0, 5);

    table->setHorizontalHeaderLabels(
        {"ID", "Incident", "Location", "Priority", "Status"}
    );

    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table->verticalHeader()->setVisible(false);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setMinimumHeight(320);
table->setMaximumHeight(330);
table->verticalHeader()->setDefaultSectionSize(30);

    table->setStyleSheet(
        "QTableWidget {"
        "background-color: #202D43;"
        "color: white;"
        "gridline-color: #35435A;"
        "border: none;"
        "border-radius: 8px;"
        "}"
        "QHeaderView::section {"
        "background-color: #263750;"
        "color: #38BDB0;"
        "padding: 10px;"
        "border: none;"
        "font-weight: bold;"
        "}"
    );

    contentLayout->addWidget(table);

    // Emergency Notice

    QFrame *alert = new QFrame;
    alert->setStyleSheet(
        "background-color: #422B38;"
        "border-radius: 10px;"
    );

    QVBoxLayout *alertLayout = new QVBoxLayout(alert);

    QLabel *alertTitle = new QLabel("EMERGENCY RESPONSE NOTICE");
    alertTitle->setStyleSheet(
        "color: #FF8585; font-size: 15px; font-weight: bold;"
    );

    QLabel *alertText = new QLabel(
        "Monitor critical incidents and ensure emergency vehicles "
        "are assigned when required."
    );

    alertText->setWordWrap(true);
    alertText->setStyleSheet("color: #E7DCE2; font-size: 13px;");

    alertLayout->addWidget(alertTitle);
    alertLayout->addWidget(alertText);

    contentLayout->addWidget(alert);
    contentLayout->addStretch();

    mainLayout->addWidget(sidebar);
    mainLayout->addWidget(content);

    // Refresh Dashboard

    auto refreshDashboard = [&]() {

        const Incident *incidents = getIncidents();
        int totalIncidents = getIncidentCount();

        const Vehicle *vehicles = getVehicles();
        int totalVehicles = getVehicleCount();

        int activeIncidents = 0;
        int availableVehicles = 0;
        int assignedVehicles = 0;

        for (int i = 0; i < totalIncidents; i++) {
            if (incidents[i].status != RESOLVED)
                activeIncidents++;
        }

        for (int i = 0; i < totalVehicles; i++) {
            if (vehicles[i].status == AVAILABLE)
                availableVehicles++;
            else
                assignedVehicles++;
        }

        totalValue->setText(QString::number(totalIncidents));
        activeValue->setText(QString::number(activeIncidents));
        availableValue->setText(QString::number(availableVehicles));
        assignedValue->setText(QString::number(assignedVehicles));

        table->setRowCount(totalIncidents);

        for (int i = 0; i < totalIncidents; i++) {

            table->setItem(i, 0,
                new QTableWidgetItem(QString::number(incidents[i].id)));

            table->setItem(i, 1,
                new QTableWidgetItem(
                    QString::fromStdString(incidents[i].type)));

            table->setItem(i, 2,
                new QTableWidgetItem(
                    QString::fromStdString(incidents[i].location)));

            table->setItem(i, 3,
                new QTableWidgetItem(
                    QString::fromStdString(
                        getPriorityName(incidents[i].priority))));

            table->setItem(i, 4,
                new QTableWidgetItem(
                    QString::fromStdString(
                        getStatusName(incidents[i].status))));
        }
    };
    // Get selected incident ID from dashboard table

    auto getSelectedIncidentId = [&]() -> int {

        int row = table->currentRow();

        if (row < 0 || !table->item(row, 0)) {
            QMessageBox::warning(
                &window,
                "No Incident Selected",
                "Please select an incident from the table first."
            );

            return -1;
        }

        return table->item(row, 0)->text().toInt();
    };
    // Load saved data

    loadIncidents();
    loadVehicles();
    loadAlerts();

    refreshDashboard();

    // Add Incident Form

    QObject::connect(incidentButton, &QPushButton::clicked, [&]() {

        QDialog dialog(&window);
        dialog.setWindowTitle("Add New Incident");
        dialog.resize(420, 400);

        QVBoxLayout *dialogLayout = new QVBoxLayout(&dialog);
        QFormLayout *form = new QFormLayout;

        QLineEdit *typeInput = new QLineEdit;
        QLineEdit *locationInput = new QLineEdit;
        QTextEdit *descriptionInput = new QTextEdit;

        QComboBox *priorityInput = new QComboBox;
        priorityInput->addItems(
            {"Critical", "High", "Medium", "Low"}
        );

        form->addRow("Incident Type:", typeInput);
        form->addRow("Location:", locationInput);
        form->addRow("Description:", descriptionInput);
        form->addRow("Priority:", priorityInput);

        dialogLayout->addLayout(form);

        QDialogButtonBox *buttons = new QDialogButtonBox(
            QDialogButtonBox::Save | QDialogButtonBox::Cancel
        );

        dialogLayout->addWidget(buttons);

        QObject::connect(
            buttons, &QDialogButtonBox::rejected,
            &dialog, &QDialog::reject
        );

        QObject::connect(
            buttons, &QDialogButtonBox::accepted,
            [&]() {

                if (typeInput->text().trimmed().isEmpty() ||
                    locationInput->text().trimmed().isEmpty() ||
                    descriptionInput->toPlainText().trimmed().isEmpty()) {

                    QMessageBox::warning(
                        &dialog,
                        "Missing Information",
                        "Please fill in all incident details."
                    );

                    return;
                }

                Incident item;

                item.type = typeInput->text().trimmed().toStdString();
                item.location = locationInput->text().trimmed().toStdString();

                item.description =
                    descriptionInput->toPlainText().trimmed().toStdString();

                item.priority = static_cast<Priority>(
                    priorityInput->currentIndex() + 1
                );

                item.status = PENDING;

                if (addIncidentRecord(item)) {

                    const Incident *savedIncidents = getIncidents();
                    int count = getIncidentCount();
                    int incidentId = savedIncidents[count - 1].id;

                    // Automatically create an alert for critical incidents

                    if (item.priority == CRITICAL) {

                        int newAlertId = 1;

                        for (const auto &a : alerts) {
                            if (a.id >= newAlertId)
                                newAlertId = a.id + 1;
                        }

                        Alert newAlert;

                        newAlert.id = newAlertId;
                        newAlert.incidentId = incidentId;
                        newAlert.type =
                            QString::fromStdString(item.type);
                        newAlert.severity = "Critical";
                        newAlert.location =
                            QString::fromStdString(item.location);
                        newAlert.description =
                            QString::fromStdString(item.description);
                        newAlert.status = "Active";
                        newAlert.date =
                            QDateTime::currentDateTime().toString(
                                "dd-MM-yyyy hh:mm AP"
                            );

                        alerts.push_back(newAlert);
                        saveAlerts();

                        QMessageBox::information(
                            &dialog,
                            "Emergency Alert Created",
                            "Critical incident registered successfully.\n"
                            "An emergency alert has also been generated."
                        );
                    }
                    else {
                        QMessageBox::information(
                            &dialog,
                            "Success",
                            "Incident added successfully!"
                        );
                    }

                    refreshDashboard();
                    dialog.accept();
                }
                else {
                    QMessageBox::warning(
                        &dialog,
                        "Error",
                        "Incident limit reached!"
                    );
                }
            }
        );

        dialog.exec();
    });

    // Dashboard Button

    QObject::connect(dashboardButton, &QPushButton::clicked, [&]() {
        heading->setText("Dashboard Overview");
    });
  
// FCFS Scheduling


// Priority Scheduling

QObject::connect(priorityButton, &QPushButton::clicked, [&]() {

    Incident processedIncident;

    if (processNextPriority(processedIncident)) {

        refreshDashboard();

        QMessageBox::information(
            &window,
            "Priority Scheduling",
            QString::fromStdString(
                "Incident ID: " + to_string(processedIncident.id) +
                "\nType: " + processedIncident.type +
                "\nPriority: " + getPriorityName(processedIncident.priority) +
                "\nLocation: " + processedIncident.location +
                "\nStatus: In Progress"
            )
        );
    }
    else {
        QMessageBox::information(
            &window,
            "Priority Scheduling",
            "No pending incidents available!"
        );
    }
});

// Complete Incident

QObject::connect(completeButton, &QPushButton::clicked, [&]() {

    int id = getSelectedIncidentId();

    if (id == -1)
        return;

    const Incident* incidents = getIncidents();
    int count = getIncidentCount();

    for (int i = 0; i < count; i++) {

        if (incidents[i].id == id) {

            if (incidents[i].status != IN_PROGRESS) {

                QMessageBox::warning(
                    &window,
                    "Invalid Status",
                    "Only In Progress incidents can be completed."
                );

                return;
            }

            if (updateIncidentStatusById(id, RESOLVED)) {

                refreshDashboard();

                QMessageBox::information(
                    &window,
                    "Incident Completed",
                    "Incident #" + QString::number(id) +
                    " has been successfully resolved."
                );
            }

            return;
        }
    }
});


 // Run Incident Worker

QObject::connect(processButton, &QPushButton::clicked, [&]() {

    int id = getSelectedIncidentId();

    if (id == -1)
        return;

    const Incident* incidents = getIncidents();
    int count = getIncidentCount();

    for (int i = 0; i < count; i++) {

        if (incidents[i].id == id) {

            bool result = runIncidentWorker(incidents[i]);

            if (result) {

                QMessageBox::information(
                    &window,
                    "Worker Process",
                    "Incident #" + QString::number(id) +
                    "\n\nChild process created successfully."
                    "\nExecution completed."
                    "\nChild process reaped using waitpid()."
                );
            }
            else {

                QMessageBox::warning(
                    &window,
                    "Process Error",
                    "Failed to execute incident worker."
                );
            }

            return;
        }
    }
});


// Send Incident to Fleet Dispatcher through FIFO

QObject::connect(dispatchButton, &QPushButton::clicked, [&]() {

    int id = getSelectedIncidentId();

    if (id == -1)
        return;

    const Incident* incidents = getIncidents();
    int count = getIncidentCount();

    for (int i = 0; i < count; i++) {

        if (incidents[i].id == id) {

            if (sendIncidentToFleet(incidents[i])) {

                QMessageBox::information(
                    &window,
                    "Fleet Dispatch",
                    "Incident #" + QString::number(id) +
                    " successfully sent to Fleet Dispatcher!"
                );

            } else {

                QMessageBox::warning(
                    &window,
                    "Fleet Dispatcher Offline",
                    "Start the Fleet Dispatcher receiver first."
                );
            }

            return;
        }
    }
});

    // Fleet Management

    QObject::connect(fleetButton, &QPushButton::clicked, [&]() {

        QDialog fleetDialog(&window);
        fleetDialog.setWindowTitle("Fleet Management");
        fleetDialog.resize(400, 300);

        QVBoxLayout *layout = new QVBoxLayout(&fleetDialog);

        QLabel *title = new QLabel("FLEET MANAGEMENT");
        title->setStyleSheet(
            "color: #38BDB0; font-size: 20px; font-weight: bold;"
        );

        QPushButton *addButton = new QPushButton("Add Vehicle");
        QPushButton *viewButton = new QPushButton("View Vehicles");
        QPushButton *assignButton = new QPushButton("Assign Vehicle");
        QPushButton *releaseButton = new QPushButton("Release Vehicle");

        layout->addWidget(title);
        layout->addWidget(addButton);
        layout->addWidget(viewButton);
        layout->addWidget(assignButton);
        layout->addWidget(releaseButton);

        // Add Vehicle

        QObject::connect(addButton, &QPushButton::clicked, [&]() {

            QDialog addDialog(&fleetDialog);
            addDialog.setWindowTitle("Add Vehicle");

            QVBoxLayout *addLayout = new QVBoxLayout(&addDialog);
            QFormLayout *form = new QFormLayout;

            QLineEdit *typeInput = new QLineEdit;
            QLineEdit *locationInput = new QLineEdit;

            form->addRow("Vehicle Type:", typeInput);
            form->addRow("Location:", locationInput);

            addLayout->addLayout(form);

            QDialogButtonBox *buttons = new QDialogButtonBox(
                QDialogButtonBox::Save | QDialogButtonBox::Cancel
            );

            addLayout->addWidget(buttons);

            QObject::connect(
                buttons, &QDialogButtonBox::rejected,
                &addDialog, &QDialog::reject
            );

            QObject::connect(buttons, &QDialogButtonBox::accepted, [&]() {

                if (typeInput->text().trimmed().isEmpty() ||
                    locationInput->text().trimmed().isEmpty()) {

                    QMessageBox::warning(
                        &addDialog, "Error", "Please fill in all fields."
                    );

                    return;
                }

                Vehicle v;

                v.type = typeInput->text().trimmed().toStdString();
                v.location = locationInput->text().trimmed().toStdString();

                if (addVehicleRecord(v)) {

                    refreshDashboard();

                    QMessageBox::information(
                        &addDialog, "Success",
                        "Vehicle added successfully!"
                    );

                    addDialog.accept();
                }
                else {
                    QMessageBox::warning(
                        &addDialog, "Error", "Vehicle limit reached!"
                    );
                }
            });

            addDialog.exec();
        });

        // View Vehicles

        QObject::connect(viewButton, &QPushButton::clicked, [&]() {

            QDialog viewDialog(&fleetDialog);
            viewDialog.setWindowTitle("Registered Vehicles");
            viewDialog.resize(600, 350);

            QVBoxLayout *viewLayout = new QVBoxLayout(&viewDialog);

            const Vehicle *vehicles = getVehicles();
            int count = getVehicleCount();

            QTableWidget *vehicleTable = new QTableWidget(count, 4);

            vehicleTable->setHorizontalHeaderLabels(
                {"ID", "Type", "Location", "Status"}
            );

            for (int i = 0; i < count; i++) {

                vehicleTable->setItem(
                    i, 0,
                    new QTableWidgetItem(QString::number(vehicles[i].id))
                );

                vehicleTable->setItem(
                    i, 1,
                    new QTableWidgetItem(
                        QString::fromStdString(vehicles[i].type))
                );

                vehicleTable->setItem(
                    i, 2,
                    new QTableWidgetItem(
                        QString::fromStdString(vehicles[i].location))
                );

                QString status = vehicles[i].status == AVAILABLE
                    ? "Available" : "Assigned";

                vehicleTable->setItem(
                    i, 3, new QTableWidgetItem(status)
                );
            }

            vehicleTable->horizontalHeader()->setSectionResizeMode(
                QHeaderView::Stretch
            );

            vehicleTable->verticalHeader()->setVisible(false);

            vehicleTable->setEditTriggers(
                QAbstractItemView::NoEditTriggers
            );

            viewLayout->addWidget(vehicleTable);
            viewDialog.exec();
        });

        // Assign Vehicle

        QObject::connect(assignButton, &QPushButton::clicked, [&]() {

            if (getVehicleCount() == 0) {
                QMessageBox::warning(
                    &fleetDialog, "Error", "No vehicles available."
                );

                return;
            }

            if (getIncidentCount() == 0) {
                QMessageBox::warning(
                    &fleetDialog, "Error", "No incidents registered."
                );

                return;
            }

            int vehicleId = QInputDialog::getInt(
                &fleetDialog,
                "Assign Vehicle",
                "Enter Vehicle ID:",
                1, 1, getVehicleCount(), 1
            );

            int incidentId = QInputDialog::getInt(
                &fleetDialog,
                "Assign Vehicle",
                "Enter Incident ID:",
                1, 1, getIncidentCount(), 1
            );

            if (assignVehicleRecord(vehicleId, incidentId)) {

                refreshDashboard();

                QMessageBox::information(
                    &fleetDialog, "Success",
                    "Vehicle assigned successfully!"
                );
            }
            else {
                QMessageBox::warning(
                    &fleetDialog, "Error",
                    "Assignment failed. Check vehicle and incident IDs."
                );
            }
        });

        // Release Vehicle

        QObject::connect(releaseButton, &QPushButton::clicked, [&]() {

            if (getVehicleCount() == 0) {
                QMessageBox::warning(
                    &fleetDialog, "Error", "No vehicles registered."
                );

                return;
            }

            int vehicleId = QInputDialog::getInt(
                &fleetDialog,
                "Release Vehicle",
                "Enter Vehicle ID:",
                1, 1, getVehicleCount(), 1
            );

            if (releaseVehicleRecord(vehicleId)) {

                refreshDashboard();

                QMessageBox::information(
                    &fleetDialog, "Success",
                    "Vehicle released successfully!"
                );
            }
            else {
                QMessageBox::warning(
                    &fleetDialog, "Error",
                    "Release failed. Check vehicle ID and status."
                );
            }
        });

        fleetDialog.exec();
    });

    // Emergency Alerts

    QObject::connect(alertButton, &QPushButton::clicked, [&]() {

        QDialog alertDialog(&window);
        alertDialog.setWindowTitle("Emergency Alerts Management");
        alertDialog.resize(1000, 550);

        QVBoxLayout *layout = new QVBoxLayout(&alertDialog);

        QLabel *title = new QLabel("EMERGENCY ALERTS");
        title->setStyleSheet(
            "color: #38BDB0; font-size: 21px; font-weight: bold;"
        );

        layout->addWidget(title);

        QTableWidget *alertTable = new QTableWidget(0, 8);

        alertTable->setHorizontalHeaderLabels({
            "Alert ID", "Incident ID", "Type", "Severity",
            "Location", "Status", "Date", "Description"
        });

        alertTable->horizontalHeader()->setSectionResizeMode(
            QHeaderView::Stretch
        );

        alertTable->verticalHeader()->setVisible(false);

        alertTable->setEditTriggers(
            QAbstractItemView::NoEditTriggers
        );

        alertTable->setSelectionBehavior(
            QAbstractItemView::SelectRows
        );

        alertTable->setSelectionMode(
            QAbstractItemView::SingleSelection
        );

        layout->addWidget(alertTable);

        // Refresh Alert Table

        auto refreshAlerts = [&]() {

            alertTable->setRowCount(
                static_cast<int>(alerts.size())
            );

            for (int i = 0; i < static_cast<int>(alerts.size()); i++) {

                const Alert &a = alerts[i];

                alertTable->setItem(i, 0,
                    new QTableWidgetItem(QString::number(a.id)));

                alertTable->setItem(i, 1,
                    new QTableWidgetItem(
                        a.incidentId == 0 ? "Manual" :
                        QString::number(a.incidentId)));

                alertTable->setItem(i, 2,
                    new QTableWidgetItem(a.type));

                alertTable->setItem(i, 3,
                    new QTableWidgetItem(a.severity));

                alertTable->setItem(i, 4,
                    new QTableWidgetItem(a.location));

                alertTable->setItem(i, 5,
                    new QTableWidgetItem(a.status));

                alertTable->setItem(i, 6,
                    new QTableWidgetItem(a.date));

                alertTable->setItem(i, 7,
                    new QTableWidgetItem(a.description));
            }
        };

        QPushButton *addAlertButton = new QPushButton("Create Alert");

        QPushButton *resolveButton =
            new QPushButton("Resolve Selected Alert");

        QPushButton *closeButton = new QPushButton("Close");

        QHBoxLayout *buttons = new QHBoxLayout;

        buttons->addWidget(addAlertButton);
        buttons->addWidget(resolveButton);
        buttons->addStretch();
        buttons->addWidget(closeButton);

        layout->addLayout(buttons);

        refreshAlerts();

        // Create Alert

        QObject::connect(
            addAlertButton, &QPushButton::clicked, [&]() {

            QDialog createDialog(&alertDialog);

            createDialog.setWindowTitle("Create Emergency Alert");
            createDialog.resize(440, 390);

            QVBoxLayout *createLayout =
                new QVBoxLayout(&createDialog);

            QFormLayout *form = new QFormLayout;

            QComboBox *typeInput = new QComboBox;

            typeInput->addItems({
                "Flood",
                "Fire",
                "Earthquake",
                "Landslide",
                "Storm",
                "Other"
            });

            QComboBox *severityInput = new QComboBox;

            severityInput->addItems({
                "Critical",
                "High",
                "Medium",
                "Low"
            });

            QLineEdit *locationInput = new QLineEdit;

            QTextEdit *descriptionInput = new QTextEdit;
            descriptionInput->setMaximumHeight(110);

            form->addRow("Disaster Type:", typeInput);
            form->addRow("Severity:", severityInput);
            form->addRow("Affected Location:", locationInput);
            form->addRow("Description:", descriptionInput);

            createLayout->addLayout(form);

            QDialogButtonBox *saveButtons = new QDialogButtonBox(
                QDialogButtonBox::Save |
                QDialogButtonBox::Cancel
            );

            createLayout->addWidget(saveButtons);

            QObject::connect(
                saveButtons,
                &QDialogButtonBox::rejected,
                &createDialog,
                &QDialog::reject
            );

            QObject::connect(
                saveButtons,
                &QDialogButtonBox::accepted,
                [&]() {

                if (locationInput->text().trimmed().isEmpty() ||
                    descriptionInput->toPlainText().trimmed().isEmpty()) {

                    QMessageBox::warning(
                        &createDialog,
                        "Missing Information",
                        "Please enter the affected location and description."
                    );

                    return;
                }

                int newId = 1;

                for (const auto &a : alerts) {
                    if (a.id >= newId)
                        newId = a.id + 1;
                }

                Alert newAlert;

                newAlert.id = newId;
                newAlert.incidentId = 0;

                newAlert.type = typeInput->currentText();

                newAlert.severity = severityInput->currentText();

                newAlert.location =
                    locationInput->text().trimmed();

                newAlert.description =
                    descriptionInput->toPlainText().trimmed();

                newAlert.status = "Active";

                newAlert.date =
                    QDateTime::currentDateTime().toString(
                        "dd-MM-yyyy hh:mm AP"
                    );

                alerts.push_back(newAlert);

                saveAlerts();
                refreshAlerts();

                QMessageBox::information(
                    &createDialog,
                    "Success",
                    "Emergency alert created successfully."
                );

                createDialog.accept();
            });

            createDialog.exec();
        });

        // Resolve Alert

        QObject::connect(
            resolveButton, &QPushButton::clicked, [&]() {

            int row = alertTable->currentRow();

            if (row < 0 || !alertTable->item(row, 0)) {

                QMessageBox::warning(
                    &alertDialog,
                    "No Selection",
                    "Please select an alert first."
                );

                return;
            }

            int alertId =
                alertTable->item(row, 0)->text().toInt();

            for (auto &a : alerts) {

                if (a.id == alertId) {

                    if (a.status == "Resolved") {

                        QMessageBox::information(
                            &alertDialog,
                            "Information",
                            "This alert is already resolved."
                        );

                        return;
                    }

                    a.status = "Resolved";

                    saveAlerts();
                    refreshAlerts();

                    QMessageBox::information(
                        &alertDialog,
                        "Success",
                        "Alert marked as resolved."
                    );

                    return;
                }
            }
        });

        QObject::connect(
            closeButton,
            &QPushButton::clicked,
            &alertDialog,
            &QDialog::accept
        );

        alertDialog.exec();
    });

    window.show();

    return app.exec();
}
