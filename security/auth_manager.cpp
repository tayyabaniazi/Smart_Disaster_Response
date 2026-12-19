#include "auth_manager.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QRandomGenerator>
#include <QSqlError>
#include <QSqlQuery>
#include <QVariant>

#include <algorithm>
#include <cctype>
#include <regex>

namespace {
std::string trimAuth(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}
}  // namespace

AuthManager& AuthManager::instance() {
    static AuthManager inst;
    return inst;
}

AuthManager::~AuthManager() {
    if (QCoreApplication::instance() != nullptr) {
        close();
    }
}

bool AuthManager::initialize(const std::string& dbPath) {
    std::lock_guard<std::mutex> lock(mutex_);
    QString cname = QString::fromStdString(connName_);
    if (initialized_ && dbPath_ == dbPath) {
        if (QSqlDatabase::database(cname, false).isOpen()) return true;
    }
    if (QSqlDatabase::contains(cname)) {
        QSqlDatabase::database(cname, false).close();
        QSqlDatabase::removeDatabase(cname);
    }

    dbPath_ = dbPath;
    QFileInfo fi(QString::fromStdString(dbPath_));
    if (!fi.dir().exists()) QDir().mkpath(fi.dir().path());

    QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", cname);
    db.setDatabaseName(QString::fromStdString(dbPath_));
    if (!db.open()) return false;

    const char* ddl[] = {
        "PRAGMA journal_mode = WAL;",
        "CREATE TABLE IF NOT EXISTS agencies ("
        "  agency_id TEXT PRIMARY KEY,"
        "  name TEXT NOT NULL,"
        "  agency_type TEXT NOT NULL,"
        "  contact_info TEXT,"
        "  active INTEGER DEFAULT 1,"
        "  created_at TEXT NOT NULL"
        ");",
        "CREATE TABLE IF NOT EXISTS users ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "  username TEXT UNIQUE NOT NULL,"
        "  email TEXT UNIQUE NOT NULL,"
        "  password_hash TEXT NOT NULL,"
        "  role TEXT NOT NULL,"
        "  agency_id TEXT NOT NULL,"
        "  active INTEGER DEFAULT 1,"
        "  created_at TEXT NOT NULL"
        ");",
        "CREATE TABLE IF NOT EXISTS audit_logs ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "  user_id INTEGER,"
        "  username TEXT,"
        "  role_name TEXT,"
        "  agency_id TEXT,"
        "  action TEXT NOT NULL,"
        "  affected_record TEXT,"
        "  previous_value TEXT,"
        "  new_value TEXT,"
        "  timestamp TEXT NOT NULL,"
        "  result TEXT NOT NULL"
        ");",
        "CREATE TABLE IF NOT EXISTS incident_shares ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "  incident_id INTEGER NOT NULL,"
        "  owner_agency TEXT NOT NULL,"
        "  target_agency TEXT NOT NULL,"
        "  status TEXT NOT NULL,"
        "  assistance_request TEXT,"
        "  shared_by TEXT NOT NULL,"
        "  acknowledged_by TEXT DEFAULT '',"
        "  acknowledged_at TEXT DEFAULT '',"
        "  created_at TEXT NOT NULL,"
        "  UNIQUE(incident_id, target_agency)"
        ");",
        "CREATE TABLE IF NOT EXISTS coordination_timeline ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "  incident_id INTEGER NOT NULL,"
        "  actor_username TEXT NOT NULL,"
        "  actor_role TEXT NOT NULL,"
        "  actor_agency TEXT NOT NULL,"
        "  event_type TEXT NOT NULL,"
        "  details TEXT NOT NULL,"
        "  timestamp TEXT NOT NULL"
        ");",
        "CREATE TABLE IF NOT EXISTS notifications ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "  dedup_key TEXT UNIQUE,"
        "  severity TEXT NOT NULL,"
        "  category TEXT NOT NULL,"
        "  title TEXT NOT NULL,"
        "  message TEXT NOT NULL,"
        "  target_agency TEXT DEFAULT 'ALL',"
        "  incident_id INTEGER DEFAULT 0,"
        "  is_read INTEGER DEFAULT 0,"
        "  acknowledged_by TEXT DEFAULT '',"
        "  created_at TEXT NOT NULL"
        ");",
        "CREATE TABLE IF NOT EXISTS copilot_history ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "  username TEXT NOT NULL,"
        "  role_name TEXT NOT NULL,"
        "  prompt TEXT NOT NULL,"
        "  response TEXT NOT NULL,"
        "  timestamp TEXT NOT NULL"
        ");"
    };

    QSqlQuery q(db);
    for (const char* sql : ddl) {
        if (!q.exec(sql)) return false;
    }

    initialized_ = true;
    seedDefaultUsersIfEmpty();
    return true;
}

