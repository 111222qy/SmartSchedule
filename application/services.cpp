#include "application/services.h"

#include <algorithm>
#include <fstream>
#include <map>
#include <string>
#include <utility>

namespace smartschedule {
namespace {

ServiceError inputFailure(std::string message, const char* diagnostic) {
    return ServiceError{ErrorCode::InvalidInput, std::move(message), std::nullopt, diagnostic};
}

const char* weekdayName(int weekday) {
    static const char* const names[] = {"周一", "周二", "周三", "周四", "周五", "周六", "周日"};
    return weekday >= 1 && weekday <= 7 ? names[weekday - 1] : "";
}

// RFC 4180 quoting: only fields containing a comma, quote, CR or LF are quoted.
std::string csvField(const std::string& value) {
    if (value.find_first_of(",\"\r\n") == std::string::npos) return value;
    std::string quoted;
    quoted.reserve(value.size() + 2);
    quoted.push_back('"');
    for (const char character : value) {
        if (character == '"') quoted.push_back('"');
        quoted.push_back(character);
    }
    quoted.push_back('"');
    return quoted;
}

}  // namespace

CatalogService::CatalogService(IScheduleRepository& repository, const IConflictChecker& checker)
    : repository_(repository), checker_(checker) {}

Result<MutationReceipt> CatalogService::execute(const CatalogMutation& command, Revision expectedRevision) {
    // A catalog change may not invalidate any existing entry, so the whole
    // schedule is re-validated inside the write transaction.
    const IConflictChecker* checker = &checker_;
    return repository_.applyMutation(CatalogOrScheduleMutation{command}, expectedRevision,
                                     [checker](const ScheduleContext&, const ScheduleContext& after) {
                                         return checker->validateContext(after);
                                     });
}

ScheduleService::ScheduleService(IScheduleRepository& repository, const IConflictChecker& checker)
    : repository_(repository), checker_(checker) {}

Result<MutationReceipt> ScheduleService::execute(const ManualScheduleMutation& command,
                                                 Revision expectedRevision) {
    // Manual editing does not require a fully packed timetable, but it must not
    // break H01-H09 for the stored schedule either.
    const IConflictChecker* checker = &checker_;
    return repository_.applyMutation(CatalogOrScheduleMutation{command}, expectedRevision,
                                     [checker](const ScheduleContext&, const ScheduleContext& after) {
                                         return checker->validateContext(after);
                                     });
}

Result<WeekSchedule> ScheduleService::loadWeek(EntityId groupId, int week) const {
    Result<ScheduleContext> loaded = repository_.loadContext();
    if (!loaded.hasValue()) return Result<WeekSchedule>::failure(loaded.error());
    const ScheduleContext context = std::move(loaded.value());

    if (!context.semester.has_value())
        return Result<WeekSchedule>::failure(
            ServiceError{ErrorCode::NotConfigured, "尚未配置学期，请先完成学期设置", std::nullopt,
                         "service/week/unconfigured"});
    if (week < 1 || week > context.semester->totalWeeks())
        return Result<WeekSchedule>::failure(
            inputFailure("教学周必须在 1 到 " + std::to_string(context.semester->totalWeeks()) + " 之间",
                         "service/week/range"));

    const auto group = std::find_if(context.groups.begin(), context.groups.end(),
                                    [groupId](const StudentGroup& item) { return item.id() == groupId; });
    if (group == context.groups.end())
        return Result<WeekSchedule>::failure(
            ServiceError{ErrorCode::NotFound, "班级不存在或已被删除", std::nullopt, "service/week/group"});

    WeekSchedule schedule{context, groupId, week, {}};
    for (const Course& course : context.courses) {
        if (course.data().groupId != groupId) continue;
        if (!course.data().weeks.activeOn(week)) continue;
        for (const ScheduleEntry& entry : context.currentEntries)
            if (entry.data().courseId == course.id()) schedule.entries.push_back(entry);
    }
    std::sort(schedule.entries.begin(), schedule.entries.end(),
              [](const ScheduleEntry& left, const ScheduleEntry& right) {
                  if (left.data().slot.weekday() != right.data().slot.weekday())
                      return left.data().slot.weekday() < right.data().slot.weekday();
                  if (left.data().slot.startPeriod() != right.data().slot.startPeriod())
                      return left.data().slot.startPeriod() < right.data().slot.startPeriod();
                  return left.id() < right.id();
              });
    return Result<WeekSchedule>::success(std::move(schedule));
}

Result<Unit> ScheduleService::exportWeek(EntityId groupId, int week, const std::filesystem::path& path) const {
    Result<WeekSchedule> loaded = loadWeek(groupId, week);
    if (!loaded.hasValue()) return Result<Unit>::failure(loaded.error());
    const WeekSchedule& schedule = loaded.value();

    std::map<EntityId, const Course*> courses;
    for (const Course& course : schedule.context.courses) courses.emplace(course.id(), &course);
    std::map<EntityId, std::string> teachers, classrooms;
    for (const Teacher& teacher : schedule.context.teachers) teachers.emplace(teacher.id(), teacher.data().name);
    for (const Classroom& classroom : schedule.context.classrooms)
        classrooms.emplace(classroom.id(), classroom.data().name);

    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    if (!stream)
        return Result<Unit>::failure(
            ServiceError{ErrorCode::StorageError, "无法写入导出文件，请检查路径与权限", std::nullopt,
                         "service/export/open"});

    // Byte order mark keeps Excel from mis-detecting the UTF-8 code page.
    stream << "\xEF\xBB\xBF";
    stream << "星期,开始节次,结束节次,课程编号,课程名称,授课教师,教室\r\n";
    for (const ScheduleEntry& entry : schedule.entries) {
        const auto found = courses.find(entry.data().courseId);
        if (found == courses.end())
            return Result<Unit>::failure(
                ServiceError{ErrorCode::StorageError, "课表引用了不存在的课程", std::nullopt,
                             "service/export/dangling"});
        const CourseData& course = found->second->data();
        const auto teacher = teachers.find(course.teacherId);
        const auto classroom = classrooms.find(entry.data().classroomId);
        stream << weekdayName(entry.data().slot.weekday()) << ',' << entry.data().slot.startPeriod() << ','
               << entry.data().slot.endPeriod() << ',' << csvField(course.code) << ',' << csvField(course.name)
               << ',' << csvField(teacher == teachers.end() ? std::string() : teacher->second) << ','
               << csvField(classroom == classrooms.end() ? std::string() : classroom->second) << "\r\n";
    }
    stream.flush();
    if (!stream)
        return Result<Unit>::failure(
            ServiceError{ErrorCode::StorageError, "导出文件写入失败", std::nullopt, "service/export/write"});
    return Result<Unit>::success(Unit{});
}

}  // namespace smartschedule
