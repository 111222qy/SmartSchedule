#include "app/ui/editors.h"

#include "app/text.h"
#include "app/ui/dialogs.h"

#include <commdlg.h>

#include <algorithm>
#include <cwctype>
#include <iterator>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace smartschedule::desktop {
namespace {

struct ChoiceList {
    std::vector<std::wstring> labels;
    std::vector<EntityId> ids;
};

std::vector<std::wstring> roomTypeLabels();
std::size_t roomTypeIndex(RoomType type);
std::vector<std::wstring> weekRuleLabels();
std::size_t weekRuleIndex(WeekRule rule);

ChoiceList teacherChoices(const ScheduleContext& context) {
    ChoiceList list;
    for (const Teacher& teacher : context.teachers) {
        list.labels.push_back(toWide(teacher.data().code) + L" " + toWide(teacher.data().name));
        list.ids.push_back(teacher.id());
    }
    return list;
}

ChoiceList groupChoices(const ScheduleContext& context) {
    ChoiceList list;
    for (const StudentGroup& group : context.groups) {
        list.labels.push_back(toWide(group.data().code) + L" " + toWide(group.data().name));
        list.ids.push_back(group.id());
    }
    return list;
}

ChoiceList classroomChoices(const ScheduleContext& context) {
    ChoiceList list;
    for (const Classroom& classroom : context.classrooms) {
        list.labels.push_back(toWide(classroom.data().code) + L" " + toWide(classroom.data().name) + L" (" +
                              roomTypeLabels()[roomTypeIndex(classroom.data().roomType)] + L", " +
                              std::to_wstring(classroom.data().capacity) + L"座)");
        list.ids.push_back(classroom.id());
    }
    return list;
}

std::size_t indexOf(const std::vector<EntityId>& ids, EntityId id) {
    const auto found = std::find(ids.begin(), ids.end(), id);
    return found == ids.end() ? 0 : static_cast<std::size_t>(found - ids.begin());
}

std::vector<std::wstring> roomTypeLabels() { return {L"普通教室", L"实验室", L"体育场馆"}; }
RoomType roomTypeAt(std::size_t index) {
    switch (index) {
    case 1: return RoomType::Lab;
    case 2: return RoomType::Sports;
    default: return RoomType::General;
    }
}
std::size_t roomTypeIndex(RoomType type) {
    switch (type) {
    case RoomType::Lab: return 1;
    case RoomType::Sports: return 2;
    case RoomType::General: break;
    }
    return 0;
}

std::vector<std::wstring> weekRuleLabels() { return {L"每周", L"单周", L"双周"}; }
WeekRule weekRuleAt(std::size_t index) {
    switch (index) {
    case 1: return WeekRule::Odd;
    case 2: return WeekRule::Even;
    default: return WeekRule::Every;
    }
}
std::size_t weekRuleIndex(WeekRule rule) {
    switch (rule) {
    case WeekRule::Odd: return 1;
    case WeekRule::Even: return 2;
    case WeekRule::Every: break;
    }
    return 0;
}

std::wstring weekdayLabel(int weekday) {
    static const wchar_t* const names[] = {L"周一", L"周二", L"周三", L"周四", L"周五", L"周六", L"周日"};
    return weekday >= 1 && weekday <= 7 ? names[weekday - 1] : L"?";
}

int parseDay(const std::wstring& text) {
    if (text.empty() || text.size() > 1) return 0;
    if (text[0] < L'1' || text[0] > L'7') return 0;
    return text[0] - L'0';
}

bool parseDayList(const std::wstring& text, std::set<int>& days) {
    days.clear();
    std::wstring current;
    const std::wstring extended = text + L",";
    for (const wchar_t character : extended) {
        if (character == L',' || character == L'，' || character == L' ' || character == L'、') {
            if (current.empty()) continue;
            const int day = parseDay(current);
            if (day == 0) return false;
            days.insert(day);
            current.clear();
            continue;
        }
        current.push_back(character);
    }
    return !days.empty();
}

std::wstring formatDayList(const SemesterSettings& semester) {
    std::set<int> days;
    for (const auto& [weekday, period] : semester.allowedSlots()) {
        (void)period;
        days.insert(weekday);
    }
    std::wstring text;
    for (const int day : days) {
        if (!text.empty()) text += L",";
        text += static_cast<wchar_t>(L'0' + day);
    }
    return text;
}

const Teacher* findTeacher(const ScheduleContext& context, EntityId id) {
    for (const Teacher& teacher : context.teachers)
        if (teacher.id() == id) return &teacher;
    return nullptr;
}
const StudentGroup* findGroup(const ScheduleContext& context, EntityId id) {
    for (const StudentGroup& group : context.groups)
        if (group.id() == id) return &group;
    return nullptr;
}
const Classroom* findClassroom(const ScheduleContext& context, EntityId id) {
    for (const Classroom& classroom : context.classrooms)
        if (classroom.id() == id) return &classroom;
    return nullptr;
}
const Course* findCourse(const ScheduleContext& context, EntityId id) {
    for (const Course& course : context.courses)
        if (course.id() == id) return &course;
    return nullptr;
}

std::vector<const ScheduleEntry*> groupEntries(const ScheduleContext& context, EntityId groupId) {
    std::vector<const ScheduleEntry*> entries;
    for (const ScheduleEntry& entry : context.currentEntries) {
        const Course* course = findCourse(context, entry.data().courseId);
        if (course == nullptr || course->data().groupId != groupId) continue;
        entries.push_back(&entry);
    }
    std::sort(entries.begin(), entries.end(),
              [](const ScheduleEntry* left, const ScheduleEntry* right) {
                  if (left->data().slot.weekday() != right->data().slot.weekday())
                      return left->data().slot.weekday() < right->data().slot.weekday();
                  if (left->data().slot.startPeriod() != right->data().slot.startPeriod())
                      return left->data().slot.startPeriod() < right->data().slot.startPeriod();
                  return left->id() < right->id();
              });
    return entries;
}

int maxPeriods(const ScheduleContext& context) {
    return context.semester.has_value() ? context.semester->periodsPerDay() : 14;
}

bool confirmDelete(HWND owner, const std::wstring& what) {
    return MessageBoxW(owner, (L"确认删除" + what + L"？此操作不可撤销。").c_str(), L"删除确认",
                       MB_YESNO | MB_ICONQUESTION) == IDYES;
}

// Rejects weekday/period pairs the semester does not allow before the write.
bool checkSlot(HWND owner, const Session& session, int weekday, int start, int duration) {
    if (!session.context().semester.has_value()) return true;
    TimeSlot slot(weekday, start, duration);
    if (session.context().semester->permits(slot)) return true;
    MessageBoxW(owner, L"该时段不在学期允许排课的时段内，请检查星期与节次。", L"输入校验",
                MB_OK | MB_ICONWARNING);
    return false;
}

}  // namespace