void AuthManager::close() {
    std::lock_guard<std::mutex> lock(mutex_);
    QString cname = QString::fromStdString(connName_);
    if (QSqlDatabase::contains(cname)) {
        {
            QSqlDatabase db = QSqlDatabase::database(cname, false);
            if (db.isOpen()) db.close();
        }
        QSqlDatabase::removeDatabase(cname);
    }
    initialized_ = false;
    authenticated_ = false;
}

bool AuthManager::isInitialized() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return initialized_;
}

QSqlDatabase AuthManager::database() const {
    return QSqlDatabase::database(QString::fromStdString(connName_), false);
}

std::string AuthManager::roleToString(UserRole r) {
    switch (r) {
        case UserRole::SUPER_ADMIN: return "SUPER_ADMIN";
        case UserRole::EMERGENCY_COMMANDER: return "EMERGENCY_COMMANDER";
        case UserRole::INCIDENT_MANAGER: return "INCIDENT_MANAGER";
        case UserRole::FLEET_DISPATCHER: return "FLEET_DISPATCHER";
        case UserRole::AGENCY_OPERATOR: return "AGENCY_OPERATOR";
        case UserRole::ANALYST: return "ANALYST";
        case UserRole::RESOURCE_MANAGER: return "RESOURCE_MANAGER";
        case UserRole::SHELTER_MANAGER: return "SHELTER_MANAGER";
        case UserRole::VIEWER: return "VIEWER";
        default: return "VIEWER";
    }
}

UserRole AuthManager::stringToRole(const std::string& s) {
    if (s == "SUPER_ADMIN") return UserRole::SUPER_ADMIN;
    if (s == "EMERGENCY_COMMANDER") return UserRole::EMERGENCY_COMMANDER;
    if (s == "INCIDENT_MANAGER") return UserRole::INCIDENT_MANAGER;
    if (s == "FLEET_DISPATCHER") return UserRole::FLEET_DISPATCHER;
    if (s == "AGENCY_OPERATOR") return UserRole::AGENCY_OPERATOR;
    if (s == "RESOURCE_MANAGER") return UserRole::RESOURCE_MANAGER;
    if (s == "SHELTER_MANAGER") return UserRole::SHELTER_MANAGER;
    if (s == "ANALYST") return UserRole::ANALYST;
    return UserRole::VIEWER;
}

bool AuthManager::validateUsername(const std::string& username, std::string& errOut) {
    std::string u = trimAuth(username);
    if (u.size() < 3 || u.size() > 32) {
        errOut = "Username must be 3-32 characters.";
        return false;
    }
    for (unsigned char c : u) {
        if (!std::isalnum(c) && c != '_' && c != '.') {
            errOut = "Username may only contain letters, digits, '_' or '.'.";
            return false;
        }
    }
    return true;
}

bool AuthManager::validateEmail(const std::string& email, std::string& errOut) {
    std::string e = trimAuth(email);
    std::regex re(R"(^[A-Za-z0-9._%+\-]+@[A-Za-z0-9.\-]+\.[A-Za-z]{2,}$)");
    if (!std::regex_match(e, re)) {
        errOut = "Invalid email address format.";
        return false;
    }
    return true;
}

bool AuthManager::validatePasswordStrength(const std::string& password, std::string& errOut) {
    if (password.size() < 8) {
        errOut = "Password must be at least 8 characters long.";
        return false;
    }
    bool hasUpper = false, hasLower = false, hasDigit = false;
    for (unsigned char c : password) {
        if (std::isupper(c)) hasUpper = true;
        else if (std::islower(c)) hasLower = true;
        else if (std::isdigit(c)) hasDigit = true;
    }
    if (!hasUpper || !hasLower || !hasDigit) {
        errOut = "Password must include uppercase, lowercase, and numeric characters.";
        return false;
    }
    return true;
}

