#include "infrastructure/sqlite/database_connection.h"
#include "initial_schema.h"
#include <sqlite3.h>
#include <stdexcept>

namespace smartschedule {
namespace {
std::string scalar(sqlite3* database, const char* query) {
    sqlite3_stmt* statement = nullptr;
    if (sqlite3_prepare_v2(database, query, -1, &statement, nullptr) != SQLITE_OK)
        throw std::runtime_error(sqlite3_errmsg(database));
    const int result = sqlite3_step(statement);
    if (result != SQLITE_ROW) {
        const std::string message = sqlite3_errmsg(database);
        sqlite3_finalize(statement);
        throw std::runtime_error(message);
    }
    const unsigned char* value = sqlite3_column_text(statement, 0);
    const std::string text = value ? reinterpret_cast<const char*>(value) : "";
    sqlite3_finalize(statement);
    return text;
}
}  // namespace

DatabaseConnection::DatabaseConnection(const std::filesystem::path& path) {
    const int code = sqlite3_open_v2(path.u8string().c_str(), &database_,
        SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_NOMUTEX, nullptr);
    if (code != SQLITE_OK) {
        const std::string message = database_ ? sqlite3_errmsg(database_) : "SQLite allocation failed";
        if (database_) sqlite3_close(database_);
        database_ = nullptr;
        throw std::runtime_error(message);
    }
    try {
        sqlite3_extended_result_codes(database_, 1);
        sqlite3_busy_timeout(database_, 5000);
        execute("PRAGMA foreign_keys=ON");
    } catch (...) {
        sqlite3_close(database_);
        database_ = nullptr;
        throw;
    }
}
DatabaseConnection::~DatabaseConnection() {
    if (database_) sqlite3_close(database_);
}
void DatabaseConnection::execute(const std::string& sql) const {
    char* error = nullptr;
    if (sqlite3_exec(database_, sql.c_str(), nullptr, nullptr, &error) != SQLITE_OK) {
        const std::string message = error ? error : sqlite3_errmsg(database_);
        sqlite3_free(error);
        throw std::runtime_error(message);
    }
}
int DatabaseConnection::schemaVersion() const {
    return std::stoi(scalar(database_, "PRAGMA user_version"));
}
std::string DatabaseConnection::integrityCheck() const {
    return scalar(database_, "PRAGMA quick_check");
}
void DatabaseConnection::initialize() {
    const int version = schemaVersion();
    if (version == 0) {
        if (scalar(database_, "SELECT count(*) FROM sqlite_schema WHERE type='table' AND name NOT LIKE 'sqlite_%'") != "0")
            throw std::runtime_error("Unversioned nonempty database: initialization refused");
        try {
            execute(detail::initialSchema);
        } catch (...) {
            sqlite3_exec(database_, "ROLLBACK", nullptr, nullptr, nullptr);
            throw;
        }
    } else if (version != 1) {
        throw std::runtime_error("Unsupported database version; existing data preserved");
    }
    if (integrityCheck() != "ok") throw std::runtime_error("Database integrity check failed");
    if (scalar(database_, "SELECT count(*) FROM sqlite_schema WHERE type='table' AND name IN ('semester_settings','semester_time_slots','teachers','student_groups','classrooms','courses','schedule_entries','teacher_unavailability','classroom_unavailability','schedule_plans','schedule_plan_entries')") != "11")
        throw std::runtime_error("Schema version 1 is missing required tables");
}

}  // namespace smartschedule
