#ifndef EOC_DATABASE_H
#define EOC_DATABASE_H

#include <QSqlDatabase>
#include <mutex>
#include <string>

class EocDatabase {
public:
    static EocDatabase& instance();

    bool initialize(const std::string& dbPath = "data/eoc.db");
    void close();

    bool isOpen() const;
    std::string databasePath() const;
    std::string lastError() const;
    QSqlDatabase connection() const;

    bool executeSchemaStatements();

private:
    EocDatabase() = default;
    ~EocDatabase();
    EocDatabase(const EocDatabase&) = delete;
    EocDatabase& operator=(const EocDatabase&) = delete;

    mutable std::mutex mutex_;
    std::string connectionName_ = "eoc_main_sqlite";
    std::string dbPath_ = "data/eoc.db";
    std::string lastError_;
    bool initialized_ = false;
};

#endif
