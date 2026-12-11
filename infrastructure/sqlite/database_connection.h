#pragma once

#include <filesystem>
#include <string>

struct sqlite3;

namespace smartschedule {

// Thread confined RAII connection. Repository CRUD is intentionally left to A.
class DatabaseConnection {
public:
    explicit DatabaseConnection(const std::filesystem::path& path);
    ~DatabaseConnection();
    DatabaseConnection(const DatabaseConnection&) = delete;
    DatabaseConnection& operator=(const DatabaseConnection&) = delete;
    void initialize();
    int schemaVersion() const;
    std::string integrityCheck() const;
    sqlite3* nativeHandle() const noexcept { return database_; }
private:
    void execute(const std::string& sql) const;
    sqlite3* database_ = nullptr;
};

}  // namespace smartschedule
