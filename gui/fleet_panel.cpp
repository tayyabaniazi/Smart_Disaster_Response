#include "fleet_panel.h"
#include "../fleet/fleet.h"
#include "../incident/incident.h"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>

namespace {
QFrame* makeFleetCard(const QString& title, const QString& color, QLabel*& valLabel) {
    QFrame* card = new QFrame;
    card->setStyleSheet("QFrame { background-color: #18243C; border: 1px solid #253657; border-radius: 10px; }");
    QVBoxLayout* lay = new QVBoxLayout(card);
    lay->setContentsMargins(16, 12, 16, 12);
    QLabel* t = new QLabel(title);
    t->setStyleSheet("color: #94A3B8; font-size: 11px; font-weight: bold; border: none;");
    valLabel = new QLabel("0");
    valLabel->setStyleSheet("color: " + color + "; font-size: 24px; font-weight: bold; border: none;");
    lay->addWidget(t);
    lay->addWidget(valLabel);
    return card;
}
}  // namespace

FleetPanel::FleetPanel(std::function<void()> onDataChanged, QWidget* parent)
    : QWidget(parent), onDataChanged_(std::move(onDataChanged)) {
    QVBoxLayout* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(16);

    QHBoxLayout* cards = new QHBoxLayout;
    cards->setSpacing(14);
    cards->addWidget(makeFleetCard("TOTAL VEHICLES", "#38BDB0", totalLabel_));
    cards->addWidget(makeFleetCard("AVAILABLE", "#10B981", availLabel_));
    cards->addWidget(makeFleetCard("ASSIGNED", "#EF4444", assignedLabel_));
    root->addLayout(cards);

    QHBoxLayout* actions = new QHBoxLayout;
    QPushButton* addBtn = new QPushButton("+ Add Vehicle");
    QPushButton* assignBtn = new QPushButton("Assign Selected Vehicle");
    QPushButton* releaseBtn = new QPushButton("Release Selected Vehicle");
    addBtn->setStyleSheet("background-color: #0D9488; color: white; padding: 9px 16px; border-radius: 6px; font-weight: bold;");
    assignBtn->setStyleSheet("background-color: #2563EB; color: white; padding: 9px 16px; border-radius: 6px; font-weight: bold;");
    releaseBtn->setStyleSheet("background-color: #D97706; color: white; padding: 9px 16px; border-radius: 6px; font-weight: bold;");

    actions->addWidget(addBtn);
    actions->addWidget(assignBtn);
    actions->addWidget(releaseBtn);
    actions->addStretch();
    root->addLayout(actions);

    vehicleTable_ = new QTableWidget(0, 5);
    vehicleTable_->setHorizontalHeaderLabels({"Vehicle ID", "Type", "Location", "Status", "Assigned Incident ID"});
    vehicleTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    vehicleTable_->verticalHeader()->setVisible(false);
    vehicleTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    vehicleTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    vehicleTable_->setSelectionMode(QAbstractItemView::SingleSelection);
    root->addWidget(vehicleTable_);

    QObject::connect(addBtn, &QPushButton::clicked, [this]() {
        QDialog dlg(this);
        dlg.setWindowTitle("Register Rescue Vehicle");
        dlg.resize(380, 210);
        QVBoxLayout* lay = new QVBoxLayout(&dlg);
        QFormLayout* form = new QFormLayout;
        QComboBox* typeBox = new QComboBox;
        typeBox->setEditable(true);
        typeBox->addItems({"Ambulance", "Fire Truck", "Rescue Vehicle", "Police Vehicle", "Disaster Response Unit"});
        QLineEdit* locInput = new QLineEdit;
        form->addRow("Vehicle Type:", typeBox);
        form->addRow("Station / Location:", locInput);
        lay->addLayout(form);

        QDialogButtonBox* btns = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
        lay->addWidget(btns);
        QObject::connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        QObject::connect(btns, &QDialogButtonBox::accepted, [&]() {
            if (typeBox->currentText().trimmed().isEmpty() || locInput->text().trimmed().isEmpty()) {
                QMessageBox::warning(&dlg, "Validation Error", "Vehicle type and location are required.");
                return;
            }
            Vehicle v;
            v.type = typeBox->currentText().trimmed().toStdString();
            v.location = locInput->text().trimmed().toStdString();
            if (addVehicleRecord(v)) {
                refresh();
                if (onDataChanged_) onDataChanged_();
                dlg.accept();
            } else {
                QMessageBox::warning(&dlg, "Error", "Could not add vehicle.");
            }
        });
        dlg.exec();
    });

    QObject::connect(assignBtn, &QPushButton::clicked, [this]() {
        int row = vehicleTable_->currentRow();
        if (row < 0 || !vehicleTable_->item(row, 0)) {
            QMessageBox::information(this, "Select Vehicle", "Please select a vehicle row first.");
            return;
        }
        if (getIncidentCount() == 0) {
            QMessageBox::warning(this, "No Incidents", "No registered incidents exist to assign.");
            return;
        }
        int vid = vehicleTable_->item(row, 0)->text().toInt();
        bool ok = false;
        int iid = QInputDialog::getInt(this, "Assign Vehicle", "Enter Incident ID:", 1, 1, 9999, 1, &ok);
        if (!ok) return;

        if (assignVehicleRecord(vid, iid)) {
            refresh();
            if (onDataChanged_) onDataChanged_();
        } else {
            QMessageBox::warning(this, "Assignment Failed",
                                 "Vehicle may already be assigned or Incident ID is invalid.");
        }
    });

    QObject::connect(releaseBtn, &QPushButton::clicked, [this]() {
        int row = vehicleTable_->currentRow();
        if (row < 0 || !vehicleTable_->item(row, 0)) {
            QMessageBox::information(this, "Select Vehicle", "Please select a vehicle row first.");
            return;
        }
        int vid = vehicleTable_->item(row, 0)->text().toInt();
        if (releaseVehicleRecord(vid)) {
            refresh();
            if (onDataChanged_) onDataChanged_();
        } else {
            QMessageBox::warning(this, "Release Failed", "Selected vehicle is already available.");
        }
    });

    refresh();
}

void FleetPanel::refresh() {
    const Vehicle* vehicles = getVehicles();
    int count = getVehicleCount();
    int avail = 0, assigned = 0;

    vehicleTable_->setRowCount(count);
    for (int i = 0; i < count; i++) {
        if (vehicles[i].status == AVAILABLE) avail++;
        else assigned++;

        vehicleTable_->setItem(i, 0, new QTableWidgetItem(QString::number(vehicles[i].id)));
        vehicleTable_->setItem(i, 1, new QTableWidgetItem(QString::fromStdString(vehicles[i].type)));
        vehicleTable_->setItem(i, 2, new QTableWidgetItem(QString::fromStdString(vehicles[i].location)));

        auto* stItem = new QTableWidgetItem(vehicles[i].status == AVAILABLE ? "Available" : "Assigned");
        stItem->setForeground(vehicles[i].status == AVAILABLE ? QColor("#10B981") : QColor("#EF4444"));
        vehicleTable_->setItem(i, 3, stItem);

        vehicleTable_->setItem(i, 4, new QTableWidgetItem(
            vehicles[i].incidentId > 0 ? QString::number(vehicles[i].incidentId) : "-"
        ));
    }

    totalLabel_->setText(QString::number(count));
    availLabel_->setText(QString::number(avail));
    assignedLabel_->setText(QString::number(assigned));
}