void showSessionError(HWND owner, const Session& session) {
    const std::wstring text = session.lastError().empty() ? L"操作未完成。" : session.lastError();
    MessageBoxW(owner, text.c_str(), L"操作被拒绝", MB_OK | MB_ICONWARNING);
}

void showInformation(HWND owner, const std::wstring& text) {
    MessageBoxW(owner, text.c_str(), L"提示", MB_OK | MB_ICONINFORMATION);
}

bool editSemester(HWND owner, Session& session) {
    const ScheduleContext& context = session.context();
    std::vector<FormField> fields;
    const bool configured = context.semester.has_value();
    const SemesterSettings* current = configured ? &*context.semester : nullptr;
    fields.push_back({L"开学日期(周一)", FieldKind::Text,
                      current != nullptr ? toWide(current->startDate().toString()) : L"2026-08-31", {}, 0, 0, 0});
    fields.push_back({L"总周数", FieldKind::Integer,
                      std::to_wstring(current != nullptr ? current->totalWeeks() : 18), {}, 0, 1, 30});
    fields.push_back({L"每日节数", FieldKind::Integer,
                      std::to_wstring(current != nullptr ? current->periodsPerDay() : 10), {}, 0, 1, 14});
    fields.push_back({L"上课星期(1-7)", FieldKind::Text,
                      current != nullptr ? formatDayList(*current) : L"1,2,3,4,5", {}, 0, 0, 0});
    if (!showForm(owner, configured ? L"修改学期设置" : L"学期设置", fields)) return false;

    try {
        const LocalDate start = LocalDate::parse(toUtf8(fields[0].value));
        const int totalWeeks = std::stoi(fields[1].value);
        const int periodsPerDay = std::stoi(fields[2].value);
        std::set<int> days;
        if (!parseDayList(fields[3].value, days)) {
            showInformation(owner, L"上课星期请填写 1 到 7 之间的数字，用逗号分隔，例如 1,2,3,4,5。");
            return false;
        }
        SemesterSettings::AllowedSlots slots;
        for (const int day : days)
            for (int period = 1; period <= periodsPerDay; ++period) slots.emplace(day, period);
        const SemesterSettings settings(start, totalWeeks, periodsPerDay, std::move(slots));
        if (!session.apply(CatalogMutation{ConfigureSemester{settings}})) {
            showSessionError(owner, session);
            return false;
        }
        return true;
    } catch (const std::invalid_argument&) {
        showInformation(owner, L"学期设置不合法：开学日期必须是合法日期且为周一，周数与每日节数需在允许范围内。");
        return false;
    } catch (const std::exception& error) {
        showInformation(owner, toWide(error.what()));
        return false;
    }
}

