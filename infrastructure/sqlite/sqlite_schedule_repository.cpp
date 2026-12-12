#include "infrastructure/sqlite/sqlite_schedule_repository.h"

#include "infrastructure/sqlite/json.h"
#include "infrastructure/sqlite/snapshot_json.h"
#include <sqlite3.h>

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace smartschedule {
namespace {

// Placeholder ID used only to run domain validation on form input; the real ID
// is always allocated by SQLite.
constexpr EntityId kPendingId = 1;

class DbError : public std::runtime_error {
public:
    DbError(ErrorCode code, std::string message, int extendedCode = 0)
        : std::runtime_error(std::move(message)), code(code), extendedCode(extendedCode) {}
    ErrorCode code;
    int extendedCode;
};

ErrorCode classify(const DbError& error) {
    if (error.extendedCode == 0) return error.code;
    const int primary = error.extendedCode & 0xFF;
    if (primary == SQLITE_BUSY || primary == SQLITE_LOCKED) return ErrorCode::Busy;
    if (error.extendedCode == SQLITE_CONSTRAINT_UNIQUE || error.extendedCode == SQLITE_CONSTRAINT_PRIMARYKEY)
        return ErrorCode::DuplicateCode;
    if (primary == SQLITE_CONSTRAINT) return ErrorCode::ValidationFailed;
    return ErrorCode::StorageError;
}

const char* diagnosticFor(const DbError& error) {
    switch (classify(error)) {
    case ErrorCode::Busy: return "repository/sqlite/busy";
    case ErrorCode::DuplicateCode: return "repository/sqlite/duplicate-code";
    case ErrorCode::ValidationFailed: return "repository/sqlite/constraint";
    case ErrorCode::NotFound: return "repository/sqlite/not-found";
    case ErrorCode::InternalError: return "repository/sqlite/internal";
    default: return "repository/sqlite/storage";
    }
}

ServiceError toServiceError(const DbError& error) {
    const ErrorCode code = classify(error);
    std::string message = error.what();
    if (code == ErrorCode::Busy) message = "数据库正被其他操作占用，请稍后重试";
    else if (code == ErrorCode::DuplicateCode) message = "编号已存在，请使用唯一编号";
    else if (code == ErrorCode::ValidationFailed) message = "数据不满足数据库约束：" + message;
    else if (code == ErrorCode::StorageError) message = "数据库写入失败：" + message;
    return ServiceError{code, message, std::nullopt, diagnosticFor(error)};
}

ServiceError plainError(ErrorCode code, std::string message, const char* diagnostic) {
    return ServiceError{code, std::move(message), std::nullopt, diagnostic};
}

class Statement {
public:
    Statement(sqlite3* database, const std::string& sql) : database_(database) {
        if (sqlite3_prepare_v2(database, sql.c_str(), -1, &statement_, nullptr) != SQLITE_OK)
            throw DbError(ErrorCode::StorageError, sqlite3_errmsg(database), sqlite3_extended_errcode(database));
    }
    ~Statement() {
        if (statement_ != nullptr) sqlite3_finalize(statement_);
    }
    Statement(const Statement&) = delete;
    Statement& operator=(const Statement&) = delete;

    Statement& bind(int index, std::int64_t value) {
        check(sqlite3_bind_int64(statement_, index, value));
        return *this;
    }
    Statement& bind(int index, const std::string& value) {
        check(sqlite3_bind_text(statement_, index, value.c_str(), -1, SQLITE_TRANSIENT));
        return *this;
    }
    Statement& bindNull(int index) {
        check(sqlite3_bind_null(statement_, index));
        return *this;
    }
    void reset() {
        sqlite3_reset(statement_);
        sqlite3_clear_bindings(statement_);
    }
    bool step() {
        const int result = sqlite3_step(statement_);
        if (result == SQLITE_ROW) return true;
        if (result == SQLITE_DONE) return false;
        throw DbError(ErrorCode::StorageError, sqlite3_errmsg(database_), sqlite3_extended_errcode(database_));
    }
    void run() {
        if (step()) throw DbError(ErrorCode::InternalError, "Unexpected result row", 0);
    }
    std::int64_t integer(int column) const { return sqlite3_column_int64(statement_, column); }
    int int32(int column) const { return static_cast<int>(sqlite3_column_int64(statement_, column)); }
    std::string text(int column) const {
        const unsigned char* value = sqlite3_column_text(statement_, column);
        return value != nullptr ? std::string(reinterpret_cast<const char*>(value)) : std::string();
    }
    bool isNull(int column) const { return sqlite3_column_type(statement_, column) == SQLITE_NULL; }

private:
    void check(int result) {
        if (result != SQLITE_OK)
            throw DbError(ErrorCode::StorageError, sqlite3_errmsg(database_), sqlite3_extended_errcode(database_));
    }
    sqlite3* database_;
    sqlite3_stmt* statement_ = nullptr;
};

class Transaction {
public:
    explicit Transaction(sqlite3* database) : database_(database) { execute(database_, "BEGIN IMMEDIATE"); }
    ~Transaction() {
        if (!committed_) sqlite3_exec(database_, "ROLLBACK", nullptr, nullptr, nullptr);
    }
    Transaction(const Transaction&) = delete;
    Transaction& operator=(const Transaction&) = delete;
    void commit() {
        execute(database_, "COMMIT");
        committed_ = true;
    }

private:
    static void execute(sqlite3* database, const char* sql) {
        char* error = nullptr;
        if (sqlite3_exec(database, sql, nullptr, nullptr, &error) != SQLITE_OK) {
            const std::string message = error != nullptr ? error : sqlite3_errmsg(database);
            sqlite3_free(error);
            throw DbError(ErrorCode::StorageError, message, sqlite3_extended_errcode(database));
        }
    }
    sqlite3* database_;
    bool committed_ = false;
};

std::string utcNow() {
    const std::time_t now = std::time(nullptr);
    const std::tm* parts = std::gmtime(&now);
    if (parts == nullptr) throw DbError(ErrorCode::InternalError, "System clock unavailable");
    char buffer[32]{};
    std::snprintf(buffer, sizeof(buffer), "%04d-%02d-%02dT%02d:%02d:%02d.000Z", parts->tm_year + 1900,
                  parts->tm_mon + 1, parts->tm_mday, parts->tm_hour, parts->tm_min, parts->tm_sec);
    return buffer;
}

Revision readRevision(sqlite3* database) {
    Statement statement(database, "SELECT revision FROM semester_settings WHERE id = 1");
    if (!statement.step()) return 0;
    return statement.integer(0);
}

void ensureExists(sqlite3* database, const char* table, EntityId id) {
    Statement statement(database, std::string("SELECT 1 FROM ") + table + " WHERE id = ?");
    statement.bind(1, id);
    if (!statement.step())
        throw DbError(ErrorCode::NotFound, std::string("资料不存在或已被删除（") + table + " #" + std::to_string(id) + "）");
}

std::map<EntityId, std::vector<Unavailability>> readTeacherUnavailability(sqlite3* database) {
    std::map<EntityId, std::vector<Unavailability>> grouped;
    Statement statement(database,
                        "SELECT teacher_id, weekday, start_period, duration, week_from, week_to, week_rule "
                        "FROM teacher_unavailability ORDER BY id");
    while (statement.step()) {
        grouped[statement.integer(0)].push_back(Unavailability{
            TimeSlot(statement.int32(1), statement.int32(2), statement.int32(3)),
            WeekPattern(statement.int32(4), statement.int32(5), snapshot::weekRuleFromName(statement.text(6)))});
    }
    return grouped;
}

std::map<EntityId, std::vector<Unavailability>> readClassroomUnavailability(sqlite3* database) {
    std::map<EntityId, std::vector<Unavailability>> grouped;
    Statement statement(database,
                        "SELECT classroom_id, weekday, start_period, duration, week_from, week_to, week_rule "
                        "FROM classroom_unavailability ORDER BY id");
    while (statement.step()) {
        grouped[statement.integer(0)].push_back(Unavailability{
            TimeSlot(statement.int32(1), statement.int32(2), statement.int32(3)),
            WeekPattern(statement.int32(4), statement.int32(5), snapshot::weekRuleFromName(statement.text(6)))});
    }
    return grouped;
}

ScheduleContext readContext(sqlite3* database) {
    ScheduleContext context;
    {
        Statement statement(database,
                            "SELECT start_date, total_weeks, periods_per_day, revision FROM semester_settings WHERE id = 1");
        if (statement.step()) {
            const std::string startDate = statement.text(0);
            const int totalWeeks = statement.int32(1);
            const int periodsPerDay = statement.int32(2);
            context.revision = statement.integer(3);
            SemesterSettings::AllowedSlots slots;
            Statement allowed(database, "SELECT weekday, period FROM semester_time_slots ORDER BY weekday, period");
            while (allowed.step()) slots.emplace(allowed.int32(0), allowed.int32(1));
            context.semester.emplace(LocalDate::parse(startDate), totalWeeks, periodsPerDay, std::move(slots));
        }
    }
    {
        auto unavailability = readTeacherUnavailability(database);
        Statement statement(database, "SELECT id, code, name FROM teachers ORDER BY id");
        while (statement.step()) {
            const EntityId id = statement.integer(0);
            TeacherData data{statement.text(1), statement.text(2), {}};
            const auto grouped = unavailability.find(id);
            if (grouped != unavailability.end()) data.unavailability = grouped->second;
            context.teachers.emplace_back(id, std::move(data));
        }
    }
    {
        Statement statement(database, "SELECT id, code, name, student_count FROM student_groups ORDER BY id");
        while (statement.step()) {
            StudentGroupData data{statement.text(1), statement.text(2), statement.int32(3)};
            context.groups.emplace_back(statement.integer(0), std::move(data));
        }
    }
    {
        auto unavailability = readClassroomUnavailability(database);
        Statement statement(database, "SELECT id, code, name, capacity, room_type FROM classrooms ORDER BY id");
        while (statement.step()) {
            const EntityId id = statement.integer(0);
            ClassroomData data{statement.text(1),
                               statement.text(2),
                               statement.int32(3),
                               snapshot::roomTypeFromName(statement.text(4)),
                               {}};
            const auto grouped = unavailability.find(id);
            if (grouped != unavailability.end()) data.unavailability = grouped->second;
            context.classrooms.emplace_back(id, std::move(data));
        }
    }
    {
        Statement statement(database,
                            "SELECT id, code, name, teacher_id, group_id, weekly_periods, session_periods, "
                            "required_room_type, week_from, week_to, week_rule FROM courses ORDER BY id");
        while (statement.step()) {
            CourseData data{statement.text(1),
                            statement.text(2),
                            statement.integer(3),
                            statement.integer(4),
                            statement.int32(5),
                            statement.int32(6),
                            snapshot::roomTypeFromName(statement.text(7)),
                            WeekPattern(statement.int32(8), statement.int32(9),
                                        snapshot::weekRuleFromName(statement.text(10)))};
            context.courses.emplace_back(statement.integer(0), std::move(data));
        }
    }
    {
        Statement statement(database,
                            "SELECT id, course_id, classroom_id, weekday, start_period, duration "
                            "FROM schedule_entries ORDER BY id");
        while (statement.step()) {
            ScheduleEntryData data{statement.integer(1), statement.integer(2),
                                   TimeSlot(statement.int32(3), statement.int32(4), statement.int32(5))};
            context.currentEntries.emplace_back(statement.integer(0), std::move(data));
        }
    }
    return context;
}

void writeUnavailability(sqlite3* database, const char* sql, EntityId ownerId,
                         const std::vector<Unavailability>& items) {
    Statement statement(database, sql);
    for (const auto& item : items) {
        statement.reset();
        statement.bind(1, ownerId)
            .bind(2, item.slot.weekday())
            .bind(3, item.slot.startPeriod())
            .bind(4, item.slot.duration())
            .bind(5, item.weeks.weekFrom())
            .bind(6, item.weeks.weekTo())
            .bind(7, snapshot::weekRuleName(item.weeks.rule()));
        statement.run();
    }
}

EntityId insertTeacherRow(sqlite3* database, const TeacherData& data) {
    Statement statement(database, "INSERT INTO teachers(code, name) VALUES(?, ?)");
    statement.bind(1, data.code).bind(2, data.name);
    statement.run();
    const EntityId id = sqlite3_last_insert_rowid(database);
    writeUnavailability(database,
                        "INSERT INTO teacher_unavailability(teacher_id, weekday, start_period, duration, "
                        "week_from, week_to, week_rule) VALUES(?, ?, ?, ?, ?, ?, ?)",
                        id, data.unavailability);
    return id;
}

EntityId insertClassroomRow(sqlite3* database, const ClassroomData& data) {
    Statement statement(database, "INSERT INTO classrooms(code, name, capacity, room_type) VALUES(?, ?, ?, ?)");
    statement.bind(1, data.code).bind(2, data.name).bind(3, data.capacity).bind(4, snapshot::roomTypeName(data.roomType));
    statement.run();
    const EntityId id = sqlite3_last_insert_rowid(database);
    writeUnavailability(database,
                        "INSERT INTO classroom_unavailability(classroom_id, weekday, start_period, duration, "
                        "week_from, week_to, week_rule) VALUES(?, ?, ?, ?, ?, ?, ?)",
                        id, data.unavailability);
    return id;
}

struct MutationApplier {
    sqlite3* database;
    bool configured;
    std::vector<EntityId> affected;

    void operator()(const ConfigureSemester& command) {
        const SemesterSettings& settings = command.settings;
        Statement clear(database, "DELETE FROM semester_time_slots");
        clear.run();
        if (configured) {
            Statement update(database,
                             "UPDATE semester_settings SET start_date = ?, total_weeks = ?, periods_per_day = ? WHERE id = 1");
            update.bind(1, settings.startDate().toString())
                .bind(2, settings.totalWeeks())
                .bind(3, settings.periodsPerDay());
            update.run();
        } else {
            Statement insert(database,
                             "INSERT INTO semester_settings(id, start_date, total_weeks, periods_per_day, revision) "
                             "VALUES(1, ?, ?, ?, 0)");
            insert.bind(1, settings.startDate().toString())
                .bind(2, settings.totalWeeks())
                .bind(3, settings.periodsPerDay());
            insert.run();
        }
        Statement slot(database, "INSERT INTO semester_time_slots(semester_id, weekday, period) VALUES(1, ?, ?)");
        for (const auto& [weekday, period] : settings.allowedSlots()) {
            slot.reset();
            slot.bind(1, weekday).bind(2, period);
            slot.run();
        }
    }

    void operator()(const Create<TeacherData>& command) {
        const TeacherData cleaned = Teacher(kPendingId, command.data).data();
        affected.push_back(insertTeacherRow(database, cleaned));
    }
    void operator()(const Update<TeacherData>& command) {
        const TeacherData cleaned = Teacher(command.id, command.data).data();
        ensureExists(database, "teachers", command.id);
        Statement update(database, "UPDATE teachers SET code = ?, name = ? WHERE id = ?");
        update.bind(1, cleaned.code).bind(2, cleaned.name).bind(3, command.id);
        update.run();
        Statement clear(database, "DELETE FROM teacher_unavailability WHERE teacher_id = ?");
        clear.bind(1, command.id);
        clear.run();
        writeUnavailability(database,
                            "INSERT INTO teacher_unavailability(teacher_id, weekday, start_period, duration, "
                            "week_from, week_to, week_rule) VALUES(?, ?, ?, ?, ?, ?, ?)",
                            command.id, cleaned.unavailability);
        affected.push_back(command.id);
    }
    void operator()(const Delete<Teacher>& command) { removeRow("teachers", command.id); }

    void operator()(const Create<StudentGroupData>& command) {
        const StudentGroupData cleaned = StudentGroup(kPendingId, command.data).data();
        Statement statement(database, "INSERT INTO student_groups(code, name, student_count) VALUES(?, ?, ?)");
        statement.bind(1, cleaned.code).bind(2, cleaned.name).bind(3, cleaned.studentCount);
        statement.run();
        affected.push_back(sqlite3_last_insert_rowid(database));
    }
    void operator()(const Update<StudentGroupData>& command) {
        const StudentGroupData cleaned = StudentGroup(command.id, command.data).data();
        ensureExists(database, "student_groups", command.id);
        Statement statement(database, "UPDATE student_groups SET code = ?, name = ?, student_count = ? WHERE id = ?");
        statement.bind(1, cleaned.code).bind(2, cleaned.name).bind(3, cleaned.studentCount).bind(4, command.id);
        statement.run();
        affected.push_back(command.id);
    }
    void operator()(const Delete<StudentGroup>& command) { removeRow("student_groups", command.id); }

    void operator()(const Create<ClassroomData>& command) {
        const ClassroomData cleaned = Classroom(kPendingId, command.data).data();
        affected.push_back(insertClassroomRow(database, cleaned));
    }
    void operator()(const Update<ClassroomData>& command) {
        const ClassroomData cleaned = Classroom(command.id, command.data).data();
        ensureExists(database, "classrooms", command.id);
        Statement update(database, "UPDATE classrooms SET code = ?, name = ?, capacity = ?, room_type = ? WHERE id = ?");
        update.bind(1, cleaned.code)
            .bind(2, cleaned.name)
            .bind(3, cleaned.capacity)
            .bind(4, snapshot::roomTypeName(cleaned.roomType))
            .bind(5, command.id);
        update.run();
        Statement clear(database, "DELETE FROM classroom_unavailability WHERE classroom_id = ?");
        clear.bind(1, command.id);
        clear.run();
        writeUnavailability(database,
                            "INSERT INTO classroom_unavailability(classroom_id, weekday, start_period, duration, "
                            "week_from, week_to, week_rule) VALUES(?, ?, ?, ?, ?, ?, ?)",
                            command.id, cleaned.unavailability);
        affected.push_back(command.id);
    }
    void operator()(const Delete<Classroom>& command) { removeRow("classrooms", command.id); }

    void operator()(const Create<CourseData>& command) {
        const CourseData& cleaned = validateCourse(kPendingId, command.data);
        Statement statement(database,
                            "INSERT INTO courses(code, name, teacher_id, group_id, weekly_periods, session_periods, "
                            "required_room_type, week_from, week_to, week_rule) VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, ?)");
        statement.bind(1, cleaned.code)
            .bind(2, cleaned.name)
            .bind(3, cleaned.teacherId)
            .bind(4, cleaned.groupId)
            .bind(5, cleaned.weeklyPeriods)
            .bind(6, cleaned.sessionPeriods)
            .bind(7, snapshot::roomTypeName(cleaned.requiredRoomType))
            .bind(8, cleaned.weeks.weekFrom())
            .bind(9, cleaned.weeks.weekTo())
            .bind(10, snapshot::weekRuleName(cleaned.weeks.rule()));
        statement.run();
        affected.push_back(sqlite3_last_insert_rowid(database));
    }
    void operator()(const Update<CourseData>& command) {
        const CourseData& cleaned = validateCourse(command.id, command.data);
        ensureExists(database, "courses", command.id);
        Statement statement(database,
                            "UPDATE courses SET code = ?, name = ?, teacher_id = ?, group_id = ?, weekly_periods = ?, "
                            "session_periods = ?, required_room_type = ?, week_from = ?, week_to = ?, week_rule = ? "
                            "WHERE id = ?");
        statement.bind(1, cleaned.code)
            .bind(2, cleaned.name)
            .bind(3, cleaned.teacherId)
            .bind(4, cleaned.groupId)
            .bind(5, cleaned.weeklyPeriods)
            .bind(6, cleaned.sessionPeriods)
            .bind(7, snapshot::roomTypeName(cleaned.requiredRoomType))
            .bind(8, cleaned.weeks.weekFrom())
            .bind(9, cleaned.weeks.weekTo())
            .bind(10, snapshot::weekRuleName(cleaned.weeks.rule()))
            .bind(11, command.id);
        statement.run();
        affected.push_back(command.id);
    }
    void operator()(const Delete<Course>& command) { removeRow("courses", command.id); }

    void operator()(const ReplaceTeacherUnavailability& command) {
        ensureExists(database, "teachers", command.teacherId);
        Statement clear(database, "DELETE FROM teacher_unavailability WHERE teacher_id = ?");
        clear.bind(1, command.teacherId);
        clear.run();
        writeUnavailability(database,
                            "INSERT INTO teacher_unavailability(teacher_id, weekday, start_period, duration, "
                            "week_from, week_to, week_rule) VALUES(?, ?, ?, ?, ?, ?, ?)",
                            command.teacherId, command.values);
        affected.push_back(command.teacherId);
    }
    void operator()(const ReplaceClassroomUnavailability& command) {
        ensureExists(database, "classrooms", command.classroomId);
        Statement clear(database, "DELETE FROM classroom_unavailability WHERE classroom_id = ?");
        clear.bind(1, command.classroomId);
        clear.run();
        writeUnavailability(database,
                            "INSERT INTO classroom_unavailability(classroom_id, weekday, start_period, duration, "
                            "week_from, week_to, week_rule) VALUES(?, ?, ?, ?, ?, ?, ?)",
                            command.classroomId, command.values);
        affected.push_back(command.classroomId);
    }

    void operator()(const Create<ScheduleEntryData>& command) {
        const ScheduleEntryData& cleaned = validateEntry(kPendingId, command.data);
        insertEntry(cleaned);
    }
    void operator()(const Update<ScheduleEntryData>& command) {
        const ScheduleEntryData& cleaned = validateEntry(command.id, command.data);
        ensureExists(database, "schedule_entries", command.id);
        Statement statement(database,
                            "UPDATE schedule_entries SET course_id = ?, classroom_id = ?, weekday = ?, "
                            "start_period = ?, duration = ? WHERE id = ?");
        statement.bind(1, cleaned.courseId)
            .bind(2, cleaned.classroomId)
            .bind(3, cleaned.slot.weekday())
            .bind(4, cleaned.slot.startPeriod())
            .bind(5, cleaned.slot.duration())
            .bind(6, command.id);
        statement.run();
        affected.push_back(command.id);
    }
    void operator()(const Delete<ScheduleEntry>& command) { removeRow("schedule_entries", command.id); }

private:
    // Domain constructors validate and normalize form input before it reaches SQL.
    static CourseData validateCourse(EntityId id, const CourseData& input) { return Course(id, input).data(); }
    static ScheduleEntryData validateEntry(EntityId id, const ScheduleEntryData& input) {
        return ScheduleEntry(id, input).data();
    }
    void insertEntry(const ScheduleEntryData& data) {
        Statement statement(database,
                            "INSERT INTO schedule_entries(course_id, classroom_id, weekday, start_period, duration) "
                            "VALUES(?, ?, ?, ?, ?)");
        statement.bind(1, data.courseId)
            .bind(2, data.classroomId)
            .bind(3, data.slot.weekday())
            .bind(4, data.slot.startPeriod())
            .bind(5, data.slot.duration());
        statement.run();
        affected.push_back(sqlite3_last_insert_rowid(database));
    }
    void removeRow(const char* table, EntityId id) {
        Statement statement(database, std::string("DELETE FROM ") + table + " WHERE id = ?");
        statement.bind(1, id);
        statement.run();
        if (sqlite3_changes(database) == 0)
            throw DbError(ErrorCode::NotFound, std::string("资料不存在或已被删除（") + table + " #" + std::to_string(id) + "）");
        affected.push_back(id);
    }
};

bool isConfigureSemester(const CatalogOrScheduleMutation& mutation) {
    const auto* catalog = std::get_if<CatalogMutation>(&mutation);
    return catalog != nullptr && std::holds_alternative<ConfigureSemester>(*catalog);
}

std::vector<EntityId> applyCommand(sqlite3* database, const ScheduleContext& before,
                                   const CatalogOrScheduleMutation& mutation) {
    MutationApplier applier{database, before.semester.has_value(), {}};
    std::visit([&applier](const auto& group) {
        std::visit([&applier](const auto& command) { applier(command); }, group);
    }, mutation);
    return std::move(applier.affected);
}

std::vector<ProposedEntry> readPlanEntries(sqlite3* database, PlanId planId) {
    std::vector<ProposedEntry> entries;
    Statement statement(database,
                        "SELECT entry_index, course_id, classroom_id, weekday, start_period, duration "
                        "FROM schedule_plan_entries WHERE plan_id = ? ORDER BY entry_index");
    statement.bind(1, planId);
    while (statement.step()) {
        entries.push_back(ProposedEntry{statement.integer(0), statement.integer(1), statement.integer(2),
                                        TimeSlot(statement.int32(3), statement.int32(4), statement.int32(5))});
    }
    return entries;
}

bool sameSlot(const TimeSlot& left, const TimeSlot& right) {
    return left.weekday() == right.weekday() && left.startPeriod() == right.startPeriod() &&
           left.duration() == right.duration();
}

StoredPlan loadPlanRow(sqlite3* database, PlanId id) {
    Statement statement(database,
                        "SELECT base_revision, lifecycle, result_status, termination_reason, algorithm_version, "
                        "contract_version, context_json, request_json, result_json, penalty, nodes_visited, "
                        "elapsed_ms, complete_search, optimality_proven, applied_at, applied_revision "
                        "FROM schedule_plans WHERE id = ?");
    statement.bind(1, id);
    if (!statement.step()) throw DbError(ErrorCode::NotFound, "候选方案不存在或已被删除");

    const Revision baseRevision = statement.integer(0);
    const std::string lifecycleText = statement.text(1);
    const std::string statusText = statement.text(2);
    const std::string reasonText = statement.text(3);
    const std::string algorithmVersion = statement.text(4);
    const int contractVersion = statement.int32(5);
    const std::string contextJson = statement.text(6);
    const std::string requestJson = statement.text(7);
    const std::string resultJson = statement.text(8);
    const bool penaltyIsNull = statement.isNull(9);
    const std::int64_t penalty = penaltyIsNull ? 0 : statement.integer(9);
    const std::int64_t nodesVisited = statement.integer(10);
    const std::int64_t elapsedMs = statement.integer(11);
    const bool completeSearch = statement.integer(12) != 0;
    const bool optimalityProven = statement.integer(13) != 0;
    const bool appliedAtIsNull = statement.isNull(14);
    const std::string appliedAt = appliedAtIsNull ? std::string() : statement.text(14);
    const Revision appliedRevision = statement.isNull(15) ? 0 : statement.integer(15);

    if (contractVersion != 1) throw DbError(ErrorCode::StorageError, "候选方案的契约版本不受支持");

    SchedulePlan plan;
    plan.planId = id;
    plan.baseContext = snapshot::parseContext(contextJson);
    plan.request = snapshot::parseRequest(requestJson);
    const snapshot::ResultDocument document = snapshot::parseResult(resultJson);
    plan.algorithmVersion = algorithmVersion;
    plan.contractVersion = contractVersion;
    plan.resultStatus = document.resultStatus;
    plan.terminationReason = document.terminationReason;
    plan.statistics = document.statistics;
    plan.score = document.score;
    plan.unscheduled = document.unscheduled;
    plan.explanation = document.explanation;

    if (plan.baseContext.revision != baseRevision)
        throw DbError(ErrorCode::StorageError, "候选方案的快照版本与数据库记录不一致");
    if (snapshot::planStatusName(plan.resultStatus) != statusText ||
        snapshot::terminationReasonName(plan.terminationReason) != reasonText)
        throw DbError(ErrorCode::StorageError, "候选方案的状态列与结果文档不一致");
    if (plan.statistics.nodesVisited != nodesVisited || plan.statistics.elapsedMs != elapsedMs ||
        plan.statistics.completeSearch != completeSearch ||
        plan.statistics.optimalityProven != optimalityProven)
        throw DbError(ErrorCode::StorageError, "候选方案的搜索统计列与结果文档不一致");
    const bool scoreMismatch = plan.score.has_value()
        ? (penaltyIsNull || plan.score->totalPenalty != penalty)
        : !penaltyIsNull;
    if (scoreMismatch) throw DbError(ErrorCode::StorageError, "候选方案的惩罚列与结果文档不一致");

    const std::vector<ProposedEntry> stored = readPlanEntries(database, id);
    if (stored.size() != document.entries.size())
        throw DbError(ErrorCode::StorageError, "候选明细行数与结果文档不一致");
    for (std::size_t index = 0; index < stored.size(); ++index) {
        const ProposedEntry& left = stored[index];
        const ProposedEntry& right = document.entries[index];
        if (left.entryIndex != right.entryIndex || left.courseId != right.courseId ||
            left.classroomId != right.classroomId || !sameSlot(left.slot, right.slot))
            throw DbError(ErrorCode::StorageError, "候选明细行与结果文档不一致");
    }
    plan.entries = document.entries;
    // storeDraft refuses a plan with entries but no algorithm version, so a stored
    // row that lost it would break reproducibility and decision tracing.
    if (!plan.entries.empty() && plan.algorithmVersion.empty())
        throw DbError(ErrorCode::StorageError, "候选方案缺少算法版本");

    StoredPlan result;
    result.plan = std::move(plan);
    result.lifecycle = snapshot::planLifecycleFromName(lifecycleText);
    if (document.receipt.has_value()) {
        if (result.lifecycle != PlanLifecycle::Applied)
            throw DbError(ErrorCode::StorageError, "非已执行方案携带了执行凭据");
        if (appliedAtIsNull || appliedRevision != document.receipt->appliedRevision ||
            appliedAt != document.receipt->appliedAt)
            throw DbError(ErrorCode::StorageError, "候选方案的执行列与结果文档不一致");
        result.receipt = document.receipt;
    } else if (result.lifecycle == PlanLifecycle::Applied) {
        throw DbError(ErrorCode::StorageError, "已执行方案缺少执行凭据");
    } else if (!appliedAtIsNull || appliedRevision != 0) {
        // Applied-only columns must stay empty for every other lifecycle.
        throw DbError(ErrorCode::StorageError, "未执行方案携带了执行时间或执行版本");
    }
    return result;
}

}  // namespace

Result<std::unique_ptr<SQLiteScheduleRepository>> SQLiteScheduleRepository::open(const std::filesystem::path& path) {
    try {
        return Result<std::unique_ptr<SQLiteScheduleRepository>>::success(
            std::make_unique<SQLiteScheduleRepository>(path));
    } catch (const std::exception& error) {
        return Result<std::unique_ptr<SQLiteScheduleRepository>>::failure(
            plainError(ErrorCode::StorageError, std::string("无法打开数据库：") + error.what(), "repository/sqlite/open"));
    }
}

SQLiteScheduleRepository::SQLiteScheduleRepository(std::filesystem::path path) : connection_(path) {
    connection_.initialize();
}

Result<ScheduleContext> SQLiteScheduleRepository::loadContext() const {
    sqlite3* database = connection_.nativeHandle();
    try {
        Transaction transaction(database);
        ScheduleContext context = readContext(database);
        transaction.commit();
        return Result<ScheduleContext>::success(std::move(context));
    } catch (const DbError& error) {
        return Result<ScheduleContext>::failure(toServiceError(error));
    } catch (const json::JsonError& error) {
        return Result<ScheduleContext>::failure(
            plainError(ErrorCode::StorageError, std::string("数据库快照内容无法解析：") + error.what(),
                       "repository/sqlite/json"));
    } catch (const std::exception& error) {
        return Result<ScheduleContext>::failure(
            plainError(ErrorCode::StorageError, error.what(), "repository/sqlite/context"));
    }
}

Result<MutationReceipt> SQLiteScheduleRepository::applyMutation(const CatalogOrScheduleMutation& mutation,
                                                                Revision expectedRevision,
                                                                const MutationValidator& validator) {
    sqlite3* database = connection_.nativeHandle();
    try {
        Transaction transaction(database);
        const Revision current = readRevision(database);
        if (current != expectedRevision)
            return Result<MutationReceipt>::failure(
                plainError(ErrorCode::StaleContext, "资料已被其他操作更新，请重新加载后重试",
                           "repository/mutation/stale"));
        ScheduleContext before = readContext(database);
        if (!before.semester.has_value() && !isConfigureSemester(mutation))
            return Result<MutationReceipt>::failure(
                plainError(ErrorCode::NotConfigured, "尚未配置学期，请先完成学期设置", "repository/mutation/unconfigured"));

        std::vector<EntityId> affected = applyCommand(database, before, mutation);
        const ScheduleContext after = readContext(database);
        if (validator) {
            const ValidationReport report = validator(before, after);
            if (!report.ok())
                return Result<MutationReceipt>::failure(ServiceError{
                    ErrorCode::ValidationFailed, "修改未通过业务校验", report, "repository/mutation/validation"});
        }
        Statement bump(database, "UPDATE semester_settings SET revision = revision + 1 WHERE id = 1");
        bump.run();
        const Revision newRevision = readRevision(database);
        transaction.commit();
        return Result<MutationReceipt>::success(MutationReceipt{std::move(affected), newRevision});
    } catch (const DbError& error) {
        return Result<MutationReceipt>::failure(toServiceError(error));
    } catch (const std::invalid_argument& error) {
        return Result<MutationReceipt>::failure(
            plainError(ErrorCode::InvalidInput, error.what(), "repository/mutation/input"));
    } catch (const std::exception& error) {
        return Result<MutationReceipt>::failure(
            plainError(ErrorCode::StorageError, error.what(), "repository/mutation/failure"));
    }
}

Result<PlanId> SQLiteScheduleRepository::storeDraft(const SchedulePlan& plan) {
    sqlite3* database = connection_.nativeHandle();
    try {
        if (plan.contractVersion != 1)
            return Result<PlanId>::failure(
                plainError(ErrorCode::InvalidInput, "不支持的快照契约版本", "repository/draft/contract"));
        if (plan.resultStatus == PlanStatus::Cancelled || plan.resultStatus == PlanStatus::InvalidInput)
            return Result<PlanId>::failure(
                plainError(ErrorCode::InvalidInput, "取消或输入无效的结果不保存为候选方案", "repository/draft/status"));
        if (!plan.baseContext.semester.has_value())
            return Result<PlanId>::failure(
                plainError(ErrorCode::NotConfigured, "尚未配置学期，无法保存候选方案", "repository/draft/unconfigured"));
        if (plan.resultStatus == PlanStatus::Complete && !plan.score.has_value())
            return Result<PlanId>::failure(plainError(ErrorCode::InvalidInput, "完整方案必须包含评分明细",
                                                      "repository/draft/score"));
        if (plan.entries.size() > 0 && plan.algorithmVersion.empty())
            return Result<PlanId>::failure(
                plainError(ErrorCode::InvalidInput, "候选方案必须记录算法版本", "repository/draft/algorithm"));

        Transaction transaction(database);
        Statement insert(database,
                         "INSERT INTO schedule_plans(base_revision, lifecycle, result_status, termination_reason, "
                         "algorithm_version, contract_version, context_json, request_json, result_json, penalty, "
                         "nodes_visited, elapsed_ms, complete_search, optimality_proven) "
                         "VALUES(?, 'draft', ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)");
        insert.bind(1, plan.baseContext.revision)
            .bind(2, snapshot::planStatusName(plan.resultStatus))
            .bind(3, snapshot::terminationReasonName(plan.terminationReason))
            .bind(4, plan.algorithmVersion)
            .bind(5, plan.contractVersion)
            .bind(6, snapshot::serializeContext(plan.baseContext))
            .bind(7, snapshot::serializeRequest(plan.request))
            .bind(8, snapshot::serializeResult(plan, std::nullopt));
        if (plan.score.has_value()) insert.bind(9, plan.score->totalPenalty);
        else insert.bindNull(9);
        insert.bind(10, plan.statistics.nodesVisited)
            .bind(11, plan.statistics.elapsedMs)
            .bind(12, plan.statistics.completeSearch ? 1 : 0)
            .bind(13, plan.statistics.optimalityProven ? 1 : 0);
        insert.run();
        const PlanId planId = sqlite3_last_insert_rowid(database);

        Statement entry(database,
                        "INSERT INTO schedule_plan_entries(plan_id, entry_index, course_id, classroom_id, "
                        "weekday, start_period, duration) VALUES(?, ?, ?, ?, ?, ?, ?)");
        for (const auto& item : plan.entries) {
            entry.reset();
            entry.bind(1, planId)
                .bind(2, item.entryIndex)
                .bind(3, item.courseId)
                .bind(4, item.classroomId)
                .bind(5, item.slot.weekday())
                .bind(6, item.slot.startPeriod())
                .bind(7, item.slot.duration());
            entry.run();
        }
        transaction.commit();
        return Result<PlanId>::success(planId);
    } catch (const DbError& error) {
        return Result<PlanId>::failure(toServiceError(error));
    } catch (const std::invalid_argument& error) {
        return Result<PlanId>::failure(plainError(ErrorCode::InvalidInput, error.what(), "repository/draft/input"));
    } catch (const std::exception& error) {
        return Result<PlanId>::failure(
            plainError(ErrorCode::StorageError, error.what(), "repository/draft/failure"));
    }
}

Result<StoredPlan> SQLiteScheduleRepository::loadPlan(PlanId id) const {
    sqlite3* database = connection_.nativeHandle();
    try {
        Transaction transaction(database);
        StoredPlan stored = loadPlanRow(database, id);
        transaction.commit();
        return Result<StoredPlan>::success(std::move(stored));
    } catch (const DbError& error) {
        return Result<StoredPlan>::failure(toServiceError(error));
    } catch (const json::JsonError& error) {
        return Result<StoredPlan>::failure(
            plainError(ErrorCode::StorageError, std::string("候选方案内容无法解析：") + error.what(),
                       "repository/plan/json"));
    } catch (const std::exception& error) {
        return Result<StoredPlan>::failure(
            plainError(ErrorCode::StorageError, error.what(), "repository/plan/failure"));
    }
}

Result<Unit> SQLiteScheduleRepository::rejectDraft(PlanId id) {
    sqlite3* database = connection_.nativeHandle();
    try {
        Transaction transaction(database);
        Statement read(database, "SELECT lifecycle FROM schedule_plans WHERE id = ?");
        read.bind(1, id);
        if (!read.step())
            return Result<Unit>::failure(
                plainError(ErrorCode::NotFound, "候选方案不存在或已被删除", "repository/reject/not-found"));
        const PlanLifecycle lifecycle = snapshot::planLifecycleFromName(read.text(0));
        if (lifecycle == PlanLifecycle::Applied)
            return Result<Unit>::failure(
                plainError(ErrorCode::NotExecutable, "已执行的方案不能拒绝", "repository/reject/applied"));
        if (lifecycle != PlanLifecycle::Rejected) {
            Statement update(database, "UPDATE schedule_plans SET lifecycle = 'rejected' WHERE id = ?");
            update.bind(1, id);
            update.run();
        }
        transaction.commit();
        return Result<Unit>::success(Unit{});
    } catch (const DbError& error) {
        return Result<Unit>::failure(toServiceError(error));
    } catch (const std::exception& error) {
        return Result<Unit>::failure(
            plainError(ErrorCode::StorageError, error.what(), "repository/reject/failure"));
    }
}

Result<CommitReceipt> SQLiteScheduleRepository::commitPlan(PlanId id, Revision expectedBaseRevision,
                                                           const PlanCommitValidator& validator) {
    sqlite3* database = connection_.nativeHandle();
    try {
        Transaction transaction(database);
        const StoredPlan stored = loadPlanRow(database, id);
        if (stored.lifecycle == PlanLifecycle::Applied) {
            CommitReceipt receipt = stored.receipt.value_or(CommitReceipt{});
            receipt.alreadyApplied = true;
            transaction.commit();
            return Result<CommitReceipt>::success(std::move(receipt));
        }
        if (stored.lifecycle != PlanLifecycle::Draft)
            return Result<CommitReceipt>::failure(
                plainError(ErrorCode::NotExecutable, "只有草稿状态的方案可以执行", "repository/commit/lifecycle"));
        if (stored.plan.resultStatus != PlanStatus::Complete)
            return Result<CommitReceipt>::failure(
                plainError(ErrorCode::NotExecutable, "只有完整方案可以执行", "repository/commit/status"));

        const Revision current = readRevision(database);
        if (current != stored.plan.baseContext.revision || current != expectedBaseRevision) {
            Statement mark(database, "UPDATE schedule_plans SET lifecycle = 'stale' WHERE id = ?");
            mark.bind(1, id);
            mark.run();
            transaction.commit();
            return Result<CommitReceipt>::failure(
                plainError(ErrorCode::StaleContext, "资料已更新，该方案已过期，请重新生成", "repository/commit/stale"));
        }
        if (validator) {
            const ScheduleContext currentContext = readContext(database);
            const ValidationReport report = validator(currentContext, stored.plan);
            if (!report.ok())
                return Result<CommitReceipt>::failure(ServiceError{
                    ErrorCode::ValidationFailed, "方案未通过确认校验", report, "repository/commit/validation"});
        }

        std::vector<EntityId> inserted;
        inserted.reserve(stored.plan.entries.size());
        Statement insert(database,
                         "INSERT INTO schedule_entries(course_id, classroom_id, weekday, start_period, duration) "
                         "VALUES(?, ?, ?, ?, ?)");
        for (const auto& item : stored.plan.entries) {
            insert.reset();
            insert.bind(1, item.courseId)
                .bind(2, item.classroomId)
                .bind(3, item.slot.weekday())
                .bind(4, item.slot.startPeriod())
                .bind(5, item.slot.duration());
            insert.run();
            inserted.push_back(sqlite3_last_insert_rowid(database));
        }
        Statement bump(database, "UPDATE semester_settings SET revision = revision + 1 WHERE id = 1");
        bump.run();
        const Revision appliedRevision = readRevision(database);
        CommitReceipt receipt{id, inserted, appliedRevision, utcNow(), false};

        Statement apply(database,
                        "UPDATE schedule_plans SET lifecycle = 'applied', applied_at = ?, applied_revision = ?, "
                        "result_json = ? WHERE id = ?");
        apply.bind(1, receipt.appliedAt)
            .bind(2, receipt.appliedRevision)
            .bind(3, snapshot::serializeResult(stored.plan, receipt))
            .bind(4, id);
        apply.run();
        transaction.commit();
        return Result<CommitReceipt>::success(std::move(receipt));
    } catch (const DbError& error) {
        return Result<CommitReceipt>::failure(toServiceError(error));
    } catch (const json::JsonError& error) {
        return Result<CommitReceipt>::failure(
            plainError(ErrorCode::StorageError, std::string("候选方案内容无法解析：") + error.what(),
                       "repository/commit/json"));
    } catch (const std::exception& error) {
        return Result<CommitReceipt>::failure(
            plainError(ErrorCode::StorageError, error.what(), "repository/commit/failure"));
    }
}

}  // namespace smartschedule
