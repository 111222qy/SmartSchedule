#include "application/ports/schedule_repository.h"
#include "domain/conflict_checker.h"
#include "infrastructure/sqlite/database_connection.h"
#include "infrastructure/sqlite/snapshot_json.h"
#include "infrastructure/sqlite/sqlite_schedule_repository.h"
#include <sqlite3.h>

#include <chrono>
#include <filesystem>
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

void execute(DatabaseConnection& connection, const char* sql) {
    char* error = nullptr;
    if (sqlite3_exec(connection.nativeHandle(), sql, nullptr, nullptr, &error) != SQLITE_OK) {
        const std::string message = error != nullptr ? error : "SQL failed";
        sqlite3_free(error);
        throw std::runtime_error(message);
    }
}

class TemporaryDatabase {
public:
    TemporaryDatabase() {
        static int sequence = 0;
        const auto tick = std::chrono::steady_clock::now().time_since_epoch().count();
        parent_ = fs::weakly_canonical(fs::current_path());
        directory_ = parent_ / ("ss-repo-test-" + std::to_string(tick) + "-" + std::to_string(++sequence));
        check(fs::create_directory(directory_), "Cannot create test directory");
    }
    ~TemporaryDatabase() {
        if (directory_.parent_path() == parent_ &&
            directory_.filename().string().rfind("ss-repo-test-", 0) == 0) {
            std::error_code error;
            fs::remove_all(directory_, error);
        }
    }
    fs::path path() const { return directory_ / fs::u8path("课表.db"); }

private:
    fs::path parent_, directory_;
};

std::unique_ptr<SQLiteScheduleRepository> openRepository(const TemporaryDatabase& fixture) {
    auto opened = SQLiteScheduleRepository::open(fixture.path());
    check(opened.hasValue(), "Repository open failed");
    return std::move(opened.value());
}

CatalogOrScheduleMutation semesterCommand() {
    SemesterSettings::AllowedSlots slots;
    for (int weekday = 1; weekday <= 5; ++weekday)
        for (int period = 1; period <= 10; ++period) slots.emplace(weekday, period);
    return CatalogMutation{ConfigureSemester{
        SemesterSettings(LocalDate(2026, 8, 31), 18, 10, std::move(slots))}};
}

CatalogOrScheduleMutation teacherCommand(const char* code, const char* name) {
    return CatalogMutation{Create<TeacherData>{{code, name, {}}}};
}

struct Fixture {
    EntityId teacher = 0, group = 0, classroom = 0, course = 0;
    Revision revision = 0;
};

// Configures a semester and one teacher/group/classroom/course set.
Fixture seedCatalog(SQLiteScheduleRepository& repository) {
    Fixture fixture;
    auto configured = repository.applyMutation(semesterCommand(), 0, nullptr);
    check(configured.hasValue(), "Semester configuration failed");
    check(configured.value().newRevision == 1, "Configuration must create revision 1");
    Revision revision = configured.value().newRevision;

    auto teacher = repository.applyMutation(teacherCommand("T01", "教师甲"), revision, nullptr);
    check(teacher.hasValue(), "Teacher creation failed");
    fixture.teacher = teacher.value().affectedIds.at(0);
    revision = teacher.value().newRevision;

    auto group = repository.applyMutation(
        CatalogMutation{Create<StudentGroupData>{{"G01", "班级甲", 40}}}, revision, nullptr);
    check(group.hasValue(), "Group creation failed");
    fixture.group = group.value().affectedIds.at(0);
    revision = group.value().newRevision;

    auto classroom = repository.applyMutation(
        CatalogMutation{Create<ClassroomData>{{"R01", "教室甲", 50, RoomType::General, {}}}}, revision, nullptr);
    check(classroom.hasValue(), "Classroom creation failed");
    fixture.classroom = classroom.value().affectedIds.at(0);
    revision = classroom.value().newRevision;

    CourseData course{"C01", "课程甲", fixture.teacher, fixture.group, 4, 2, RoomType::General,
                      WeekPattern(1, 18)};
    auto createdCourse = repository.applyMutation(CatalogMutation{Create<CourseData>{course}}, revision, nullptr);
    check(createdCourse.hasValue(), "Course creation failed");
    fixture.course = createdCourse.value().affectedIds.at(0);
    fixture.revision = createdCourse.value().newRevision;
    return fixture;
}

