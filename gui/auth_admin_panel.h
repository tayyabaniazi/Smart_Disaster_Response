#ifndef AUTH_ADMIN_PANEL_H
#define AUTH_ADMIN_PANEL_H

#include <QLabel>
#include <QTableWidget>
#include <QWidget>
#include <functional>

class AuthAdminPanel : public QWidget {
public:
    explicit AuthAdminPanel(std::function<void()> onSessionChanged, QWidget* parent = nullptr);
    void refresh();

private:
    std::function<void()> onSessionChanged_;
    QLabel* currentSessionLabel_ = nullptr;
    QTableWidget* usersTable_ = nullptr;
    QTableWidget* agenciesTable_ = nullptr;
    QTableWidget* auditTable_ = nullptr;
};

#endif
