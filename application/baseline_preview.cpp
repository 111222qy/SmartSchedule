#include "application/baseline_preview.h"

namespace smartschedule {

ScheduleContext BaselinePreviewService::exampleContext() const {
    ScheduleContext context;
    SemesterSettings::AllowedSlots slots;
    for (int day = 1; day <= 7; ++day)
        for (int period = 1; period <= 14; ++period) slots.emplace(day, period);
    context.semester.emplace(LocalDate(2026, 8, 31), 20, 14, std::move(slots));
    context.groups.emplace_back(1, StudentGroupData{"G01", "软件一班", 40});
    context.classrooms.emplace_back(1, ClassroomData{"R01", "A-2-305", 50, RoomType::General, {}});
    context.classrooms.emplace_back(2, ClassroomData{"R02", "C-5-237", 60, RoomType::General, {}});
    context.teachers.emplace_back(1, TeacherData{"T01", "张伟", {}});
    context.teachers.emplace_back(2, TeacherData{"T02", "周敏", {}});
    context.teachers.emplace_back(3, TeacherData{"T03", "李静", {}});
    context.courses.emplace_back(1, CourseData{"C01", "数据结构", 1, 1, 4, 2,
        RoomType::General, WeekPattern(1, 18)});
    context.courses.emplace_back(2, CourseData{"C02", "离散数学", 2, 1, 2, 2,
        RoomType::General, WeekPattern(1, 18, WeekRule::Odd)});
    context.courses.emplace_back(3, CourseData{"C03", "大学英语", 3, 1, 2, 2,
        RoomType::General, WeekPattern(1, 18, WeekRule::Even)});
    context.currentEntries.emplace_back(1, ScheduleEntryData{1, 1, TimeSlot(1, 3, 2)});
    context.currentEntries.emplace_back(2, ScheduleEntryData{1, 1, TimeSlot(4, 6, 2)});
    context.currentEntries.emplace_back(3, ScheduleEntryData{2, 2, TimeSlot(2, 1, 2)});
    context.currentEntries.emplace_back(4, ScheduleEntryData{3, 2, TimeSlot(2, 1, 2)});
    return context;
}

}  // namespace smartschedule