SchedulePlan makePlan(const ScheduleContext& context, EntityId courseId,
                      const std::vector<ProposedEntry>& entries) {
    SchedulePlan plan;
    plan.baseContext = context;
    plan.request.targetCourseIds = {courseId};
    plan.entries = entries;
    plan.resultStatus = PlanStatus::Complete;
    plan.terminationReason = TerminationReason::Exhausted;
    plan.statistics = SearchStatistics{12, 3, true, false};
    plan.score = ScoreBreakdown{};
    plan.score->latePeriods = ScoreComponent{2, 1, 2};
    plan.score->totalPenalty = 7;
    plan.algorithmVersion = "test-agent-1.0";
    return plan;
}

ValidationReport okReport() { return ValidationReport{}; }

void unconfiguredDatabaseReturnsEmptyContext() {
    TemporaryDatabase fixture;
    auto repository = openRepository(fixture);
    auto loaded = repository->loadContext();
    check(loaded.hasValue(), "Load on a fresh database must succeed");
    const ScheduleContext& context = loaded.value();
    check(!context.semester.has_value() && context.revision == 0, "Fresh database must be unconfigured");
    check(context.teachers.empty() && context.courses.empty() && context.currentEntries.empty(),
          "Fresh database must not invent catalog rows");

    expectError(repository->applyMutation(teacherCommand("T01", "教师甲"), 0, nullptr), ErrorCode::NotConfigured,
                "Catalog mutation before configuration must be refused");
}

void configurationCreatesFirstRevision() {
    TemporaryDatabase fixture;
    auto repository = openRepository(fixture);
    auto configured = repository->applyMutation(semesterCommand(), 0, nullptr);
    check(configured.hasValue() && configured.value().newRevision == 1, "Configuration revision mismatch");

    auto loaded = repository->loadContext();
    check(loaded.hasValue() && loaded.value().semester.has_value(), "Semester must be readable");
    const SemesterSettings& semester = *loaded.value().semester;
    check(semester.totalWeeks() == 18 && semester.periodsPerDay() == 10, "Semester fields mismatch");
    check(semester.allowedSlots().size() == 50, "Allowed slot set mismatch");

    expectError(repository->applyMutation(semesterCommand(), 0, nullptr), ErrorCode::StaleContext,
                "Configuration must respect the expected revision");
}

void catalogCrudTracksRevisionAndCodes() {
    TemporaryDatabase fixture;
    auto repository = openRepository(fixture);
    const Fixture seeded = seedCatalog(*repository);
    check(seeded.revision == 5, "Five mutations must reach revision 5");

    auto loaded = repository->loadContext();
    check(loaded.hasValue(), "Load failed");
    const ScheduleContext& context = loaded.value();
    check(context.teachers.size() == 1 && context.groups.size() == 1 && context.classrooms.size() == 1 &&
              context.courses.size() == 1,
          "Catalog row count mismatch");
    check(context.courses.front().data().teacherId == seeded.teacher, "Course must carry the teacher ID");
    check(context.teachers.front().data().code == "T01", "Code must be stored normalized");
    check(context.revision == seeded.revision, "Revision must match the stored value");

    expectError(repository->applyMutation(teacherCommand("T01", "重复工号"), seeded.revision, nullptr),
                ErrorCode::DuplicateCode, "Duplicate business code must be rejected");
    check(repository->loadContext().value().revision == seeded.revision, "Rejected mutation must not bump revision");

    expectError(repository->applyMutation(teacherCommand("T02", "教师乙"), seeded.revision - 1, nullptr),
                ErrorCode::StaleContext, "Outdated expected revision must be refused");

    CourseData orphan{"C02", "课程乙", seeded.teacher, 999, 4, 2, RoomType::General, WeekPattern(1, 18)};
    expectError(repository->applyMutation(CatalogMutation{Create<CourseData>{orphan}}, seeded.revision, nullptr),
                ErrorCode::ValidationFailed, "Dangling group reference must be refused");
}

