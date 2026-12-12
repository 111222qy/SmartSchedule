#include "app/preview/view_data.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <stdexcept>

namespace smartschedule::desktop {
namespace {
std::wstring wideText(const std::string& text) {
    if (text.empty()) return std::wstring();
    const int length = static_cast<int>(text.size());
    const int count = MultiByteToWideChar(CP_UTF8, 0, text.data(), length, nullptr, 0);
    std::wstring result(static_cast<std::size_t>(count), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), length, result.data(), count);
    return result;
}
template <class T> const T& byId(const std::vector<T>& values, EntityId id) {
    const auto match = std::find_if(values.begin(), values.end(),
        [id](const T& value) { return value.id() == id; });
    if (match == values.end()) throw std::invalid_argument("Preview references a missing entity");
    return *match;
}
}  // namespace

const PeriodInfo* PeriodTable() {
    static constexpr PeriodInfo periods[] = {
        {"08:30", "09:10"}, {"09:15", "09:55"}, {"10:15", "10:55"}, {"11:00", "11:40"},
        {"11:45", "12:25"}, {"14:00", "14:40"}, {"14:45", "15:25"}, {"15:45", "16:25"},
        {"16:30", "17:10"}, {"17:15", "17:55"}, {"18:00", "18:40"}, {"19:00", "19:40"},
        {"19:40", "20:20"}, {"20:30", "21:10"}};
    return periods;
}
TimetableViewData makeViewData(const ScheduleContext& context, EntityId groupId,
                               const LocalDate& today) {
    if (!context.semester) throw std::invalid_argument("Semester is not configured");
    const StudentGroup& selected = byId(context.groups, groupId);
    TimetableViewData result;
    result.groupName = wideText(selected.data().name);
    const auto& settings = *context.semester;
    result.startYear = settings.startDate().year();
    result.startMonth = settings.startDate().month();
    result.startDay = settings.startDate().day();
    result.totalWeeks = settings.totalWeeks();
    result.currentWeek = settings.weekFor(today);
    for (const auto& entry : context.currentEntries) {
        const auto& data = entry.data();
        const auto& course = byId(context.courses, data.courseId);
        if (course.data().groupId != groupId) continue;
        const auto& teacher = byId(context.teachers, course.data().teacherId);
        const auto& room = byId(context.classrooms, data.classroomId);
        result.items.push_back({course.data().name, teacher.data().name, room.data().name,
            data.slot.weekday(), data.slot.startPeriod(), data.slot.duration(),
            static_cast<int>(course.id() % 6), course.data().weeks});
    }
    return result;
}

}  // namespace smartschedule::desktop
