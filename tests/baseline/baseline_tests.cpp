#include "application/services.h"
#include "application/baseline_preview.h"
#include "app/preview/view_data.h"
#include "infrastructure/sqlite/database_connection.h"
#include <sqlite3.h>

#include <chrono>
#include <filesystem>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <type_traits>

using namespace smartschedule;
namespace fs = std::filesystem;

namespace {
void check(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
template <class Function> void rejects(Function function) {
    try { function(); }
    catch (const std::invalid_argument&) { return; }
    throw std::runtime_error("Invalid domain input was accepted");
}
template <class Function> void storageRejects(Function function) {
    try { function(); }
    catch (const std::runtime_error&) { return; }
    throw std::runtime_error("Invalid storage state was accepted");
}
void execute(DatabaseConnection& connection, const char* sql) {
    char* error = nullptr;
    if (sqlite3_exec(connection.nativeHandle(), sql, nullptr, nullptr, &error) != SQLITE_OK) {
        const std::string message = error ? error : "SQL failed";
        sqlite3_free(error);
        throw std::runtime_error(message);
    }
}
int scalar(DatabaseConnection& connection, const char* query) {
    sqlite3_stmt* statement = nullptr;
    check(sqlite3_prepare_v2(connection.nativeHandle(), query, -1, &statement, nullptr) == SQLITE_OK,
          "Cannot prepare fixture query");
    const int status = sqlite3_step(statement);
    const int value = status == SQLITE_ROW ? sqlite3_column_int(statement, 0) : -1;
    sqlite3_finalize(statement);
    check(status == SQLITE_ROW, "Cannot read fixture query");
    return value;
}
class TemporaryDatabase {
public:
    TemporaryDatabase() {
        static int sequence = 0;
        const auto tick = std::chrono::steady_clock::now().time_since_epoch().count();
        parent_ = fs::weakly_canonical(fs::current_path());
        directory_ = parent_ / ("ss-baseline-test-" + std::to_string(tick) + "-" + std::to_string(++sequence));
        check(fs::create_directory(directory_), "Cannot create test directory");
    }
    ~TemporaryDatabase() {
        // Only remove the exact test-owned directory below the verified parent.
        if (directory_.parent_path() == parent_ &&
            directory_.filename().string().rfind("ss-baseline-test-", 0) == 0) {
            std::error_code error;
            fs::remove_all(directory_, error);
        }
    }
    fs::path path() const { return directory_ / fs::u8path("课表.db"); }
private:
    fs::path parent_, directory_;
};

void datesAndSemesterBoundaries() {
    check(LocalDate::parse("2026-08-31").weekday() == 1, "Known Monday mismatch");
    check(LocalDate::parse("2026-12-11").weekday() == 5, "Known Friday mismatch");
    check(LocalDate(2000, 2, 29).toString() == "2000-02-29", "Leap date mismatch");
    rejects([] { LocalDate(1900, 2, 29); });
    rejects([] { LocalDate(2100, 2, 29); });
    rejects([] { LocalDate::parse("2026-2-001"); });
    rejects([] { LocalDate::parse("2026-02-30"); });
    rejects([] { SemesterSettings(LocalDate(2026, 9, 1), 20, 14, {}); });
    SemesterSettings settings(LocalDate(2026, 8, 31), 20, 14, {{1, 1}, {1, 2}, {1, 4}});
    check(settings.weekFor(LocalDate(2026, 8, 30)) == 1, "Before semester must clamp");
    check(settings.weekFor(LocalDate(2026, 9, 6)) == 1, "Sunday must remain in first week");
    check(settings.weekFor(LocalDate(2026, 9, 7)) == 2, "Monday must start second week");
    check(settings.weekFor(LocalDate(2027, 12, 31)) == 20, "After semester must clamp");
    check(settings.permits(TimeSlot(1, 1, 2)), "Allowed consecutive session rejected");
    check(!settings.permits(TimeSlot(1, 2, 3)), "Session cannot jump over an unavailable period");
}
void weekParityAndIntersections() {
    const WeekPattern odd(2, 18, WeekRule::Odd), even(2, 18, WeekRule::Even);
    check(odd.activeWeeks(20).front() == 3, "Odd week must use absolute semester week");
    check(!odd.intersects(even), "Odd/even collision");
    check(odd.intersects(WeekPattern(17, 17)), "Intersecting endpoint omitted");
    check(!odd.intersects(WeekPattern(18, 20)), "Nonoverlapping weeks collide");
    rejects([] { WeekPattern(2, 2, WeekRule::Odd); });
    rejects([] { WeekPattern(1, 31); });
    rejects([&] { odd.activeWeeks(10); });
    check(TimeSlot(1, 1, 2).overlaps(TimeSlot(1, 2, 2)), "Shared period must overlap");
    check(!TimeSlot(1, 1, 2).overlaps(TimeSlot(1, 3, 2)), "Adjacent periods must not overlap");
    check(!TimeSlot(1, 1, 2).overlaps(TimeSlot(2, 1, 2)), "Different weekdays must not overlap");
    rejects([] { TimeSlot(1, 14, 2); });
    rejects([] { TimeSlot(8, 1, 2); });
    rejects([] { TimeSlot(1, 1, 2147483647); });
}
void entitiesValidateAndOwnValues() {
    TeacherData input{" T01 ", " 教师甲 ", {}};
    Teacher teacher(1, input);
    input.name = "Modified input";
    check(teacher.data().code == "T01" && teacher.data().name == "教师甲", "Entity must own normalized data");
    rejects([] { StudentGroup(0, {"G01", "Group", 40}); });
    rejects([] { StudentGroup(1, {"G01", "Group", 0}); });
    rejects([] { Classroom(1, {"R01", "Room", 0, RoomType::General, {}}); });
    rejects([] { Course(1, {"C01", "Course", 1, 1, 5, 2, RoomType::General, WeekPattern(1, 18)}); });
    Course course(1, {"C01", "Course", 1, 1, 4, 2, RoomType::General, WeekPattern(1, 18)});
    check(course.sessionsPerWeek() == 2, "Weekly session count mismatch");
}
void commonSnapshotFeedsWeekView() {
    BaselinePreviewService service;
    const auto context = service.exampleContext();
    auto view = desktop::makeViewData(context, 1, LocalDate(2026, 12, 11));
    check(view.items.size() == 4 && view.currentWeek == 15, "Model-to-view pipeline mismatch");
    int oddWeek = 0, evenWeek = 0;
    for (const auto& item : view.items) {
        if (item.ActiveOn(15)) ++oddWeek;
        if (item.ActiveOn(16)) ++evenWeek;
    }
    check(oddWeek == 3 && evenWeek == 3, "Parity must select the right displayed course");
    check(view.items[2].name == "离散数学" && view.items[3].name == "大学英语", "View identity mismatch");
    rejects([&] { desktop::makeViewData(context, 999, LocalDate(2026, 12, 11)); });
}
void cancellationCrossesThreadsAndResultsAreTyped() {
    static_assert(std::is_abstract_v<IScheduleAgent> && std::is_abstract_v<IScheduleRepository>);
    static_assert(std::is_abstract_v<IConflictChecker>);
    CancellationSource source;
    auto token = source.token();
    std::thread worker([&source] { source.cancel(); });
    worker.join();
    check(token.isCancellationRequested(), "Cancellation was not shared across threads");
    auto result = Result<PlanResult>::success(PlanResult{});
    check(result.hasValue(), "Success result could not cross public contract");
    auto error = Result<Unit>::failure({ErrorCode::StaleContext, "Changed", std::nullopt, "test"});
    check(!error.hasValue() && error.error().code == ErrorCode::StaleContext, "Typed failure mismatch");
    CatalogOrScheduleMutation mutation = CatalogMutation{Create<TeacherData>{{"T02", "Teacher", {}}}};
    check(std::holds_alternative<CatalogMutation>(mutation), "Catalog command port mismatch");
}
void databaseInitializationAndPersistence() {
    TemporaryDatabase fixture;
    {
        DatabaseConnection database(fixture.path());
        database.initialize();
        check(database.schemaVersion() == 1 && database.integrityCheck() == "ok", "Schema initialization failed");
        check(scalar(database, "PRAGMA foreign_keys") == 1, "Foreign keys disabled");
        check(scalar(database, "SELECT count(*) FROM sqlite_schema WHERE type='table'") == 11, "Table count mismatch");
        check(scalar(database, "SELECT count(*) FROM semester_settings") == 0, "Initialization must not invent semester data");
        execute(database, "INSERT INTO teachers VALUES (1, 'T01', '教师甲')");
    }
    {
        DatabaseConnection reopened(fixture.path());
        reopened.initialize();
        check(scalar(reopened, "SELECT count(*) FROM teachers") == 1, "Reopen lost data");
        check(scalar(reopened, "PRAGMA foreign_keys") == 1, "Every connection must enable foreign keys");
    }
}
void unsupportedDatabasesArePreserved() {
    TemporaryDatabase fixture;
    {
        DatabaseConnection database(fixture.path());
        execute(database, "CREATE TABLE old_data(value TEXT); INSERT INTO old_data VALUES ('preserve')");
        storageRejects([&] { database.initialize(); });
        check(scalar(database, "SELECT count(*) FROM old_data") == 1, "Unversioned data was overwritten");
        execute(database, "PRAGMA user_version=99");
        storageRejects([&] { database.initialize(); });
        check(scalar(database, "SELECT count(*) FROM old_data") == 1, "Unknown-version data was overwritten");
    }
}
void failedTransactionDoesNotLosePriorData() {
    TemporaryDatabase fixture;
    DatabaseConnection database(fixture.path());
    database.initialize();
    execute(database, "INSERT INTO teachers VALUES (1, 'T01', 'Keep')");
    execute(database, "BEGIN IMMEDIATE; INSERT INTO teachers VALUES (2, 'T02', 'Rollback')");
    storageRejects([&] { execute(database, "INSERT INTO courses VALUES (1, 'C01', 'Orphan', 999, 999, 2, 2, 'general', 1, 18, 'every')"); });
    execute(database, "ROLLBACK");
    check(scalar(database, "SELECT count(*) FROM teachers") == 1, "Transaction rollback did not preserve prior data");
    check(scalar(database, "SELECT count(*) FROM courses") == 0, "Orphan course survived");
}
void damagedVersionOneSchemaIsRejected() {
    TemporaryDatabase fixture;
    DatabaseConnection database(fixture.path());
    execute(database, "CREATE TABLE teachers(id INTEGER); PRAGMA user_version=1");
    storageRejects([&] { database.initialize(); });
}
}  // namespace

int main() {
    const std::pair<const char*, std::function<void()>> cases[] = {
        {"date_and_semester_boundaries", datesAndSemesterBoundaries},
        {"absolute_week_parity_and_time_overlap", weekParityAndIntersections},
        {"entity_validation_and_ownership", entitiesValidateAndOwnValues},
        {"domain_to_week_view_pipeline", commonSnapshotFeedsWeekView},
        {"thread_cancellation_and_public_contracts", cancellationCrossesThreadsAndResultsAreTyped},
        {"real_sqlite_initialization_and_reopen", databaseInitializationAndPersistence},
        {"unsupported_database_preservation", unsupportedDatabasesArePreserved},
        {"sqlite_transaction_rollback", failedTransactionDoesNotLosePriorData},
        {"missing_version_one_tables_rejected", damagedVersionOneSchemaIsRejected},
    };
    int failed = 0;
    for (const auto& [name, test] : cases) {
        try { test(); std::cout << "PASS " << name << '\n'; }
        catch (const std::exception& error) { ++failed; std::cerr << "FAIL " << name << ": " << error.what() << '\n'; }
    }
    std::cout << "SQLite " << sqlite3_libversion() << "; " << (std::size(cases) - failed)
              << "/" << std::size(cases) << " baseline checks passed\n";
    return failed == 0 ? 0 : 1;
}