std::string AuthManager::hashPassword(const std::string& password, const std::string& saltHex) {
    QByteArray salt;
    if (saltHex.empty()) {
        QByteArray raw(16, 0);
        for (int i = 0; i < 4; i++) {
            quint32 r = QRandomGenerator::system()->generate();
            raw[i * 4 + 0] = static_cast<char>((r >> 24) & 0xFF);
            raw[i * 4 + 1] = static_cast<char>((r >> 16) & 0xFF);
            raw[i * 4 + 2] = static_cast<char>((r >> 8) & 0xFF);
            raw[i * 4 + 3] = static_cast<char>(r & 0xFF);
        }
        salt = raw.toHex();
    } else {
        salt = QByteArray::fromStdString(saltHex);
    }

    // Iterated SHA-256 stretching (5,000 rounds)
    QByteArray digest = salt + ":" + QByteArray::fromStdString(password);
    for (int i = 0; i < 5000; i++) {
        digest = QCryptographicHash::hash(digest + salt, QCryptographicHash::Sha256);
    }
    return "sha256$5000$" + salt.toStdString() + "$" + digest.toHex().toStdString();
}

bool AuthManager::verifyPassword(const std::string& password, const std::string& storedHash) {
    size_t p1 = storedHash.find('$');
    size_t p2 = storedHash.find('$', p1 + 1);
    size_t p3 = storedHash.find('$', p2 + 1);
    if (p1 == std::string::npos || p2 == std::string::npos || p3 == std::string::npos) {
        return false;
    }
    std::string saltHex = storedHash.substr(p2 + 1, p3 - (p2 + 1));
    std::string expected = hashPassword(password, saltHex);
    return expected == storedHash;
}

void AuthManager::seedDefaultUsersIfEmpty() {
    QSqlDatabase db = database();
    QSqlQuery cntQ(db);
    if (cntQ.exec("SELECT COUNT(*) FROM agencies") && cntQ.next() && cntQ.value(0).toInt() == 0) {
        const char* agencies[][4] = {
            {"EOC_CENTRAL", "Central Emergency Operations Centre", "Disaster Management Authority", "control@eoc.local"},
            {"RESCUE_1122", "Rescue 1122 Emergency Service", "Rescue Services", "dispatch@rescue1122.local"},
            {"FIRE_DEPT", "Metropolitan Fire & Rescue Department", "Fire & Rescue", "ops@firedept.local"},
            {"AMBULANCE_SVC", "National Ambulance & Paramedic Service", "Ambulance Services", "med@ambulance.local"},
            {"POLICE_DEPT", "Traffic & Emergency Police Command", "Police", "hq@police.local"},
            {"HOSPITAL_NET", "Regional Trauma & Hospital Network", "Hospitals", "er@hospital.local"},
            {"SHELTER_RELIEF", "Shelter & Relief Coordination (Zille Boundary)", "Shelter & Relief", "relief@shelter.local"}
        };
        QSqlQuery ins(db);
        ins.prepare("INSERT INTO agencies (agency_id, name, agency_type, contact_info, active, created_at) VALUES (?, ?, ?, ?, 1, ?)");
        QString nowStr = QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss");
        for (const auto& a : agencies) {
            ins.addBindValue(a[0]);
            ins.addBindValue(a[1]);
            ins.addBindValue(a[2]);
            ins.addBindValue(a[3]);
            ins.addBindValue(nowStr);
            ins.exec();
        }
    }

    if (cntQ.exec("SELECT COUNT(*) FROM users") && cntQ.next() && cntQ.value(0).toInt() == 0) {
        struct SeedUser { const char* u; const char* e; const char* pw; UserRole r; const char* ag; };
        SeedUser seeds[] = {
            {"admin", "admin@eoc.local", "Admin@1234", UserRole::SUPER_ADMIN, "EOC_CENTRAL"},
            {"commander", "commander@eoc.local", "Cmdr@1234", UserRole::EMERGENCY_COMMANDER, "EOC_CENTRAL"},
            {"tayyaba", "tayyaba@eoc.local", "Tayyaba@123", UserRole::INCIDENT_MANAGER, "EOC_CENTRAL"},
            {"natasha", "natasha@eoc.local", "Natasha@123", UserRole::FLEET_DISPATCHER, "RESCUE_1122"},
            {"rescue_op", "rescue@eoc.local", "Rescue@123", UserRole::AGENCY_OPERATOR, "RESCUE_1122"},
            {"analyst", "analyst@eoc.local", "Analyst@123", UserRole::ANALYST, "EOC_CENTRAL"},
            {"viewer", "viewer@eoc.local", "Viewer@123", UserRole::VIEWER, "EOC_CENTRAL"}
        };
        QSqlQuery ins(db);
        ins.prepare("INSERT INTO users (username, email, password_hash, role, agency_id, active, created_at) VALUES (?, ?, ?, ?, ?, 1, ?)");
        QString nowStr = QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss");
        for (const auto& s : seeds) {
            ins.addBindValue(s.u);
            ins.addBindValue(s.e);
            ins.addBindValue(QString::fromStdString(hashPassword(s.pw)));
            ins.addBindValue(QString::fromStdString(roleToString(s.r)));
            ins.addBindValue(s.ag);
            ins.addBindValue(nowStr);
            ins.exec();
        }
    }
}