void manageTeachers(HWND owner, Session& session) {
    ListWindow window;
    window.title = L"教师管理";
    window.columns = {L"工号", L"姓名"};
    window.widths = {150, 300};
    window.hint = L"工号必须唯一；删除仍被课程引用的教师会被拒绝。";
    window.rows = [&session] {
        std::vector<std::vector<std::wstring>> rows;
        for (const Teacher& teacher : session.context().teachers)
            rows.push_back({toWide(teacher.data().code), toWide(teacher.data().name)});
        return rows;
    };
    window.onAdd = [&session, owner] {
        std::vector<FormField> fields{{L"工号", FieldKind::Text, L""}, {L"姓名", FieldKind::Text, L""}};
        if (!showForm(owner, L"新增教师", fields)) return;
        const TeacherData data{toUtf8(fields[0].value), toUtf8(fields[1].value), {}};
        if (!session.apply(CatalogMutation{Create<TeacherData>{data}})) showSessionError(owner, session);
    };
    window.onEdit = [&session, owner](std::size_t index) {
        if (index >= session.context().teachers.size()) return;
        const Teacher& teacher = session.context().teachers[index];
        std::vector<FormField> fields{{L"工号", FieldKind::Text, toWide(teacher.data().code)},
                                      {L"姓名", FieldKind::Text, toWide(teacher.data().name)}};
        if (!showForm(owner, L"修改教师", fields)) return;
        const TeacherData data{toUtf8(fields[0].value), toUtf8(fields[1].value),
                               teacher.data().unavailability};
        if (!session.apply(CatalogMutation{Update<TeacherData>{teacher.id(), data}}))
            showSessionError(owner, session);
    };
    window.onDelete = [&session, owner](std::size_t index) {
        if (index >= session.context().teachers.size()) return;
        const Teacher& teacher = session.context().teachers[index];
        if (!confirmDelete(owner, L"教师 " + toWide(teacher.data().name))) return;
        if (!session.apply(CatalogMutation{Delete<Teacher>{teacher.id()}})) showSessionError(owner, session);
    };
    showListWindow(owner, window);
}

void manageGroups(HWND owner, Session& session) {
    ListWindow window;
    window.title = L"班级管理";
    window.columns = {L"班级编号", L"班级名称", L"人数"};
    window.widths = {150, 250, 90};
    window.hint = L"删除仍被课程引用的班级会被拒绝。";
    window.rows = [&session] {
        std::vector<std::vector<std::wstring>> rows;
        for (const StudentGroup& group : session.context().groups)
            rows.push_back({toWide(group.data().code), toWide(group.data().name),
                            std::to_wstring(group.data().studentCount)});
        return rows;
    };
    window.onAdd = [&session, owner] {
        std::vector<FormField> fields{{L"班级编号", FieldKind::Text, L""},
                                      {L"班级名称", FieldKind::Text, L""},
                                      {L"人数", FieldKind::Integer, L"40", {}, 0, 1, 10000}};
        if (!showForm(owner, L"新增班级", fields)) return;
        if (!session.apply(CatalogMutation{Create<StudentGroupData>{
                StudentGroupData{toUtf8(fields[0].value), toUtf8(fields[1].value), std::stoi(fields[2].value)}}}))
            showSessionError(owner, session);
    };
    window.onEdit = [&session, owner](std::size_t index) {
        if (index >= session.context().groups.size()) return;
        const StudentGroup& group = session.context().groups[index];
        std::vector<FormField> fields{
            {L"班级编号", FieldKind::Text, toWide(group.data().code)},
            {L"班级名称", FieldKind::Text, toWide(group.data().name)},
            {L"人数", FieldKind::Integer, std::to_wstring(group.data().studentCount), {}, 0, 1, 10000}};
        if (!showForm(owner, L"修改班级", fields)) return;
        if (!session.apply(CatalogMutation{Update<StudentGroupData>{
                group.id(), StudentGroupData{toUtf8(fields[0].value), toUtf8(fields[1].value),
                                             std::stoi(fields[2].value)}}}))
            showSessionError(owner, session);
    };
    window.onDelete = [&session, owner](std::size_t index) {
        if (index >= session.context().groups.size()) return;
        const StudentGroup& group = session.context().groups[index];
        if (!confirmDelete(owner, L"班级 " + toWide(group.data().name))) return;
        if (!session.apply(CatalogMutation{Delete<StudentGroup>{group.id()}})) showSessionError(owner, session);
    };
    showListWindow(owner, window);
}

