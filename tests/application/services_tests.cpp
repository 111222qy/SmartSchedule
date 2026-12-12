#include "application/services.h"
#include "infrastructure/sqlite/sqlite_schedule_repository.h"
#include <sqlite3.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace smartschedule;
namespace fs = std::filesystem;

namespace {

void check(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

template <class T> void expectError(const Result<T>& result, ErrorCode code, const char* message) {
    check(!result.hasValue(), message);
    check(result.error().code == code, message);
}

class TemporaryDatabase {
public:
    TemporaryDatabase() {
        static int sequence = 0;
        const auto tick = std::chrono::steady_clock::now().time_since_epoch().count();
        parent_ = fs::weakly_canonical(fs::current_path());
        directory_ = parent_ / ("ss-service-test-" + std::to_string(tick) + "-" + std::to_string(++sequence));
        check(fs::create_directory(directory_), "Cannot create test directory");
    }
    ~TemporaryDatabase() {
        if (directory_.parent_path() == parent_ &&
            directory_.filename().string().rfind("ss-service-test-", 0) == 0) {
            std::error_code error;
            fs::remove_all(directory_, error);
        }
    }
    fs::path path() const { return directory_ / fs::u8path("课表.db"); }
    fs::path exportPath() const { return directory_ / fs::u8path("导出.csv"); }

private:
    fs::path parent_, directory_;
};

struct Seeded {
    std::unique_ptr<SQLiteScheduleRepository> repository;
    EntityId teacher = 0, group = 0, classroom = 0, course = 0;
    Revision revision = 0;
};

Seeded seedCatalog(const TemporaryDatabase& fixture, const IConflictChecker& checker) {
    Seeded seeded;
    auto opened = SQLiteScheduleRepository::open(fixture.path());
    check(opened.hasValue(), "Repository open failed");
    seeded.repository = std::move(opened.value());
    CatalogService catalog(*seeded.repository, checker);

    SemesterSettings::AllowedSlots slots;
    for (int weekday = 1; weekday <= 5; ++weekday)
        for (int period = 1; period <= 10; ++period) slots.emplace(weekday, period);
    auto configured = catalog.execute(
        CatalogMutation{ConfigureSemester{SemesterSettings(LocalDate(2026, 8, 31), 18, 10, std::move(slots))}}, 0);
    check(configured.hasValue(), "Semester configuration failed");
    seeded.revision = configured.value().newRevision;

    auto teacher = catalog.execute(CatalogMutation{Create<TeacherData>{{"T01", "教师甲", {}}}}, seeded.revision);
    check(teacher.hasValue(), "Teacher creation failed");
    seeded.teacher = teacher.value().affectedIds.at(0);
    seeded.revision = teacher.value().newRevision;

    auto group = catalog.execute(CatalogMutation{Create<StudentGroupData>{{"G01", "班级甲", 40}}}, seeded.revision);
    check(group.hasValue(), "Group creation failed");
    seeded.group = group.value().affectedIds.at(0);
    seeded.revision = group.value().newRevision;

    auto classroom = catalog.execute(
        CatalogMutation{Create<ClassroomData>{{"R01", "教室甲", 50, RoomType::General, {}}}}, seeded.revision);
    check(classroom.hasValue(), "Classroom creation failed");
    seeded.classroom = classroom.value().affectedIds.at(0);
    seeded.revision = classroom.value().newRevision;

    CourseData course{"C01", "课程甲", seeded.teacher, seeded.group, 4, 2, RoomType::General, WeekPattern(1, 18)};
    auto createdCourse = catalog.execute(CatalogMutation{Create<CourseData>{course}}, seeded.revision);
    check(createdCourse.hasValue(), "Course creation failed");
    seeded.course = createdCourse.value().affectedIds.at(0);
    seeded.revision = createdCourse.value().newRevision;
    return seeded;
}

Result<MutationReceipt> addEntry(ScheduleService& scheduler, EntityId courseId, EntityId classroomId, int weekday,
                                 int start, int duration, Revision revision) {
    return scheduler.execute(ManualScheduleMutation{Create<ScheduleEntryData>{
                                 ScheduleEntryData{courseId, classroomId, TimeSlot(weekday, start, duration)}}},
                             revision);
}

std::string readAll(const fs::path& path) {
    std::ifstream stream(path, std::ios::binary);
    check(stream.good(), "Cannot open exported file");
    return std::string(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
}

void unconfiguredRepositoryIsReportedByServices() {
    TemporaryDatabase fixture;
    auto opened = SQLiteScheduleRepository::open(fixture.path());
    check(opened.hasValue(), "Repository open failed");
    const ConflictChecker checker;
    ScheduleService scheduler(*opened.value(), checker);

    expectError(scheduler.loadWeek(1, 1), ErrorCode::NotConfigured, "Unconfigured week load must be refused");
    expectError(scheduler.exportWeek(1, 1, fixture.exportPath()), ErrorCode::NotConfigured,
                "Unconfigured export must be refused");
    expectError(addEntry(scheduler, 1, 1, 1, 1, 2, 0), ErrorCode::NotConfigured,
                "Unconfigured entry creation must be refused");
    check(!fs::exists(fixture.exportPath()), "Refused export must not create a file");
}

void catalogServiceRevalidatesTheWholeSchedule() {
    TemporaryDatabase fixture;
    const ConflictChecker checker;
    Seeded seeded = seedCatalog(fixture, checker);
    CatalogService catalog(*seeded.repository, checker);
    ScheduleService scheduler(*seeded.repository, checker);

    auto entry = addEntry(scheduler, seeded.course, seeded.classroom, 1, 1, 2, seeded.revision);
    check(entry.hasValue(), "Entry creation failed");
    const Revision afterEntry = entry.value().newRevision;

    // 30 seats cannot hold the 40-student group already seated in that room.
    auto shrunk = catalog.execute(
        CatalogMutation{Update<ClassroomData>{seeded.classroom, {"R01", "教室甲", 30, RoomType::General, {}}}},
        afterEntry);
    expectError(shrunk, ErrorCode::ValidationFailed, "Shrinking a used classroom must be refused");

    auto loaded = seeded.repository->loadContext();
    check(loaded.value().classrooms.front().data().capacity == 50, "Refused change must not persist");
    check(loaded.value().revision == afterEntry, "Refused change must not bump revision");

    auto grown = catalog.execute(
        CatalogMutation{Update<ClassroomData>{seeded.classroom, {"R01", "教室甲", 80, RoomType::General, {}}}},
        afterEntry);
    check(grown.hasValue() && grown.value().newRevision == afterEntry + 1, "Legal change must be applied");
}

void scheduleServiceAllowsPartialButBlocksOverload() {
    TemporaryDatabase fixture;
    const ConflictChecker checker;
    Seeded seeded = seedCatalog(fixture, checker);
    ScheduleService scheduler(*seeded.repository, checker);
    Revision revision = seeded.revision;

    // A 4-period course with 2-period sessions is allowed to stay half scheduled.
    auto first = addEntry(scheduler, seeded.course, seeded.classroom, 1, 1, 2, revision);
    check(first.hasValue(), "Partial scheduling must be allowed");
    revision = first.value().newRevision;
    auto second = addEntry(scheduler, seeded.course, seeded.classroom, 3, 1, 2, revision);
    check(second.hasValue(), "Second session must be accepted");
    revision = second.value().newRevision;

    auto third = addEntry(scheduler, seeded.course, seeded.classroom, 5, 1, 2, revision);
    expectError(third, ErrorCode::ValidationFailed, "Over-allocating the weekly periods must be refused");
    check(seeded.repository->loadContext().value().currentEntries.size() == 2, "Refused entry must not persist");
}

void scheduleServiceBlocksTeacherAndRoomClashes() {
    TemporaryDatabase fixture;
    const ConflictChecker checker;
    Seeded seeded = seedCatalog(fixture, checker);
    CatalogService catalog(*seeded.repository, checker);
    ScheduleService scheduler(*seeded.repository, checker);
    Revision revision = seeded.revision;

    auto entry = addEntry(scheduler, seeded.course, seeded.classroom, 1, 1, 2, revision);
    check(entry.hasValue(), "Entry creation failed");
    revision = entry.value().newRevision;

    auto room = catalog.execute(
        CatalogMutation{Create<ClassroomData>{{"R02", "教室乙", 50, RoomType::General, {}}}}, revision);
    check(room.hasValue(), "Second classroom creation failed");
    const EntityId secondRoom = room.value().affectedIds.at(0);
    revision = room.value().newRevision;

    CourseData clash{"C02", "课程乙", seeded.teacher, seeded.group, 2, 2, RoomType::General, WeekPattern(1, 18)};
    auto created = catalog.execute(CatalogMutation{Create<CourseData>{clash}}, revision);
    check(created.hasValue(), "Second course creation failed");
    const EntityId secondCourse = created.value().affectedIds.at(0);
    revision = created.value().newRevision;

    expectError(addEntry(scheduler, secondCourse, secondRoom, 1, 2, 2, revision), ErrorCode::ValidationFailed,
                "Teacher clash must be refused");
    expectError(addEntry(scheduler, secondCourse, seeded.classroom, 1, 1, 2, revision), ErrorCode::ValidationFailed,
                "Room clash must be refused");
    auto legal = addEntry(scheduler, secondCourse, secondRoom, 2, 1, 2, revision);
    check(legal.hasValue(), "Legal placement must be accepted");
}

void weekViewFiltersAndSorts() {
    TemporaryDatabase fixture;
    const ConflictChecker checker;
    Seeded seeded = seedCatalog(fixture, checker);
    CatalogService catalog(*seeded.repository, checker);
    ScheduleService scheduler(*seeded.repository, checker);
    Revision revision = seeded.revision;

    CourseData odd{"C03", "课程丙", seeded.teacher, seeded.group, 2, 2, RoomType::General,
                   WeekPattern(1, 18, WeekRule::Odd)};
    auto created = catalog.execute(CatalogMutation{Create<CourseData>{odd}}, revision);
    check(created.hasValue(), "Odd-week course creation failed");
    const EntityId oddCourse = created.value().affectedIds.at(0);
    revision = created.value().newRevision;

    for (const auto& [courseId, weekday] : std::vector<std::pair<EntityId, int>>{
             {seeded.course, 3}, {seeded.course, 1}, {oddCourse, 5}}) {
        auto added = addEntry(scheduler, courseId, seeded.classroom, weekday, 1, 2, revision);
        check(added.hasValue(), "Entry creation failed");
        revision = added.value().newRevision;
    }

    auto oddWeek = scheduler.loadWeek(seeded.group, 1);
    check(oddWeek.hasValue(), "Week 1 load failed");
    check(oddWeek.value().entries.size() == 3, "Week 1 must contain all three entries");
    check(oddWeek.value().entries[0].data().slot.weekday() == 1 &&
              oddWeek.value().entries[1].data().slot.weekday() == 3 &&
              oddWeek.value().entries[2].data().slot.weekday() == 5,
          "Entries must be ordered by weekday and period");

    auto evenWeek = scheduler.loadWeek(seeded.group, 2);
    check(evenWeek.hasValue() && evenWeek.value().entries.size() == 2,
          "Odd-week course must not appear in week 2");
    check(evenWeek.value().context.revision == revision, "Week view must expose the loaded revision");

    expectError(scheduler.loadWeek(seeded.group, 19), ErrorCode::InvalidInput, "Week beyond the semester must fail");
    expectError(scheduler.loadWeek(9999, 1), ErrorCode::NotFound, "Unknown group must fail");
}

void exportWeekWritesEscapedCsv() {
    TemporaryDatabase fixture;
    const ConflictChecker checker;
    Seeded seeded = seedCatalog(fixture, checker);
    CatalogService catalog(*seeded.repository, checker);
    ScheduleService scheduler(*seeded.repository, checker);
    Revision revision = seeded.revision;

    CourseData quoting{"C02", "课程\"乙\",实验", seeded.teacher, seeded.group, 2, 2, RoomType::General,
                       WeekPattern(1, 18)};
    auto created = catalog.execute(CatalogMutation{Create<CourseData>{quoting}}, revision);
    check(created.hasValue(), "Quoted-name course creation failed");
    const EntityId quotedCourse = created.value().affectedIds.at(0);
    revision = created.value().newRevision;

    auto entry = addEntry(scheduler, quotedCourse, seeded.classroom, 2, 3, 2, revision);
    check(entry.hasValue(), "Entry creation failed");
    revision = entry.value().newRevision;

    auto exported = scheduler.exportWeek(seeded.group, 1, fixture.exportPath());
    check(exported.hasValue(), "Export failed");
    check(seeded.repository->loadContext().value().revision == revision, "Export must not modify the revision");

    const std::string content = readAll(fixture.exportPath());
    check(content.rfind("\xEF\xBB\xBF", 0) == 0, "Export must start with a UTF-8 byte order mark");
    check(content.find("星期,开始节次,结束节次,课程编号,课程名称,授课教师,教室\r\n") != std::string::npos,
          "CSV header mismatch");
    check(content.find("周二,3,4,C02,\"课程\"\"乙\"\",实验\",教师甲,教室甲\r\n") != std::string::npos,
          "CSV quoting mismatch");
}

void scheduleServiceEnforcesSessionLengthOnStoredEntries() {
    TemporaryDatabase fixture;
    const ConflictChecker checker;
    Seeded seeded = seedCatalog(fixture, checker);
    CatalogService catalog(*seeded.repository, checker);
    ScheduleService scheduler(*seeded.repository, checker);
    Revision revision = seeded.revision;

    // 1. A new session longer than the course declaration must be refused.
    expectError(addEntry(scheduler, seeded.course, seeded.classroom, 1, 1, 3, revision),
                ErrorCode::ValidationFailed, "A 3-period session must be refused");
    check(seeded.repository->loadContext().value().currentEntries.empty(), "Refused entry must not persist");

    // 2. Extending a stored entry to 3 periods must be refused as well.
    auto entry = addEntry(scheduler, seeded.course, seeded.classroom, 1, 1, 2, revision);
    check(entry.hasValue(), "Legal entry creation failed");
    revision = entry.value().newRevision;
    const EntityId entryId = entry.value().affectedIds.at(0);
    expectError(scheduler.execute(ManualScheduleMutation{Update<ScheduleEntryData>{
                    entryId, ScheduleEntryData{seeded.course, seeded.classroom, TimeSlot(1, 1, 3)}}},
                revision),
                ErrorCode::ValidationFailed, "Extending a stored entry must be refused");

    // 3. Changing the course session length invalidates the stored entry.
    const CourseData longer{"C01", "课程甲", seeded.teacher, seeded.group, 6, 3, RoomType::General,
                            WeekPattern(1, 18)};
    expectError(catalog.execute(CatalogMutation{Update<CourseData>{seeded.course, longer}}, revision),
                ErrorCode::ValidationFailed, "A course session change must not orphan a stored entry");

    const ScheduleContext reloaded = seeded.repository->loadContext().value();
    check(reloaded.currentEntries.size() == 1, "The stored entry must survive both refusals");
    check(reloaded.currentEntries.front().data().slot.duration() == 2, "Stored duration must not change");
    check(reloaded.courses.front().data().sessionPeriods == 2, "Course session length must not change");
    check(reloaded.revision == revision, "Refusals must not bump the revision");
}

void servicesPropagateStaleRevisions() {
    TemporaryDatabase fixture;
    const ConflictChecker checker;
    Seeded seeded = seedCatalog(fixture, checker);
    CatalogService catalog(*seeded.repository, checker);
    ScheduleService scheduler(*seeded.repository, checker);

    auto first = catalog.execute(CatalogMutation{Create<TeacherData>{{"T02", "教师乙", {}}}}, seeded.revision);
    check(first.hasValue(), "Teacher creation failed");

    expectError(catalog.execute(CatalogMutation{Create<TeacherData>{{"T03", "教师丙", {}}}}, seeded.revision),
                ErrorCode::StaleContext, "Stale catalog revision must be refused");
    expectError(addEntry(scheduler, seeded.course, seeded.classroom, 1, 1, 2, seeded.revision),
                ErrorCode::StaleContext, "Stale scheduling revision must be refused");
}

}  // namespace

int main() {
    const std::pair<const char*, std::function<void()>> cases[] = {
        {"unconfigured_services_report_not_configured", unconfiguredRepositoryIsReportedByServices},
        {"catalog_service_revalidates_schedule", catalogServiceRevalidatesTheWholeSchedule},
        {"schedule_service_allows_partial_only", scheduleServiceAllowsPartialButBlocksOverload},
        {"schedule_service_blocks_clashes", scheduleServiceBlocksTeacherAndRoomClashes},
        {"week_view_filters_and_sorts", weekViewFiltersAndSorts},
        {"week_export_escapes_csv", exportWeekWritesEscapedCsv},
        {"schedule_service_enforces_session_length", scheduleServiceEnforcesSessionLengthOnStoredEntries},
        {"services_propagate_stale_revisions", servicesPropagateStaleRevisions},
    };
    int failed = 0;
    for (const auto& [name, test] : cases) {
        try {
            test();
            std::cout << "PASS " << name << '\n';
        } catch (const std::exception& error) {
            ++failed;
            std::cerr << "FAIL " << name << ": " << error.what() << '\n';
        }
    }
    std::cout << "SQLite " << sqlite3_libversion() << "; " << (std::size(cases) - failed) << "/"
              << std::size(cases) << " service checks passed\n";
    return failed == 0 ? 0 : 1;
}
