#ifndef NOTIFICATIONS_PANEL_H
#define NOTIFICATIONS_PANEL_H

#include <QCheckBox>
#include <QLabel>
#include <QTableWidget>
#include <QWidget>
#include <functional>

class NotificationsPanel : public QWidget {
public:
    explicit NotificationsPanel(std::function<void()> onDataChanged, QWidget* parent = nullptr);
    void refresh();

private:
    std::function<void()> onDataChanged_;
    QCheckBox* unreadOnlyCheck_ = nullptr;
    QLabel* unreadBadgeLabel_ = nullptr;
    QTableWidget* table_ = nullptr;
};

#endif
