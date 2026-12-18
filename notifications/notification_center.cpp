#include "notification_center.h"
#include "../security/auth_manager.h"

#include <QDateTime>
#include <QSqlQuery>
#include <QVariant>

NotificationCenter& NotificationCenter::instance() {
    static NotificationCenter inst;
    return inst;
}

bool NotificationCenter::pushNotification(const std::string& dedupKey,
                                          const std::string& severity,
                                          const std::string& category,
                                          const std::string& title,
                                          const std::string& message,
                                          const std::string& targetAgency,
                                          int incidentId) {
    if (!AuthManager::instance().isInitialized() || title.empty() || message.empty()) {
        return false;
    }

    QSqlQuery q(AuthManager::instance().database());
    // INSERT OR IGNORE using unique dedup_key prevents repeated duplicate notifications
    q.prepare(
        "INSERT OR IGNORE INTO notifications "
        "(dedup_key, severity, category, title, message, target_agency, incident_id, is_read, acknowledged_by, created_at) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, 0, '', ?)"
    );
    q.addBindValue(dedupKey.empty()
                       ? QVariant(QVariant::fromValue(QString()))
                       : QVariant(QString::fromStdString(dedupKey)));
    q.addBindValue(QString::fromStdString(severity));
    q.addBindValue(QString::fromStdString(category));
    q.addBindValue(QString::fromStdString(title));
    q.addBindValue(QString::fromStdString(message));
    q.addBindValue(QString::fromStdString(targetAgency.empty() ? "ALL" : targetAgency));
    q.addBindValue(incidentId);
    q.addBindValue(QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss"));

    if (!q.exec()) return false;
    return q.numRowsAffected() > 0;
}

std::vector<PlatformNotification> NotificationCenter::listNotifications(const std::string& filterAgency,
                                                                        bool unreadOnly) const {
    std::vector<PlatformNotification> out;
    if (!AuthManager::instance().isInitialized()) return out;

    QSqlQuery q(AuthManager::instance().database());
    QString sql = "SELECT id, dedup_key, severity, category, title, message, target_agency, incident_id, "
                  "is_read, acknowledged_by, created_at FROM notifications WHERE 1=1 ";
    if (filterAgency != "ALL" && !filterAgency.empty()) {
        sql += "AND (target_agency = 'ALL' OR target_agency = :ag) ";
    }
    if (unreadOnly) {
        sql += "AND is_read = 0 ";
    }
    sql += "ORDER BY id DESC LIMIT 200";

    q.prepare(sql);
    if (filterAgency != "ALL" && !filterAgency.empty()) {
        q.bindValue(":ag", QString::fromStdString(filterAgency));
    }
    if (!q.exec()) return out;

    while (q.next()) {
        PlatformNotification n;
        n.id = q.value(0).toLongLong();
        n.dedupKey = q.value(1).toString().toStdString();
        n.severity = q.value(2).toString().toStdString();
        n.category = q.value(3).toString().toStdString();
        n.title = q.value(4).toString().toStdString();
        n.message = q.value(5).toString().toStdString();
        n.targetAgency = q.value(6).toString().toStdString();
        n.incidentId = q.value(7).toInt();
        n.isRead = q.value(8).toInt() != 0;
        n.acknowledgedBy = q.value(9).toString().toStdString();
        n.createdAt = q.value(10).toString().toStdString();
        if (n.category == "RESOURCES" &&
            !AuthManager::instance().canAccessAgencyRecord(n.targetAgency)) continue;
        out.push_back(n);
    }
    return out;
}

bool NotificationCenter::markAsRead(long long notificationId) {
    if (!AuthManager::instance().isInitialized()) return false;
    QSqlQuery q(AuthManager::instance().database());
    q.prepare("UPDATE notifications SET is_read = 1 WHERE id = ?");
    q.addBindValue(notificationId);
    return q.exec() && q.numRowsAffected() > 0;
}

bool NotificationCenter::acknowledgeNotification(long long notificationId, const std::string& operatorUsername) {
    if (!AuthManager::instance().isInitialized() || operatorUsername.empty()) return false;
    QSqlQuery q(AuthManager::instance().database());
    q.prepare("UPDATE notifications SET is_read = 1, acknowledged_by = ? WHERE id = ?");
    q.addBindValue(QString::fromStdString(operatorUsername));
    q.addBindValue(notificationId);
    if (q.exec() && q.numRowsAffected() > 0) {
        AuthManager::instance().recordAudit("ACK_NOTIFICATION", "notif:" + std::to_string(notificationId),
                                            "", operatorUsername, "SUCCESS");
        return true;
    }
    return false;
}

int NotificationCenter::unreadCount(const std::string& filterAgency) const {
    if (!AuthManager::instance().isInitialized()) return 0;
    QSqlQuery q(AuthManager::instance().database());
    if (filterAgency == "ALL" || filterAgency.empty()) {
        q.prepare("SELECT COUNT(*) FROM notifications WHERE is_read = 0");
    } else {
        q.prepare("SELECT COUNT(*) FROM notifications WHERE is_read = 0 AND (target_agency = 'ALL' OR target_agency = ?)");
        q.addBindValue(QString::fromStdString(filterAgency));
    }
    if (q.exec() && q.next()) return q.value(0).toInt();
    return 0;
}