void manageClassrooms(HWND owner, Session& session) {
    ListWindow window;
    window.title = L"教室管理";
    window.columns = {L"教室编号", L"名称", L"容量", L"类型"};
    window.widths = {140, 220, 90, 120};
    window.hint = L"删除仍被课表引用的教室会被拒绝。";
    window.rows = [&session] {
        std::vector<std::vector<std::wstring>> rows;
        for (const Classroom& classroom : session.context().classrooms)
            rows.push_back({toWide(classroom.data().code), toWide(classroom.data().name),
                            std::to_wstring(classroom.data().capacity),
                            roomTypeLabels()[roomTypeIndex(classroom.data().roomType)]});
        return rows;
    };
    window.onAdd = [&session, owner] {
        std::vector<FormField> fields{{L"教室编号", FieldKind::Text, L""},
                                      {L"名称", FieldKind::Text, L""},
                                      {L"容量", FieldKind::Integer, L"50", {}, 0, 1, 10000},
                                      {L"类型", FieldKind::Choice, L"", roomTypeLabels(), 0, 0, 0}};
        if (!showForm(owner, L"新增教室", fields)) return;
        if (!session.apply(CatalogMutation{Create<ClassroomData>{ClassroomData{
                toUtf8(fields[0].value), toUtf8(fields[1].value), std::stoi(fields[2].value),
                roomTypeAt(fields[3].selected), {}}}}))
            showSessionError(owner, session);
    };
    window.onEdit = [&session, owner](std::size_t index) {
        if (index >= session.context().classrooms.size()) return;
        const Classroom& classroom = session.context().classrooms[index];
        std::vector<FormField> fields{
            {L"教室编号", FieldKind::Text, toWide(classroom.data().code)},
            {L"名称", FieldKind::Text, toWide(classroom.data().name)},
            {L"容量", FieldKind::Integer, std::to_wstring(classroom.data().capacity), {}, 0, 1, 10000},
            {L"类型", FieldKind::Choice, L"", roomTypeLabels(), roomTypeIndex(classroom.data().roomType), 0, 0}};
        if (!showForm(owner, L"修改教室", fields)) return;
        if (!session.apply(CatalogMutation{Update<ClassroomData>{
                classroom.id(), ClassroomData{toUtf8(fields[0].value), toUtf8(fields[1].value),
                                              std::stoi(fields[2].value), roomTypeAt(fields[3].selected),
                                              classroom.data().unavailability}}}))
            showSessionError(owner, session);
    };
    window.onDelete = [&session, owner](std::size_t index) {
        if (index >= session.context().classrooms.size()) return;
        const Classroom& classroom = session.context().classrooms[index];
        if (!confirmDelete(owner, L"教室 " + toWide(classroom.data().name))) return;
        if (!session.apply(CatalogMutation{Delete<Classroom>{classroom.id()}})) showSessionError(owner, session);
    };
    showListWindow(owner, window);
}

