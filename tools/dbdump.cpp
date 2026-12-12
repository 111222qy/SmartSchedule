// dbdump: project-local database inspector used for reports and screenshots.
// It reads the same SQLite file the desktop writes so that table sizes, schema
// version and the current revision can be quoted without external tooling.

#include <sqlite3.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

namespace {

bool exec(sqlite3* database, const std::string& sql, sqlite3_stmt** statement) {
    return sqlite3_prepare_v2(database, sql.c_str(), -1, statement, nullptr) == SQLITE_OK;
}

std::string columnText(sqlite3_stmt* statement, int index) {
    const unsigned char* text = sqlite3_column_text(statement, index);
    return text == nullptr ? std::string() : std::string(reinterpret_cast<const char*>(text));
}

void printSchema(sqlite3* database, const std::string& table) {
    sqlite3_stmt* statement = nullptr;
    const std::string sql = "SELECT sql FROM sqlite_master WHERE name = ?";
    if (!exec(database, sql, &statement)) {
        std::printf("cannot read schema: %s\n", sqlite3_errmsg(database));
        return;
    }
    sqlite3_bind_text(statement, 1, table.c_str(), -1, SQLITE_TRANSIENT);
    if (sqlite3_step(statement) == SQLITE_ROW) {
        std::printf("%s;\n", columnText(statement, 0).c_str());
    } else {
        std::printf("no such table: %s\n", table.c_str());
    }
    sqlite3_finalize(statement);
}

void printTables(sqlite3* database) {
    std::vector<std::string> tables;
    sqlite3_stmt* statement = nullptr;
    const char* listSql =
        "SELECT name FROM sqlite_master WHERE type = 'table' AND name NOT LIKE 'sqlite_%' ORDER BY name";
    if (!exec(database, listSql, &statement)) {
        std::printf("cannot list tables: %s\n", sqlite3_errmsg(database));
        return;
    }
    while (sqlite3_step(statement) == SQLITE_ROW) {
        tables.push_back(columnText(statement, 0));
    }
    sqlite3_finalize(statement);

    std::printf("%-28s %8s\n", "table", "rows");
    std::printf("%-28s %8s\n", "----------------------------", "--------");
    long long total = 0;
    for (const std::string& table : tables) {
        sqlite3_stmt* count = nullptr;
        const std::string sql = "SELECT COUNT(*) FROM \"" + table + "\"";
        if (!exec(database, sql, &count)) {
            std::printf("%-28s %8s\n", table.c_str(), "error");
            continue;
        }
        long long rows = 0;
        if (sqlite3_step(count) == SQLITE_ROW) {
            rows = sqlite3_column_int64(count, 0);
        }
        sqlite3_finalize(count);
        total += rows;
        std::printf("%-28s %8lld\n", table.c_str(), rows);
    }
    std::printf("%-28s %8lld\n", "(total)", total);
    std::printf("\n%d tables, %lld rows in total\n", static_cast<int>(tables.size()), total);
}

void printSettings(sqlite3* database) {
    sqlite3_stmt* statement = nullptr;
    const char* sql = "SELECT start_date, total_weeks, periods_per_day, revision FROM semester_settings WHERE id = 1";
    if (!exec(database, sql, &statement)) {
        std::printf("semester_settings unreadable: %s\n", sqlite3_errmsg(database));
        return;
    }
    if (sqlite3_step(statement) == SQLITE_ROW) {
        std::printf("semester_settings: start_date=%s total_weeks=%d periods_per_day=%d revision=%lld\n",
                    columnText(statement, 0).c_str(), sqlite3_column_int(statement, 1),
                    sqlite3_column_int(statement, 2),
                    static_cast<long long>(sqlite3_column_int64(statement, 3)));
    } else {
        std::printf("semester_settings: (empty, the database has not been configured yet)\n");
    }
    sqlite3_finalize(statement);
}

}  // namespace

int run(const std::vector<std::string>& args) {
    if (args.empty()) {
        std::printf("usage: dbdump <database> [--schema <table>]\n");
        return 2;
    }
    const std::string path = args[0];
    sqlite3* database = nullptr;
    if (sqlite3_open_v2(path.c_str(), &database, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK) {
        std::printf("cannot open %s: %s\n", path.c_str(),
                    database == nullptr ? "out of memory" : sqlite3_errmsg(database));
        if (database != nullptr) {
            sqlite3_close(database);
        }
        return 1;
    }

    std::printf("database:      %s\n", path.c_str());
    sqlite3_stmt* version = nullptr;
    if (exec(database, "PRAGMA user_version", &version) && sqlite3_step(version) == SQLITE_ROW) {
        std::printf("user_version:  %d\n", sqlite3_column_int(version, 0));
    }
    sqlite3_finalize(version);
    std::printf("\n");

    if (args.size() >= 3 && args[1] == "--schema") {
        printSchema(database, args[2]);
        sqlite3_close(database);
        return 0;
    }

    printTables(database);
    std::printf("\n");
    printSettings(database);
    sqlite3_close(database);
    return 0;
}

#ifdef _WIN32

// Windows hands the command line to wmain in UTF-16; SQLite and std::printf
// both want UTF-8, so every argument is converted exactly once.
namespace {

std::string toUtf8(const std::wstring& text) {
    if (text.empty()) {
        return std::string();
    }
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0,
                                         nullptr, nullptr);
    std::string result(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), size, nullptr,
                        nullptr);
    return result;
}

}  // namespace

int wmain(int argc, wchar_t** wideArgv) {
    SetConsoleOutputCP(CP_UTF8);
    std::vector<std::string> args;
    args.reserve(static_cast<std::size_t>(argc > 0 ? argc - 1 : 0));
    for (int index = 1; index < argc; ++index) {
        args.push_back(toUtf8(wideArgv[index]));
    }
    return run(args);
}

#else

int main(int argc, char** argv) {
    std::vector<std::string> args;
    for (int index = 1; index < argc; ++index) {
        args.push_back(argv[index]);
    }
    return run(args);
}

#endif