void validatorRejectionRollsBackEveryWrite() {
    TemporaryDatabase fixture;
    auto repository = openRepository(fixture);
    const Fixture seeded = seedCatalog(*repository);

    auto rejected = repository->applyMutation(
        teacherCommand("T03", "教师丙"), seeded.revision, [](const ScheduleContext&, const ScheduleContext&) {
            ValidationReport report;
            report.issues.push_back(
                ConstraintIssue{"H07", "capacity", "测试拒绝", {}, {}, {}, {}, {}, std::nullopt});
            return report;
        });
    expectError(rejected, ErrorCode::ValidationFailed, "Validator rejection must fail the mutation");
    check(rejected.error().validation.has_value(), "Rejection must carry the report");

    auto loaded = repository->loadContext();
    check(loaded.value().teachers.size() == 1, "Rolled back teacher must not persist");
    check(loaded.value().revision == seeded.revision, "Rolled back mutation must not bump revision");
}

void referencedRowsAreProtectedByForeignKeys() {
    TemporaryDatabase fixture;
    auto repository = openRepository(fixture);
    const Fixture seeded = seedCatalog(*repository);

    expectError(repository->applyMutation(CatalogMutation{Delete<Teacher>{seeded.teacher}}, seeded.revision, nullptr),
                ErrorCode::ValidationFailed, "Deleting a referenced teacher must be refused");
    expectError(repository->applyMutation(CatalogMutation{Delete<StudentGroup>{seeded.group}}, seeded.revision, nullptr),
                ErrorCode::ValidationFailed, "Deleting a referenced group must be refused");

    auto removed = repository->applyMutation(CatalogMutation{Delete<Course>{seeded.course}}, seeded.revision, nullptr);
    check(removed.hasValue(), "Deleting an unreferenced course must succeed");
    auto loaded = repository->loadContext();
    check(loaded.value().courses.empty(), "Deleted course must disappear");

    // A classroom is only referenced by scheduled entries, so it stays deletable here.
    auto droppedRoom = repository->applyMutation(CatalogMutation{Delete<Classroom>{seeded.classroom}},
                                                 loaded.value().revision, nullptr);
    check(droppedRoom.hasValue(), "Deleting a classroom without entries must succeed");
    check(repository->loadContext().value().classrooms.empty(), "Deleted classroom must disappear");
}

void unavailabilityRoundTripsThroughTheRepository() {
    TemporaryDatabase fixture;
    auto repository = openRepository(fixture);
    const Fixture seeded = seedCatalog(*repository);

    std::vector<Unavailability> values{{TimeSlot(2, 3, 2), WeekPattern(1, 18, WeekRule::Odd)}};
    auto replaced = repository->applyMutation(
        CatalogMutation{ReplaceTeacherUnavailability{seeded.teacher, values}}, seeded.revision, nullptr);
    check(replaced.hasValue(), "Unavailability replacement failed");

    auto loaded = repository->loadContext();
    const auto& items = loaded.value().teachers.front().data().unavailability;
    check(items.size() == 1, "Unavailability must round trip");
    check(items.front().slot.weekday() == 2 && items.front().slot.startPeriod() == 3 &&
              items.front().weeks.rule() == WeekRule::Odd,
          "Unavailability content mismatch");

    auto cleared = repository->applyMutation(
        CatalogMutation{ReplaceTeacherUnavailability{seeded.teacher, {}}}, loaded.value().revision, nullptr);
    check(cleared.hasValue(), "Unavailability clear failed");
    check(repository->loadContext().value().teachers.front().data().unavailability.empty(),
          "Cleared unavailability must not persist");
}

