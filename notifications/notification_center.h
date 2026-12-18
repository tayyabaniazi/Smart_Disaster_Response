#ifndef NOTIFICATION_CENTER_H
#define NOTIFICATION_CENTER_H

#include <string>
#include <vector>

struct PlatformNotification {
    long long id = 0;
    std::string dedupKey;
    std::string severity;      // "Critical", "High", "Medium", "Info", "Warning"
    std::string category;      // "INCIDENT", "FLEET", "INTEL", "AGENCY", "SYSTEM"
    std::string title;
    std::string message;
    std::string targetAgency;  // "ALL" or specific agencyId
    int incidentId = 0;
    bool isRead = false;
    std::string acknowledgedBy;
    std::string createdAt;
};

class NotificationCenter {
public:
    static NotificationCenter& instance();

    bool pushNotification(const std::string& dedupKey,
                          const std::string& severity,
                          const std::string& category,
                          const std::string& title,
                          const std::string& message,
                          const std::string& targetAgency = "ALL",
                          int incidentId = 0);

    std::vector<PlatformNotification> listNotifications(const std::string& filterAgency = "ALL",
                                                        bool unreadOnly = false) const;

    bool markAsRead(long long notificationId);
    bool acknowledgeNotification(long long notificationId, const std::string& operatorUsername);
    int unreadCount(const std::string& filterAgency = "ALL") const;

private:
    NotificationCenter() = default;
};

#endif
