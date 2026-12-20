#include "auth_admin_panel.h"
#include "../coordination/agency_coordinator.h"
#include "../security/auth_manager.h"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSplitter>
#include <QTabWidget>
#include <QVBoxLayout>

namespace {
QPushButton* secBtn(const QString& txt, const QString& bg) {
    QPushButton* b = new QPushButton(txt);
    b->setCursor(Qt::PointingHandCursor);
    b->setStyleSheet("background-color: " + bg + "; color: white; padding: 7px 12px; border-radius: 6px; font-weight: bold;");
    return b;
}

void initSecTable(QTableWidget* t) {
    t->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    t->verticalHeader()->setVisible(false);
    t->verticalHeader()->setDefaultSectionSize(26);
    t->setEditTriggers(QAbstractItemView::NoEditTriggers);
    t->setSelectionBehavior(QAbstractItemView::SelectRows);
    t->setSelectionMode(QAbstractItemView::SingleSelection);
}
}  // namespace

AuthAdminPanel::AuthAdminPanel(std::function<void()> onSessionChanged, QWidget* parent)
    : QWidget(parent), onSessionChanged_(std::move(onSessionChanged)) {
    QVBoxLayout* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(10);

    QHBoxLayout* bar = new QHBoxLayout;
    currentSessionLabel_ = new QLabel;
    currentSessionLabel_->setStyleSheet("color: #38BDB0; font-weight: bold;");
    QPushButton* addUserBtn = secBtn("+ Create User", "#0D9488");
    QPushButton* toggleUserBtn = secBtn("Enable / Disable Selected User", "#D97706");
    QPushButton* addAgencyBtn = secBtn("+ Configure Agency", "#2563EB");
    QPushButton* switchUserBtn = secBtn("Switch Account / Login", "#7C3AED");

    bar->addWidget(currentSessionLabel_, 1);
    bar->addWidget(addUserBtn);
    bar->addWidget(toggleUserBtn);
    bar->addWidget(addAgencyBtn);
    bar->addWidget(switchUserBtn);
    root->addLayout(bar);

    QTabWidget* tabs = new QTabWidget;
    tabs->setStyleSheet(
        "QTabWidget::pane { border: 1px solid #263754; border-radius: 6px; background: #111A2E; }"
        "QTabBar::tab { background: #18243C; color: #94A3B8; padding: 8px 16px; border-top-left-radius: 6px; border-top-right-radius: 6px; }"
        "QTabBar::tab:selected { background: #0F766E; color: white; font-weight: bold; }"
    );

    usersTable_ = new QTableWidget(0, 6);
    usersTable_->setHorizontalHeaderLabels({"ID", "Username", "Email", "Role", "Agency", "Account Status"});
    initSecTable(usersTable_);
    tabs->addTab(usersTable_, "User Accounts & Roles");

    agenciesTable_ = new QTableWidget(0, 5);
    agenciesTable_->setHorizontalHeaderLabels({"Agency ID", "Name", "Type", "Contact", "Created"});
    initSecTable(agenciesTable_);
    tabs->addTab(agenciesTable_, "Configured Agencies");

    auditTable_ = new QTableWidget(0, 7);
    auditTable_->setHorizontalHeaderLabels({"Timestamp", "User", "Role", "Agency", "Action", "Target Record", "Result"});
    initSecTable(auditTable_);
    tabs->addTab(auditTable_, "Immutable Audit Log");

    root->addWidget(tabs, 1);

    QObject::connect(addUserBtn, &QPushButton::clicked, [this]() {
        if (!AuthManager::instance().hasPermission("manage_users")) {
            QMessageBox::warning(this, "Permission Denied", "Only SUPER_ADMIN can create user accounts.");
            return;
        }
        QDialog dlg(this);
        dlg.setWindowTitle("Create User Account");
        dlg.resize(400, 290);
        QVBoxLayout* lay = new QVBoxLayout(&dlg);
        QFormLayout* form = new QFormLayout;
        QLineEdit* uIn = new QLineEdit;
        QLineEdit* eIn = new QLineEdit;
        QLineEdit* pIn = new QLineEdit; pIn->setEchoMode(QLineEdit::Password);
        QLineEdit* cpIn = new QLineEdit; cpIn->setEchoMode(QLineEdit::Password);
        QComboBox* roleBox = new QComboBox;
        roleBox->addItems({"SUPER_ADMIN", "EMERGENCY_COMMANDER", "INCIDENT_MANAGER", "FLEET_DISPATCHER", "AGENCY_OPERATOR", "ANALYST", "VIEWER", "RESOURCE_MANAGER", "SHELTER_MANAGER"});
        QComboBox* agBox = new QComboBox;
        for (const auto& a : AgencyCoordinator::instance().listAgencies()) {
            agBox->addItem(QString::fromStdString(a.agencyId));
        }
        form->addRow("Username:", uIn);
        form->addRow("Email:", eIn);
        form->addRow("Password:", pIn);
        form->addRow("Confirm Password:", cpIn);
        form->addRow("Role:", roleBox);
        form->addRow("Agency:", agBox);
        lay->addLayout(form);
        QDialogButtonBox* btns = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
        lay->addWidget(btns);
        QObject::connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        QObject::connect(btns, &QDialogButtonBox::accepted, [&]() {
            std::string err;
            if (AuthManager::instance().createUser(
                    uIn->text().toStdString(), eIn->text().toStdString(),
                    pIn->text().toStdString(), cpIn->text().toStdString(),
                    AuthManager::stringToRole(roleBox->currentText().toStdString()),
                    agBox->currentText().toStdString(), err)) {
                refresh();
                dlg.accept();
            } else {
                QMessageBox::warning(&dlg, "Validation / Permission Error", QString::fromStdString(err));
            }
        });
        dlg.exec();
    });

    QObject::connect(toggleUserBtn, &QPushButton::clicked, [this]() {
        int r = usersTable_->currentRow();
        if (r < 0 || !usersTable_->item(r, 0)) return;
        int uid = usersTable_->item(r, 0)->text().toInt();
        bool isCurActive = usersTable_->item(r, 5)->text() == "Active";
        std::string err;
        if (AuthManager::instance().setUserActive(uid, !isCurActive, err)) {
            refresh();
        } else {
            QMessageBox::warning(this, "Error", QString::fromStdString(err));
        }
    });

    QObject::connect(addAgencyBtn, &QPushButton::clicked, [this]() {
        if (!AuthManager::instance().hasPermission("manage_agencies")) {
            QMessageBox::warning(this, "Permission Denied", "Only SUPER_ADMIN can configure agencies.");
            return;
        }
        QDialog dlg(this);
        dlg.setWindowTitle("Configure Emergency Agency");
        dlg.resize(400, 220);
        QVBoxLayout* lay = new QVBoxLayout(&dlg);
        QFormLayout* form = new QFormLayout;
        QLineEdit* idIn = new QLineEdit;
        QLineEdit* nmIn = new QLineEdit;
        QComboBox* tpBox = new QComboBox;
        tpBox->addItems({"Rescue Services", "Ambulance Services", "Fire & Rescue", "Police", "Hospitals", "Disaster Management Authority", "Shelter & Relief"});
        QLineEdit* ctIn = new QLineEdit;
        form->addRow("Agency ID:", idIn);
        form->addRow("Agency Name:", nmIn);
        form->addRow("Category:", tpBox);
        form->addRow("Contact:", ctIn);
        lay->addLayout(form);
        QDialogButtonBox* btns = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
        lay->addWidget(btns);
        QObject::connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        QObject::connect(btns, &QDialogButtonBox::accepted, [&]() {
            std::string err;
            if (AgencyCoordinator::instance().createAgency(
                    idIn->text().toStdString(), nmIn->text().toStdString(),
                    tpBox->currentText().toStdString(), ctIn->text().toStdString(), err)) {
                refresh();
                dlg.accept();
            } else {
                QMessageBox::warning(&dlg, "Validation / Error", QString::fromStdString(err));
            }
        });
        dlg.exec();
    });

    QObject::connect(switchUserBtn, &QPushButton::clicked, [this]() {
        QDialog dlg(this);
        dlg.setWindowTitle("EOC Operator Authentication");
        dlg.resize(360, 190);
        QVBoxLayout* lay = new QVBoxLayout(&dlg);
        QFormLayout* form = new QFormLayout;
        QLineEdit* uIn = new QLineEdit;
        QLineEdit* pIn = new QLineEdit; pIn->setEchoMode(QLineEdit::Password);
        form->addRow("Username:", uIn);
        form->addRow("Password:", pIn);
        lay->addLayout(form);
        QLabel* hint = new QLabel("Demo seeded accounts: admin/Admin@1234, commander/Cmdr@1234, tayyaba/Tayyaba@123, natasha/Natasha@123, rescue_op/Rescue@123, viewer/Viewer@123");
        hint->setWordWrap(true);
        hint->setStyleSheet("color: #94A3B8; font-size: 10px;");
        lay->addWidget(hint);
        QDialogButtonBox* btns = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        lay->addWidget(btns);
        QObject::connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        QObject::connect(btns, &QDialogButtonBox::accepted, [&]() {
            std::string err;
            if (AuthManager::instance().login(uIn->text().toStdString(), pIn->text().toStdString(), err)) {
                refresh();
                if (onSessionChanged_) onSessionChanged_();
                dlg.accept();
            } else {
                QMessageBox::warning(&dlg, "Authentication Failed", QString::fromStdString(err));
            }
        });
        dlg.exec();
    });

    refresh();
}