bool AuthManager::login(const std::string& username, const std::string& password, std::string& errOut) {
    std::string u = trimAuth(username);
    if (u.empty() || password.empty()) {
        errOut = "Username and password are required.";
        return false;
    }

    QSqlQuery q(database());
    q.prepare("SELECT id, username, email, password_hash, role, agency_id, active, created_at FROM users WHERE username = ?");
    q.addBindValue(QString::fromStdString(u));
    if (!q.exec() || !q.next()) {
        errOut = "Invalid username or password.";
        recordAudit("LOGIN", "user:" + u, "", "", "DENIED");
        return false;
    }

    bool active = q.value(6).toInt() != 0;
    if (!active) {
        errOut = "Account is disabled. Contact Super Admin.";
        recordAudit("LOGIN", "user:" + u, "", "disabled", "DENIED");
        return false;
    }

    std::string storedHash = q.value(3).toString().toStdString();
    if (!verifyPassword(password, storedHash)) {
        errOut = "Invalid username or password.";
        recordAudit("LOGIN", "user:" + u, "", "bad_password", "DENIED");
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        activeUser_.id = q.value(0).toInt();
        activeUser_.username = q.value(1).toString().toStdString();
        activeUser_.email = q.value(2).toString().toStdString();
        activeUser_.role = stringToRole(q.value(4).toString().toStdString());
        activeUser_.agencyId = q.value(5).toString().toStdString();
        activeUser_.active = true;
        activeUser_.createdAt = q.value(7).toString().toStdString();
        authenticated_ = true;
        lastActivityEpoch_ = QDateTime::currentSecsSinceEpoch();
    }

    recordAudit("LOGIN", "session", "", roleToString(activeUser_.role), "SUCCESS");
    return true;
}

void AuthManager::logout() {
    if (authenticated_) {
        recordAudit("LOGOUT", "session", roleToString(activeUser_.role), "", "SUCCESS");
    }
    std::lock_guard<std::mutex> lock(mutex_);
    authenticated_ = false;
    activeUser_ = UserAccount{};
    lastActivityEpoch_ = 0;
}

bool AuthManager::isAuthenticated() const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!authenticated_ || !activeUser_.active) return false;
    long long now = QDateTime::currentSecsSinceEpoch();
    return (now - lastActivityEpoch_) <= sessionTimeoutSec_;
}

bool AuthManager::isSessionExpired() const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!authenticated_) return false;
    long long now = QDateTime::currentSecsSinceEpoch();
    return (now - lastActivityEpoch_) > sessionTimeoutSec_;
}

void AuthManager::touchSession() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (authenticated_) lastActivityEpoch_ = QDateTime::currentSecsSinceEpoch();
}

void AuthManager::setSessionTimeoutSeconds(int seconds) {
    std::lock_guard<std::mutex> lock(mutex_);
    sessionTimeoutSec_ = std::max(1, seconds);
}

UserAccount AuthManager::currentUser() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return activeUser_;
}