void draftRoundTripPreservesTheSnapshot() {
    TemporaryDatabase fixture;
    auto repository = openRepository(fixture);
    const Fixture seeded = seedCatalog(*repository);
    const ScheduleContext context = repository->loadContext().value();

    const SchedulePlan plan =
        makePlan(context, seeded.course, {ProposedEntry{0, seeded.course, seeded.classroom, TimeSlot(1, 1, 2)}});
    auto stored = repository->storeDraft(plan);
    check(stored.hasValue(), "Draft storage failed");
    const PlanId planId = stored.value();
    check(repository->loadContext().value().revision == seeded.revision, "Storing a draft must not bump revision");

    auto loaded = repository->loadPlan(planId);
    check(loaded.hasValue(), "Draft load failed");
    const StoredPlan& read = loaded.value();
    check(read.lifecycle == PlanLifecycle::Draft && !read.receipt.has_value(), "Draft lifecycle mismatch");
    check(read.plan.baseContext.revision == context.revision, "Draft must keep the base revision");
    check(read.plan.baseContext.courses.size() == 1 && read.plan.request.targetCourseIds.size() == 1,
          "Draft snapshot mismatch");
    check(read.plan.entries.size() == 1 && read.plan.entries.front().entryIndex == 0 &&
              read.plan.entries.front().slot.duration() == 2,
          "Draft entries mismatch");
    check(read.plan.resultStatus == PlanStatus::Complete && read.plan.statistics.nodesVisited == 12,
          "Draft result metadata mismatch");
    check(read.plan.score.has_value() && read.plan.score->totalPenalty == 7, "Draft score mismatch");
    check(read.plan.algorithmVersion == plan.algorithmVersion && !read.plan.algorithmVersion.empty(),
          "Draft must keep the algorithm version");
}

void storeDraftRequiresAlgorithmVersion() {
    TemporaryDatabase fixture;
    auto repository = openRepository(fixture);
    const Fixture seeded = seedCatalog(*repository);
    const ScheduleContext context = repository->loadContext().value();

    SchedulePlan plan = makePlan(context, seeded.course,
        {ProposedEntry{0, seeded.course, seeded.classroom, TimeSlot(1, 1, 2)}});
    plan.algorithmVersion.clear();
    // Column level CHECK would also refuse an empty value; storeDraft rejects it first
    // so the failure is reported as an input error rather than a storage error.
    expectError(repository->storeDraft(plan), ErrorCode::InvalidInput,
                "A draft with entries but no algorithm version must be refused");
}

void requestNullTimeLimitRoundTrips() {
    PlanningRequest unbounded;
    unbounded.targetCourseIds = {1};
    unbounded.budget.maxNodes = 500;
    unbounded.budget.maxElapsedMs = std::nullopt;
    const PlanningRequest parsedUnbounded = snapshot::parseRequest(snapshot::serializeRequest(unbounded));
    check(!parsedUnbounded.budget.maxElapsedMs.has_value(),
          "A null maxElapsedMs must stay unbounded after the round trip");
    check(parsedUnbounded.budget.maxNodes == 500, "maxNodes must survive the round trip");

    PlanningRequest bounded = unbounded;
    bounded.budget.maxElapsedMs = 2500;
    const PlanningRequest parsedBounded = snapshot::parseRequest(snapshot::serializeRequest(bounded));
    check(parsedBounded.budget.maxElapsedMs.has_value() && *parsedBounded.budget.maxElapsedMs == 2500,
          "A finite maxElapsedMs must survive the round trip");
}

void tamperedDraftsAreRejected() {
    TemporaryDatabase fixture;
    auto repository = openRepository(fixture);
    const Fixture seeded = seedCatalog(*repository);
    const ScheduleContext context = repository->loadContext().value();
    auto stored = repository->storeDraft(makePlan(context, seeded.course, {ProposedEntry{0, seeded.course, seeded.classroom, TimeSlot(1, 1, 2)}}));
    check(stored.hasValue(), "Draft storage failed");

    execute(repository->database(), "DELETE FROM schedule_plan_entries");
    expectError(repository->loadPlan(stored.value()), ErrorCode::StorageError,
                "Missing detail rows must be a storage error");
}

