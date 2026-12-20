#include "eoc_database.h"
#include "../logging/event_logger.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QSqlError>
#include <QSqlQuery>

EocDatabase& EocDatabase::instance() {
    static EocDatabase inst;
    return inst;
}

EocDatabase::~EocDatabase() {
    if (QCoreApplication::instance() != nullptr) {
        close();
    }
}

bool EocDatabase::initialize(const std::string& dbPath) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (initialized_ && dbPath_ == dbPath) {
        QSqlDatabase db = QSqlDatabase::database(QString::fromStdString(connectionName_));
        if (db.isOpen()) return true;
    }

    if (QSqlDatabase::contains(QString::fromStdString(connectionName_))) {
        QSqlDatabase::database(QString::fromStdString(connectionName_)).close();
        QSqlDatabase::removeDatabase(QString::fromStdString(connectionName_));
    }

    dbPath_ = dbPath;
    QFileInfo fi(QString::fromStdString(dbPath_));
    if (!fi.dir().exists()) {
        QDir().mkpath(fi.dir().path());
    }

    QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", QString::fromStdString(connectionName_));
    db.setDatabaseName(QString::fromStdString(dbPath_));
    if (!db.open()) {
        lastError_ = db.lastError().text().toStdString();
        EventLogger::instance().log("DATABASE", "ERROR", "SQLite open failed: " + lastError_);
        return false;
    }

    // Enable WAL and foreign keys cleanly
    QSqlQuery pragma(db);
    pragma.exec("PRAGMA foreign_keys = ON;");
    pragma.exec("PRAGMA journal_mode = WAL;");

    if (!executeSchemaStatements()) {
        return false;
    }

    initialized_ = true;
    EventLogger::instance().log("DATABASE", "INFO", "SQLite database initialized at " + dbPath_);
    return true;
}

bool EocDatabase::executeSchemaStatements() {
    QSqlDatabase db = QSqlDatabase::database(QString::fromStdString(connectionName_));
    if (!db.isOpen()) return false;

    const char* statements[] = {
        "CREATE TABLE IF NOT EXISTS ai_assessments ("
        "  incident_id INTEGER PRIMARY KEY,"
        "  recommended_severity TEXT NOT NULL,"
        "  confidence REAL NOT NULL,"
        "  detected_type TEXT,"
        "  detected_location TEXT,"
        "  people_affected INTEGER DEFAULT 0,"
        "  casualties_reported INTEGER DEFAULT 0,"
        "  risks_text TEXT,"
        "  services_text TEXT,"
        "  missing_info_text TEXT,"
        "  explanation TEXT,"
        "  human_decision TEXT DEFAULT 'Pending Review',"
        "  human_operator TEXT DEFAULT '',"
        "  decided_at TEXT DEFAULT ''"
        ");",

        "CREATE TABLE IF NOT EXISTS incident_links ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "  primary_incident_id INTEGER NOT NULL,"
        "  duplicate_incident_id INTEGER NOT NULL,"
        "  similarity_score REAL NOT NULL,"
        "  reason TEXT,"
        "  confirmed_by TEXT,"
        "  created_at TEXT NOT NULL,"
        "  UNIQUE(primary_incident_id, duplicate_incident_id)"
        ");",

        "CREATE TABLE IF NOT EXISTS external_intel_events ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "  external_key TEXT UNIQUE,"
        "  source TEXT NOT NULL,"
        "  category TEXT NOT NULL,"
        "  title TEXT NOT NULL,"
        "  location TEXT NOT NULL,"
        "  latitude REAL DEFAULT 0,"
        "  longitude REAL DEFAULT 0,"
        "  severity TEXT NOT NULL,"
        "  metric_value TEXT,"
        "  event_time TEXT,"
        "  fetched_at TEXT NOT NULL,"
        "  data_mode TEXT NOT NULL,"
        "  raw_summary TEXT,"
        "  linked_incident_id INTEGER DEFAULT 0"
        ");",

        "CREATE TABLE IF NOT EXISTS integration_health ("
        "  provider_name TEXT PRIMARY KEY,"
        "  status TEXT NOT NULL,"
        "  data_mode TEXT NOT NULL,"
        "  last_success TEXT,"
        "  last_attempt TEXT,"
        "  last_error TEXT"
        ");"
    };

    QSqlQuery q(db);
    for (const char* sql : statements) {
        if (!q.exec(sql)) {
            lastError_ = q.lastError().text().toStdString();
            EventLogger::instance().log("DATABASE", "ERROR", "Schema init failed: " + lastError_);
            return false;
        }
    }
    return true;
}

void EocDatabase::close() {
    std::lock_guard<std::mutex> lock(mutex_);
    QString cname = QString::fromStdString(connectionName_);
    if (QSqlDatabase::contains(cname)) {
        {
            QSqlDatabase db = QSqlDatabase::database(cname, false);
            if (db.isOpen()) db.close();
        }
        QSqlDatabase::removeDatabase(cname);
    }
    initialized_ = false;
}

bool EocDatabase::isOpen() const {
    std::lock_guard<std::mutex> lock(mutex_);
    QString cname = QString::fromStdString(connectionName_);
    if (!QSqlDatabase::contains(cname)) return false;
    return QSqlDatabase::database(cname, false).isOpen();
}

std::string EocDatabase::databasePath() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return dbPath_;
}

std::string EocDatabase::lastError() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return lastError_;
}

QSqlDatabase EocDatabase::connection() const {
    return QSqlDatabase::database(QString::fromStdString(connectionName_), false);
}