bool AuthManager::createUser(const std::string& username,
                             const std::string& email,
                             const std::string& password,
                             const std::string& confirmPassword,
                             UserRole role,
                             const std::string& agencyId,
                             std::string& errOut) {
    if (!hasPermission("manage_users")) {
        errOut = "Permission denied: only SUPER_ADMIN can create users.";
        recordAudit("CREATE_USER", "user:" + username, "", "", "DENIED");
        return false;
    }
    if (!validateUsername(username, errOut)) return false;
    if (!validateEmail(email, errOut)) return false;
    if (password != confirmPassword) {
        errOut = "Password and confirmation do not match.";
        return false;
    }
    if (!validatePasswordStrength(password, errOut)) return false;
    if (trimAuth(agencyId).empty()) {
        errOut = "Valid agency assignment is required.";
        return false;
    }

    QSqlQuery q(database());
    q.prepare("INSERT INTO users (username, email, password_hash, role, agency_id, active, created_at) VALUES (?, ?, ?, ?, ?, 1, ?)");
    q.addBindValue(QString::fromStdString(trimAuth(username)));
    q.addBindValue(QString::fromStdString(trimAuth(email)));
    q.addBindValue(QString::fromStdString(hashPassword(password)));
    q.addBindValue(QString::fromStdString(roleToString(role)));
    q.addBindValue(QString::fromStdString(trimAuth(agencyId)));
    q.addBindValue(QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss"));

    if (!q.exec()) {
        errOut = "Failed to create user (username/email may already exist): " + q.lastError().text().toStdString();
        return false;
    }

    recordAudit("CREATE_USER", "user:" + trimAuth(username), "", roleToString(role) + "@" + agencyId, "SUCCESS");
    return true;
}

bool AuthManager::setUserRoleAndAgency(int userId, UserRole role, const std::string& agencyId, std::string& errOut) {
    if (!hasPermission("manage_users")) {
        errOut = "Permission denied.";
        return false;
    }
    if (trimAuth(agencyId).empty()) {
        errOut = "Agency cannot be empty.";
        return false;
    }
    QSqlQuery q(database());
    q.prepare("UPDATE users SET role = ?, agency_id = ? WHERE id = ?");
    q.addBindValue(QString::fromStdString(roleToString(role)));
    q.addBindValue(QString::fromStdString(trimAuth(agencyId)));
    q.addBindValue(userId);
    if (!q.exec() || q.numRowsAffected() == 0) {
        errOut = "User not found.";
        return false;
    }
    recordAudit("UPDATE_USER_ROLE", "user_id:" + std::to_string(userId), "", roleToString(role) + "@" + agencyId, "SUCCESS");
    return true;
}

bool AuthManager::setUserActive(int userId, bool active, std::string& errOut) {
    if (!hasPermission("manage_users")) {
        errOut = "Permission denied.";
        return false;
    }
    QSqlQuery q(database());
    q.prepare("UPDATE users SET active = ? WHERE id = ?");
    q.addBindValue(active ? 1 : 0);
    q.addBindValue(userId);
    if (!q.exec() || q.numRowsAffected() == 0) {
        errOut = "User not found.";
        return false;
    }
    recordAudit(active ? "ENABLE_USER" : "DISABLE_USER", "user_id:" + std::to_string(userId), "", active ? "1" : "0", "SUCCESS");
    return true;
}

std::vector<UserAccount> AuthManager::listUsers() const {
    std::vector<UserAccount> list;
    QSqlQuery q(database());
    if (!q.exec("SELECT id, username, email, role, agency_id, active, created_at FROM users ORDER BY id ASC")) {
        return list;
    }
    while (q.next()) {
        UserAccount u;
        u.id = q.value(0).toInt();
        u.username = q.value(1).toString().toStdString();
        u.email = q.value(2).toString().toStdString();
        u.role = stringToRole(q.value(3).toString().toStdString());
        u.agencyId = q.value(4).toString().toStdString();
        u.active = q.value(5).toInt() != 0;
        u.createdAt = q.value(6).toString().toStdString();
        list.push_back(u);
    }
    return list;
}

bool AuthManager::hasPermission(const std::string& permissionKey) const {
    if (!isAuthenticated()) return false;

    // Live DB check so disabled accounts are immediately blocked even mid-session
    QSqlQuery actQ(database());
    actQ.prepare("SELECT active FROM users WHERE id = ?");
    actQ.addBindValue(activeUser_.id);
    if (!actQ.exec() || !actQ.next() || actQ.value(0).toInt() == 0) {
        return false;
    }

    UserRole r = activeUser_.role;
    if (r == UserRole::SUPER_ADMIN) return true;

    if (permissionKey == "manage_stock") return r == UserRole::RESOURCE_MANAGER;
    if (permissionKey == "manage_shelters") return r == UserRole::SHELTER_MANAGER;
    if (permissionKey == "approve_supplies") return r == UserRole::EMERGENCY_COMMANDER;
    if (permissionKey == "receive_supplies")
        return r == UserRole::SHELTER_MANAGER || r == UserRole::AGENCY_OPERATOR ||
               r == UserRole::EMERGENCY_COMMANDER;
    if (permissionKey == "request_supplies")
        return r == UserRole::RESOURCE_MANAGER || r == UserRole::SHELTER_MANAGER ||
               r == UserRole::INCIDENT_MANAGER || r == UserRole::AGENCY_OPERATOR ||
               r == UserRole::EMERGENCY_COMMANDER;
    if (permissionKey == "manage_users" || permissionKey == "manage_agencies" || permissionKey == "configure_settings") {
        return false;
    }
    if (permissionKey == "view_audit_logs" || permissionKey == "approve_escalation" ||
        permissionKey == "approve_ai_severity") {
        return r == UserRole::EMERGENCY_COMMANDER || r == UserRole::INCIDENT_MANAGER;
    }
    if (permissionKey == "create_incident" || permissionKey == "update_incident" ||
        permissionKey == "complete_incident" || permissionKey == "link_duplicate_incident" ||
        permissionKey == "share_incident") {
        return r == UserRole::EMERGENCY_COMMANDER || r == UserRole::INCIDENT_MANAGER;
    }
    if (permissionKey == "manage_fleet" || permissionKey == "dispatch_vehicle") {
        return r == UserRole::EMERGENCY_COMMANDER || r == UserRole::FLEET_DISPATCHER;
    }
    if (permissionKey == "acknowledge_share" || permissionKey == "add_coordination_note") {
        return r == UserRole::EMERGENCY_COMMANDER || r == UserRole::INCIDENT_MANAGER ||
               r == UserRole::FLEET_DISPATCHER || r == UserRole::AGENCY_OPERATOR;
    }
    if (permissionKey == "view_analytics" || permissionKey == "generate_reports") {
        return r != UserRole::VIEWER;
    }
    if (permissionKey == "use_copilot" || permissionKey == "view_dashboard") {
        return true;
    }
    return false;
}

bool AuthManager::canAccessAgencyRecord(const std::string& recordOwnerAgency,
                                        const std::vector<std::string>& sharedAgencies) const {
    if (!isAuthenticated()) return false;
    UserRole r = activeUser_.role;
    if (r == UserRole::SUPER_ADMIN || r == UserRole::EMERGENCY_COMMANDER ||
        r == UserRole::INCIDENT_MANAGER || r == UserRole::ANALYST) {
        return true;
    }
    if (activeUser_.agencyId == "EOC_CENTRAL") return true;
    if (recordOwnerAgency == activeUser_.agencyId) return true;
    for (const auto& s : sharedAgencies) {
        if (s == activeUser_.agencyId) return true;
    }
    return false;
}

void AuthManager::recordAudit(const std::string& action,
                              const std::string& affectedRecord,
                              const std::string& previousValue,
                              const std::string& newValue,
                              const std::string& result) {
    if (!initialized_) return;
    UserAccount u = currentUser();
    QSqlQuery q(database());
    q.prepare(
        "INSERT INTO audit_logs (user_id, username, role_name, agency_id, action, affected_record, "
        "previous_value, new_value, timestamp, result) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"
    );
    q.addBindValue(u.id);
    q.addBindValue(QString::fromStdString(u.username.empty() ? "anonymous" : u.username));
    q.addBindValue(QString::fromStdString(u.username.empty() ? "NONE" : roleToString(u.role)));
    q.addBindValue(QString::fromStdString(u.agencyId));
    q.addBindValue(QString::fromStdString(action));
    q.addBindValue(QString::fromStdString(affectedRecord));
    q.addBindValue(QString::fromStdString(previousValue));
    q.addBindValue(QString::fromStdString(newValue));
    q.addBindValue(QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss"));
    q.addBindValue(QString::fromStdString(result));
    q.exec();
}

std::vector<AuditLogEntry> AuthManager::getAuditLogs(int limit) const {
    std::vector<AuditLogEntry> list;
    const bool viewRelief = hasPermission("view_audit_logs");
    QSqlQuery q(database());
    q.prepare("SELECT id, user_id, username, role_name, agency_id, action, affected_record, "
              "previous_value, new_value, timestamp, result FROM audit_logs ORDER BY id DESC LIMIT ?");
    q.addBindValue(limit);
    if (!q.exec()) return list;
    while (q.next()) {
        AuditLogEntry e;
        e.id = q.value(0).toLongLong();
        e.userId = q.value(1).toInt();
        e.username = q.value(2).toString().toStdString();
        e.roleName = q.value(3).toString().toStdString();
        e.agencyId = q.value(4).toString().toStdString();
        e.action = q.value(5).toString().toStdString();
        if (!viewRelief && e.action.rfind("RELIEF_", 0) == 0) continue;
        e.affectedRecord = q.value(6).toString().toStdString();
        e.previousValue = q.value(7).toString().toStdString();
        e.newValue = q.value(8).toString().toStdString();
        e.timestamp = q.value(9).toString().toStdString();
        e.result = q.value(10).toString().toStdString();
        list.push_back(e);
    }
    return list;
}