void commitAppliesEntriesOnce() {
    TemporaryDatabase fixture;
    auto repository = openRepository(fixture);
    const Fixture seeded = seedCatalog(*repository);
    const ScheduleContext context = repository->loadContext().value();
    auto stored = repository->storeDraft(makePlan(context, seeded.course, {ProposedEntry{0, seeded.course, seeded.classroom, TimeSlot(1, 1, 2)}}));
    check(stored.hasValue(), "Draft storage failed");
    const PlanId planId = stored.value();

    auto committed = repository->commitPlan(planId, context.revision, [](const ScheduleContext&,
                                                                       const SchedulePlan&) { return okReport(); });
    check(committed.hasValue(), "Commit failed");
    const CommitReceipt receipt = committed.value();
    check(!receipt.alreadyApplied && receipt.insertedEntryIds.size() == 1, "Commit receipt mismatch");
    check(receipt.appliedRevision == context.revision + 1, "Commit must bump the revision exactly once");
    check(!receipt.appliedAt.empty() && receipt.appliedAt.back() == 'Z', "Applied timestamp must be UTC ISO 8601");

    auto loaded = repository->loadContext();
    check(loaded.value().revision == receipt.appliedRevision, "Stored revision mismatch");
    check(loaded.value().currentEntries.size() == 1, "Committed entry must appear in the schedule");
    check(loaded.value().currentEntries.front().id() == receipt.insertedEntryIds.front(),
          "Committed entry ID mismatch");

    auto repeated = repository->commitPlan(planId, context.revision, [](const ScheduleContext&,
                                                                      const SchedulePlan&) { return okReport(); });
    check(repeated.hasValue() && repeated.value().alreadyApplied, "Repeat commit must report AlreadyApplied");
    check(repeated.value().insertedEntryIds == receipt.insertedEntryIds, "Repeat commit must return the same IDs");
    check(repository->loadContext().value().revision == receipt.appliedRevision,
          "Repeat commit must not bump the revision");
    check(repository->loadPlan(planId).value().lifecycle == PlanLifecycle::Applied, "Plan must stay applied");
}

void changedCatalogMarksThePlanStale() {
    TemporaryDatabase fixture;
    auto repository = openRepository(fixture);
    const Fixture seeded = seedCatalog(*repository);
    const ScheduleContext context = repository->loadContext().value();
    auto stored = repository->storeDraft(makePlan(context, seeded.course, {ProposedEntry{0, seeded.course, seeded.classroom, TimeSlot(1, 1, 2)}}));
    check(stored.hasValue(), "Draft storage failed");
    const PlanId planId = stored.value();

    auto renamed = repository->applyMutation(
        CatalogMutation{Update<TeacherData>{seeded.teacher, {"T01", "教师甲（改）", {}}}}, context.revision, nullptr);
    check(renamed.hasValue(), "Teacher update failed");

    auto committed = repository->commitPlan(planId, context.revision, [](const ScheduleContext&,
                                                                       const SchedulePlan&) { return okReport(); });
    expectError(committed, ErrorCode::StaleContext, "Outdated plan must be refused");
    check(repository->loadPlan(planId).value().lifecycle == PlanLifecycle::Stale,
          "Refused plan must be marked stale");
    check(repository->loadContext().value().currentEntries.empty(), "Stale commit must not insert entries");
}

void rejectedDraftsKeepTheSchedule() {
    TemporaryDatabase fixture;
    auto repository = openRepository(fixture);
    const Fixture seeded = seedCatalog(*repository);
    const ScheduleContext context = repository->loadContext().value();
    auto stored = repository->storeDraft(makePlan(context, seeded.course, {ProposedEntry{0, seeded.course, seeded.classroom, TimeSlot(1, 1, 2)}}));
    check(stored.hasValue(), "Draft storage failed");
    const PlanId planId = stored.value();

    auto rejected = repository->rejectDraft(planId);
    check(rejected.hasValue(), "Reject failed");
    check(repository->loadPlan(planId).value().lifecycle == PlanLifecycle::Rejected, "Reject lifecycle mismatch");
    check(repository->loadContext().value().currentEntries.empty(), "Reject must not touch the schedule");
    check(repository->rejectDraft(planId).hasValue(), "Reject must be idempotent");
    expectError(repository->commitPlan(planId, context.revision,
                                       [](const ScheduleContext&, const SchedulePlan&) { return okReport(); }),
                ErrorCode::NotExecutable, "Rejected plan must not be executable");
}