void AuthAdminPanel::refresh() {
    auto u = AuthManager::instance().currentUser();
    currentSessionLabel_->setText(
        AuthManager::instance().isAuthenticated()
            ? QString("Signed in: %1 | Role: %2 | Agency: %3")
                  .arg(QString::fromStdString(u.username),
                       QString::fromStdString(AuthManager::roleToString(u.role)),
                       QString::fromStdString(u.agencyId))
            : "Not authenticated"
    );

    auto users = AuthManager::instance().listUsers();
    usersTable_->setRowCount(static_cast<int>(users.size()));
    for (int i = 0; i < static_cast<int>(users.size()); i++) {
        const auto& x = users[i];
        usersTable_->setItem(i, 0, new QTableWidgetItem(QString::number(x.id)));
        usersTable_->setItem(i, 1, new QTableWidgetItem(QString::fromStdString(x.username)));
        usersTable_->setItem(i, 2, new QTableWidgetItem(QString::fromStdString(x.email)));
        usersTable_->setItem(i, 3, new QTableWidgetItem(QString::fromStdString(AuthManager::roleToString(x.role))));
        usersTable_->setItem(i, 4, new QTableWidgetItem(QString::fromStdString(x.agencyId)));
        auto* st = new QTableWidgetItem(x.active ? "Active" : "Disabled");
        st->setForeground(x.active ? QColor("#10B981") : QColor("#EF4444"));
        usersTable_->setItem(i, 5, st);
    }

    auto ags = AgencyCoordinator::instance().listAgencies();
    agenciesTable_->setRowCount(static_cast<int>(ags.size()));
    for (int i = 0; i < static_cast<int>(ags.size()); i++) {
        const auto& a = ags[i];
        agenciesTable_->setItem(i, 0, new QTableWidgetItem(QString::fromStdString(a.agencyId)));
        agenciesTable_->setItem(i, 1, new QTableWidgetItem(QString::fromStdString(a.name)));
        agenciesTable_->setItem(i, 2, new QTableWidgetItem(QString::fromStdString(a.agencyType)));
        agenciesTable_->setItem(i, 3, new QTableWidgetItem(QString::fromStdString(a.contactInfo)));
        agenciesTable_->setItem(i, 4, new QTableWidgetItem(QString::fromStdString(a.createdAt)));
    }

    if (AuthManager::instance().hasPermission("view_audit_logs")) {
        auto logs = AuthManager::instance().getAuditLogs(150);
        auditTable_->setRowCount(static_cast<int>(logs.size()));
        for (int i = 0; i < static_cast<int>(logs.size()); i++) {
            const auto& l = logs[i];
            auditTable_->setItem(i, 0, new QTableWidgetItem(QString::fromStdString(l.timestamp)));
            auditTable_->setItem(i, 1, new QTableWidgetItem(QString::fromStdString(l.username)));
            auditTable_->setItem(i, 2, new QTableWidgetItem(QString::fromStdString(l.roleName)));
            auditTable_->setItem(i, 3, new QTableWidgetItem(QString::fromStdString(l.agencyId)));
            auditTable_->setItem(i, 4, new QTableWidgetItem(QString::fromStdString(l.action)));
            auditTable_->setItem(i, 5, new QTableWidgetItem(QString::fromStdString(l.affectedRecord)));
            auto* rItem = new QTableWidgetItem(QString::fromStdString(l.result));
            rItem->setForeground(l.result == "SUCCESS" ? QColor("#10B981") : QColor("#EF4444"));
            auditTable_->setItem(i, 6, rItem);
        }
    } else {
        auditTable_->setRowCount(1);
        auditTable_->setItem(0, 0, new QTableWidgetItem("-"));
        auditTable_->setItem(0, 4, new QTableWidgetItem("RESTRICTED"));
        auditTable_->setItem(0, 5, new QTableWidgetItem("Audit logs require COMMANDER, INCIDENT_MANAGER, or SUPER_ADMIN"));
    }
}