void manageCourses(HWND owner, Session& session) {
    const ChoiceList teachers = teacherChoices(session.context());
    const ChoiceList groups = groupChoices(session.context());
    if (teachers.ids.empty() || groups.ids.empty()) {
        showInformation(owner, L"请先在“资料”菜单中维护教师和班级，再添加课程。");
        return;
    }
    const int totalWeeks = session.context().semester.has_value() ? session.context().semester->totalWeeks() : 30;

    ListWindow window;
    window.title = L"课程管理";
    window.columns = {L"课程编号", L"名称", L"教师", L"班级", L"周课时", L"每次节数", L"周次"};
    window.widths = {110, 180, 110, 130, 80, 90, 120};
    window.hint = L"周课时必须能被每次节数整除；修改会让已有安排重新接受冲突检查。";
    window.rows = [&session] {
        std::vector<std::vector<std::wstring>> rows;
        for (const Course& course : session.context().courses) {
            const Teacher* teacher = findTeacher(session.context(), course.data().teacherId);
            const StudentGroup* group = findGroup(session.context(), course.data().groupId);
            const WeekPattern& weeks = course.data().weeks;
            rows.push_back({toWide(course.data().code), toWide(course.data().name),
                            teacher != nullptr ? toWide(teacher->data().name) : L"?",
                            group != nullptr ? toWide(group->data().name) : L"?",
                            std::to_wstring(course.data().weeklyPeriods),
                            std::to_wstring(course.data().sessionPeriods),
                            std::to_wstring(weeks.weekFrom()) + L"-" + std::to_wstring(weeks.weekTo()) +
                                weekRuleLabels()[weekRuleIndex(weeks.rule())]});
        }
        return rows;
    };

    const auto runForm = [&session, owner, &teachers, &groups, totalWeeks](
                             const std::wstring& title, const Course* existing) {
        std::vector<FormField> fields;
        fields.push_back({L"课程编号", FieldKind::Text, existing != nullptr ? toWide(existing->data().code) : L""});
        fields.push_back({L"课程名称", FieldKind::Text, existing != nullptr ? toWide(existing->data().name) : L""});
        fields.push_back({L"授课教师", FieldKind::Choice, L"", teachers.labels,
                          existing != nullptr ? indexOf(teachers.ids, existing->data().teacherId) : 0, 0, 0});
        fields.push_back({L"上课班级", FieldKind::Choice, L"", groups.labels,
                          existing != nullptr ? indexOf(groups.ids, existing->data().groupId) : 0, 0, 0});
        fields.push_back({L"每周课时", FieldKind::Integer,
                          std::to_wstring(existing != nullptr ? existing->data().weeklyPeriods : 4), {}, 0, 1, 98});
        fields.push_back({L"每次节数", FieldKind::Integer,
                          std::to_wstring(existing != nullptr ? existing->data().sessionPeriods : 2), {}, 0, 1, 14});
        fields.push_back({L"教室类型", FieldKind::Choice, L"", roomTypeLabels(),
                          existing != nullptr ? roomTypeIndex(existing->data().requiredRoomType) : 0, 0, 0});
        fields.push_back({L"起始周", FieldKind::Integer,
                          std::to_wstring(existing != nullptr ? existing->data().weeks.weekFrom() : 1), {}, 0, 1,
                          30});
        fields.push_back({L"结束周", FieldKind::Integer,
                          std::to_wstring(existing != nullptr ? existing->data().weeks.weekTo() : totalWeeks), {}, 0,
                          1, 30});
        fields.push_back({L"周次规则", FieldKind::Choice, L"", weekRuleLabels(),
                          existing != nullptr ? weekRuleIndex(existing->data().weeks.rule()) : 0, 0, 0});
        if (!showForm(owner, title, fields)) return;

        const int weeklyPeriods = std::stoi(fields[4].value);
        const int sessionPeriods = std::stoi(fields[5].value);
        if (weeklyPeriods % sessionPeriods != 0) {
            showInformation(owner, L"每周课时必须能被每次连续节数整除，例如 4 节 / 每次 2 节。");
            return;
        }
        try {
            const CourseData data{toUtf8(fields[0].value), toUtf8(fields[1].value),
                                  teachers.ids.at(fields[2].selected), groups.ids.at(fields[3].selected),
                                  weeklyPeriods, sessionPeriods, roomTypeAt(fields[6].selected),
                                  WeekPattern(std::stoi(fields[7].value), std::stoi(fields[8].value),
                                              weekRuleAt(fields[9].selected))};
            const bool applied = existing != nullptr
                ? session.apply(CatalogMutation{Update<CourseData>{existing->id(), data}})
                : session.apply(CatalogMutation{Create<CourseData>{data}});
            if (!applied) showSessionError(owner, session);
        } catch (const std::invalid_argument&) {
            showInformation(owner, L"课程参数不合法：请检查周次范围是否有效（单/双周范围内必须存在可上课的周）。");
        } catch (const std::exception& error) {
            showInformation(owner, toWide(error.what()));
        }
    };

    window.onAdd = [&runForm] { runForm(L"新增课程", nullptr); };
    window.onEdit = [&session, &runForm](std::size_t index) {
        if (index >= session.context().courses.size()) return;
        runForm(L"修改课程", &session.context().courses[index]);
    };
    window.onDelete = [&session, owner](std::size_t index) {
        if (index >= session.context().courses.size()) return;
        const Course& course = session.context().courses[index];
        if (!confirmDelete(owner, L"课程 " + toWide(course.data().name))) return;
        if (!session.apply(CatalogMutation{Delete<Course>{course.id()}})) showSessionError(owner, session);
    };
    showListWindow(owner, window);
}

