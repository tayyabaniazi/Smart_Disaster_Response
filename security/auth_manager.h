#ifndef AUTH_MANAGER_H
#define AUTH_MANAGER_H

#include <QSqlDatabase>
#include <mutex>
#include <string>
#include <vector>

enum class UserRole {
    SUPER_ADMIN = 0,
    EMERGENCY_COMMANDER = 1,
    INCIDENT_MANAGER = 2,
    FLEET_DISPATCHER = 3,
    AGENCY_OPERATOR = 4,
    ANALYST = 5,
    VIEWER = 6,
    RESOURCE_MANAGER = 7,
    SHELTER_MANAGER = 8
};

struct UserAccount {
    int id = 0;
    std::string username;
    std::string email;
    UserRole role = UserRole::VIEWER;
    std::string agencyId;
    bool active = true;
    std::string createdAt;
};

struct AuditLogEntry {
    long long id = 0;
    int userId = 0;
    std::string username;
    std::string roleName;
    std::string agencyId;
    std::string action;
    std::string affectedRecord;
    std::string previousValue;
    std::string newValue;
    std::string timestamp;
    std::string result;  // "SUCCESS" | "DENIED" | "ERROR"
};

class AuthManager {
public:
    static AuthManager& instance();

    bool initialize(const std::string& dbPath = "data/eoc.db");
    void close();
    bool isInitialized() const;
    QSqlDatabase database() const;

    // Role & Validation Helpers
    static std::string roleToString(UserRole r);
    static UserRole stringToRole(const std::string& s);
    static bool validateUsername(const std::string& username, std::string& errOut);
    static bool validateEmail(const std::string& email, std::string& errOut);
    static bool validatePasswordStrength(const std::string& password, std::string& errOut);

    // Password Hashing (salted multi-round SHA-256)
    static std::string hashPassword(const std::string& password, const std::string& saltHex = "");
    static bool verifyPassword(const std::string& password, const std::string& storedHash);

    // Authentication & Session
    bool login(const std::string& username, const std::string& password, std::string& errOut);
    void logout();
    bool isAuthenticated() const;
    bool isSessionExpired() const;
    void touchSession();
    void setSessionTimeoutSeconds(int seconds);
    UserAccount currentUser() const;

    // User Management (requires SUPER_ADMIN)
    bool createUser(const std::string& username,
                    const std::string& email,
                    const std::string& password,
                    const std::string& confirmPassword,
                    UserRole role,
                    const std::string& agencyId,
                    std::string& errOut);
    bool setUserRoleAndAgency(int userId, UserRole role, const std::string& agencyId, std::string& errOut);
    bool setUserActive(int userId, bool active, std::string& errOut);
    std::vector<UserAccount> listUsers() const;

    // Permission Enforcement (enforced in backend logic, not just GUI)
    bool hasPermission(const std::string& permissionKey) const;
    bool canAccessAgencyRecord(const std::string& recordOwnerAgency,
                               const std::vector<std::string>& sharedAgencies = {}) const;

    // Immutable Audit Logging (append-only; no edit/delete methods exposed)
    void recordAudit(const std::string& action,
                     const std::string& affectedRecord,
                     const std::string& previousValue,
                     const std::string& newValue,
                     const std::string& result);
    std::vector<AuditLogEntry> getAuditLogs(int limit = 200) const;

private:
    AuthManager() = default;
    ~AuthManager();
    AuthManager(const AuthManager&) = delete;
    AuthManager& operator=(const AuthManager&) = delete;

    void seedDefaultUsersIfEmpty();

    mutable std::mutex mutex_;
    std::string connName_ = "natasha_eoc_sqlite";
    std::string dbPath_ = "data/eoc.db";
    bool initialized_ = false;

    bool authenticated_ = false;
    UserAccount activeUser_;
    long long lastActivityEpoch_ = 0;
    int sessionTimeoutSec_ = 3600;
};

#endif