void nonExecutableResultsAreNotStored() {
    TemporaryDatabase fixture;
    auto repository = openRepository(fixture);
    const Fixture seeded = seedCatalog(*repository);
    const ScheduleContext context = repository->loadContext().value();

    SchedulePlan cancelled = makePlan(context, seeded.course, {});
    cancelled.resultStatus = PlanStatus::Cancelled;
    cancelled.terminationReason = TerminationReason::UserCancelled;
    expectError(repository->storeDraft(cancelled), ErrorCode::InvalidInput,
                "Cancelled result must not become a draft");

    SchedulePlan partial = makePlan(context, seeded.course, {});
    partial.resultStatus = PlanStatus::Partial;
    partial.terminationReason = TerminationReason::NodeLimit;
    auto stored = repository->storeDraft(partial);
    check(stored.hasValue(), "Partial result must be storable for review");
    expectError(repository->commitPlan(stored.value(), context.revision,
                                       [](const ScheduleContext&, const SchedulePlan&) { return okReport(); }),
                ErrorCode::NotExecutable, "Partial plan must not be executable");
}

void productionCheckerAgreesWithStoredData() {
    TemporaryDatabase fixture;
    auto repository = openRepository(fixture);
    const Fixture seeded = seedCatalog(*repository);
    const ScheduleContext context = repository->loadContext().value();
    check(ConflictChecker().validateContext(context).ok(), "Seeded catalog must satisfy H01-H09");

    // A 4-period course with 2-period sessions needs two entries to be complete.
    const std::vector<ProposedEntry> entries{{0, seeded.course, seeded.classroom, TimeSlot(1, 1, 2)},
                                             {1, seeded.course, seeded.classroom, TimeSlot(3, 1, 2)}};
    check(ConflictChecker()
              .validatePlan(context, entries, {seeded.course}, true)
              .ok(),
          "Fixture plan must be complete for the production checker");

    auto stored = repository->storeDraft(makePlan(context, seeded.course, entries));
    check(stored.hasValue(), "Draft storage failed");
    const ConflictChecker checker;
    auto committed = repository->commitPlan(
        stored.value(), context.revision,
        [&checker](const ScheduleContext& current, const SchedulePlan& plan) {
            return checker.validatePlan(current, plan.entries, plan.request.targetCourseIds, true);
        });
    check(committed.hasValue(), "Plan accepted by the production checker must commit");
    check(committed.value().insertedEntryIds.size() == 2, "Both sessions must be committed");
    check(ConflictChecker().validateContext(repository->loadContext().value()).ok(),
          "Committed schedule must remain valid");
}

}  // namespace

int main() {
    const std::pair<const char*, std::function<void()>> cases[] = {
        {"unconfigured_database_returns_empty_context", unconfiguredDatabaseReturnsEmptyContext},
        {"configuration_creates_first_revision", configurationCreatesFirstRevision},
        {"catalog_crud_tracks_revision_and_codes", catalogCrudTracksRevisionAndCodes},
        {"validator_rejection_rolls_back", validatorRejectionRollsBackEveryWrite},
        {"foreign_keys_protect_referenced_rows", referencedRowsAreProtectedByForeignKeys},
        {"unavailability_round_trip", unavailabilityRoundTripsThroughTheRepository},
        {"draft_snapshot_round_trip", draftRoundTripPreservesTheSnapshot},
        {"blank_algorithm_version_is_rejected", storeDraftRequiresAlgorithmVersion},
        {"request_time_limit_round_trip", requestNullTimeLimitRoundTrips},
        {"tampered_draft_is_rejected", tamperedDraftsAreRejected},
        {"commit_applies_entries_once", commitAppliesEntriesOnce},
        {"changed_catalog_marks_plan_stale", changedCatalogMarksThePlanStale},
        {"rejected_draft_keeps_schedule", rejectedDraftsKeepTheSchedule},
        {"non_executable_results_are_not_stored", nonExecutableResultsAreNotStored},
        {"production_checker_agrees_with_storage", productionCheckerAgreesWithStoredData},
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
              << std::size(cases) << " repository checks passed\n";
    return failed == 0 ? 0 : 1;
}