void manageEntries(HWND owner, Session& session) {
    const auto runForm = [&session, owner](const ScheduleEntry* existing, int presetWeekday, int presetPeriod) {
        if (!session.context().semester.has_value()) {
            showInformation(owner, L"请先完成学期设置。");
            return;
        }
        const ChoiceList courses = [&session] {
            ChoiceList list;
            for (const Course& course : session.context().courses) {
                if (course.data().groupId != session.groupId()) continue;
                list.labels.push_back(toWide(course.data().code) + L" " + toWide(course.data().name));
                list.ids.push_back(course.id());
            }
            return list;
        }();
        const ChoiceList rooms = classroomChoices(session.context());
        if (courses.ids.empty()) {
            showInformation(owner, L"当前班级还没有课程，请先在“资料 → 课程管理”中添加。");
            return;
        }
        if (rooms.ids.empty()) {
            showInformation(owner, L"还没有教室，请先在“资料 → 教室管理”中添加。");
            return;
        }

        const int maxPeriod = maxPeriods(session.context());
        std::vector<FormField> fields{
            {L"课程", FieldKind::Choice, L"", courses.labels,
             existing != nullptr ? indexOf(courses.ids, existing->data().courseId) : 0, 0, 0},
            {L"教室", FieldKind::Choice, L"", rooms.labels,
             existing != nullptr ? indexOf(rooms.ids, existing->data().classroomId) : 0, 0, 0},
            {L"星期(1-7)", FieldKind::Integer,
             std::to_wstring(existing != nullptr ? existing->data().slot.weekday() : presetWeekday), {}, 0, 1, 7},
            {L"开始节次", FieldKind::Integer,
             std::to_wstring(existing != nullptr ? existing->data().slot.startPeriod() : presetPeriod), {}, 0, 1,
             maxPeriod},
            {L"连续节数", FieldKind::Integer,
             std::to_wstring(existing != nullptr ? existing->data().slot.duration() : 2), {}, 0, 1, maxPeriod}};
        if (!showForm(owner, existing != nullptr ? L"修改安排" : L"新增安排", fields)) return;

        const int weekday = std::stoi(fields[2].value);
        const int start = std::stoi(fields[3].value);
        const int duration = std::stoi(fields[4].value);
        try {
            if (!checkSlot(owner, session, weekday, start, duration)) return;
            const ScheduleEntryData data{courses.ids.at(fields[0].selected), rooms.ids.at(fields[1].selected),
                                         TimeSlot(weekday, start, duration)};
            const bool applied = existing != nullptr
                ? session.apply(ManualScheduleMutation{Update<ScheduleEntryData>{existing->id(), data}})
                : session.apply(ManualScheduleMutation{Create<ScheduleEntryData>{data}});
            if (!applied) showSessionError(owner, session);
        } catch (const std::invalid_argument& error) {
            showInformation(owner, toWide(error.what()));
        }
    };

    ListWindow window;
    window.title = L"安排管理";
    window.columns = {L"星期", L"节次", L"课程", L"教师", L"教室"};
    window.widths = {80, 90, 200, 120, 140};
    window.hint = L"冲突会以 H03/H04/H05/H08 等编号说明；超额排课会被拒绝（H09）。";
    window.rows = [&session] {
        std::vector<std::vector<std::wstring>> rows;
        for (const ScheduleEntry* entry : groupEntries(session.context(), session.groupId())) {
            const Course* course = findCourse(session.context(), entry->data().courseId);
            const Classroom* room = findClassroom(session.context(), entry->data().classroomId);
            const Teacher* teacher =
                course != nullptr ? findTeacher(session.context(), course->data().teacherId) : nullptr;
            rows.push_back({weekdayLabel(entry->data().slot.weekday()),
                            std::to_wstring(entry->data().slot.startPeriod()) + L"-" +
                                std::to_wstring(entry->data().slot.endPeriod()),
                            course != nullptr ? toWide(course->data().name) : L"?",
                            teacher != nullptr ? toWide(teacher->data().name) : L"?",
                            room != nullptr ? toWide(room->data().name) : L"?"});
        }
        return rows;
    };
    window.onAdd = [&runForm] { runForm(nullptr, 1, 1); };
    window.onEdit = [&session, &runForm](std::size_t index) {
        const auto entries = groupEntries(session.context(), session.groupId());
        if (index >= entries.size()) return;
        runForm(entries[index], 1, 1);
    };
    window.onDelete = [&session, owner](std::size_t index) {
        const auto entries = groupEntries(session.context(), session.groupId());
        if (index >= entries.size()) return;
        const ScheduleEntry* entry = entries[index];
        if (!confirmDelete(owner, L"该课程安排")) return;
        if (!session.apply(ManualScheduleMutation{Delete<ScheduleEntry>{entry->id()}}))
            showSessionError(owner, session);
    };
    showListWindow(owner, window);
}

