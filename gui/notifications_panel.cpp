#include "notifications_panel.h"
#include "../notifications/notification_center.h"
#include "../security/auth_manager.h"

#include <QHBoxLayout>
#include <QHeaderView>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>

NotificationsPanel::NotificationsPanel(std::function<void()> onDataChanged, QWidget* parent)
    : QWidget(parent), onDataChanged_(std::move(onDataChanged)) {
    QVBoxLayout* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(10);

    QHBoxLayout* bar = new QHBoxLayout;
    unreadBadgeLabel_ = new QLabel("Unread: 0");
    unreadBadgeLabel_->setStyleSheet("color: #FBBF24; font-weight: bold;");
    unreadOnlyCheck_ = new QCheckBox("Unread Only");
    QPushButton* readBtn = new QPushButton("Mark Read");
    QPushButton* ackBtn = new QPushButton("Acknowledge Selected");
    readBtn->setStyleSheet("background-color: #2563EB; color: white; padding: 7px 12px; border-radius: 6px; font-weight: bold;");
    ackBtn->setStyleSheet("background-color: #059669; color: white; padding: 7px 12px; border-radius: 6px; font-weight: bold;");

    bar->addWidget(unreadBadgeLabel_);
    bar->addWidget(unreadOnlyCheck_);
    bar->addStretch();
    bar->addWidget(readBtn);
    bar->addWidget(ackBtn);
    root->addLayout(bar);

    table_ = new QTableWidget(0, 8);
    table_->setHorizontalHeaderLabels(
        {"ID", "Timestamp", "Severity", "Category", "Target Agency", "Title", "Message", "Status / Ack"}
    );
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table_->verticalHeader()->setVisible(false);
    table_->verticalHeader()->setDefaultSectionSize(28);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    root->addWidget(table_, 1);

    QObject::connect(unreadOnlyCheck_, &QCheckBox::toggled, [this](bool) { refresh(); });

    QObject::connect(readBtn, &QPushButton::clicked, [this]() {
        int r = table_->currentRow();
        if (r < 0 || !table_->item(r, 0)) return;
        long long id = table_->item(r, 0)->text().toLongLong();
        if (NotificationCenter::instance().markAsRead(id)) {
            refresh();
            if (onDataChanged_) onDataChanged_();
        }
    });

    QObject::connect(ackBtn, &QPushButton::clicked, [this]() {
        int r = table_->currentRow();
        if (r < 0 || !table_->item(r, 0)) return;
        long long id = table_->item(r, 0)->text().toLongLong();
        auto u = AuthManager::instance().currentUser();
        if (NotificationCenter::instance().acknowledgeNotification(id, u.username)) {
            refresh();
            if (onDataChanged_) onDataChanged_();
        }
    });

    refresh();
}

void NotificationsPanel::refresh() {
    auto u = AuthManager::instance().currentUser();
    std::string agFilter = (u.role == UserRole::SUPER_ADMIN || u.role == UserRole::EMERGENCY_COMMANDER ||
                            u.agencyId == "EOC_CENTRAL")
                               ? "ALL"
                               : u.agencyId;

    int unread = NotificationCenter::instance().unreadCount(agFilter);
    unreadBadgeLabel_->setText(QString("Unread Notifications: %1").arg(unread));

    auto list = NotificationCenter::instance().listNotifications(agFilter, unreadOnlyCheck_->isChecked());
    table_->setRowCount(static_cast<int>(list.size()));
    for (int i = 0; i < static_cast<int>(list.size()); i++) {
        const auto& n = list[i];
        table_->setItem(i, 0, new QTableWidgetItem(QString::number(n.id)));
        table_->setItem(i, 1, new QTableWidgetItem(QString::fromStdString(n.createdAt)));
        auto* sev = new QTableWidgetItem(QString::fromStdString(n.severity));
        if (n.severity == "Critical") sev->setForeground(QColor("#EF4444"));
        else if (n.severity == "High") sev->setForeground(QColor("#F59E0B"));
        table_->setItem(i, 2, sev);
        table_->setItem(i, 3, new QTableWidgetItem(QString::fromStdString(n.category)));
        table_->setItem(i, 4, new QTableWidgetItem(QString::fromStdString(n.targetAgency)));
        table_->setItem(i, 5, new QTableWidgetItem(QString::fromStdString(n.title)));
        table_->setItem(i, 6, new QTableWidgetItem(QString::fromStdString(n.message)));
        QString st = n.acknowledgedBy.empty()
                         ? (n.isRead ? "Read" : "UNREAD")
                         : QString::fromStdString("Ack by " + n.acknowledgedBy);
        table_->setItem(i, 7, new QTableWidgetItem(st));
    }
}