bool addEntry(HWND owner, Session& session, int weekday, int period) {
    if (!session.context().semester.has_value()) {
        showInformation(owner, L"请先完成学期设置。");
        return false;
    }
    const ChoiceList courses = [&session] {
        ChoiceList list;
        for (const Course& course : session.context().courses) {
            if (course.data().groupId != session.groupId()) continue;
            list.labels.push_back(toWide(course.data().code) + L" " + toWide(course.data().name));
            list.ids.push_back(course.id());
        }
        return list;
    }();
    const ChoiceList rooms = classroomChoices(session.context());
    if (courses.ids.empty() || rooms.ids.empty()) {
        showInformation(owner, L"请先维护课程和教室，再新增安排。");
        return false;
    }
    const int maxPeriod = maxPeriods(session.context());
    const int start = std::min(std::max(period, 1), maxPeriod);
    std::vector<FormField> fields{
        {L"课程", FieldKind::Choice, L"", courses.labels, 0, 0, 0},
        {L"教室", FieldKind::Choice, L"", rooms.labels, 0, 0, 0},
        {L"星期(1-7)", FieldKind::Integer, std::to_wstring(std::min(std::max(weekday, 1), 7)), {}, 0, 1, 7},
        {L"开始节次", FieldKind::Integer, std::to_wstring(start), {}, 0, 1, maxPeriod},
        {L"连续节数", FieldKind::Integer, L"2", {}, 0, 1, maxPeriod}};
    if (!showForm(owner, L"新增安排", fields)) return false;
    const int slotWeekday = std::stoi(fields[2].value);
    const int startPeriod = std::stoi(fields[3].value);
    const int duration = std::stoi(fields[4].value);
    try {
        if (!checkSlot(owner, session, slotWeekday, startPeriod, duration)) return false;
        const ScheduleEntryData data{courses.ids.at(fields[0].selected), rooms.ids.at(fields[1].selected),
                                     TimeSlot(slotWeekday, startPeriod, duration)};
        if (!session.apply(ManualScheduleMutation{Create<ScheduleEntryData>{data}})) {
            showSessionError(owner, session);
            return false;
        }
        return true;
    } catch (const std::invalid_argument& error) {
        showInformation(owner, toWide(error.what()));
        return false;
    }
}

bool exportWeekCsv(HWND owner, Session& session, int week) {
    wchar_t path[1024]{};
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = owner;
    dialog.lpstrFilter = L"CSV 文件 (*.csv)\0*.csv\0所有文件 (*.*)\0*.*\0";
    dialog.lpstrFile = path;
    dialog.nMaxFile = static_cast<DWORD>(std::size(path));
    dialog.lpstrDefExt = L"csv";
    dialog.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_EXPLORER;
    dialog.lpstrTitle = L"导出本周课表";
    if (GetSaveFileNameW(&dialog) == FALSE) return false;
    if (!session.exportWeek(week, std::filesystem::path(path))) {
        showSessionError(owner, session);
        return false;
    }
    showInformation(owner, L"已导出第 " + std::to_wstring(week) + L" 周课表。");
    return true;
}

}  // namespace smartschedule::desktop
