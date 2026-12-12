#pragma once

#include "domain/model.h"

#include <string>

namespace smartschedule::desktop {

inline constexpr int kPeriodCount = 14;
struct PeriodInfo { const char* begin; const char* end; };
const PeriodInfo* PeriodTable();

struct CourseViewItem {
    std::string name, teacher, room;
    int day, period, span, color;
    WeekPattern weeks;
    bool ActiveOn(int week) const noexcept { return weeks.activeOn(week); }
};
struct TimetableViewData {
    std::vector<CourseViewItem> items;
    std::wstring groupName;
    int startYear = 2026, startMonth = 8, startDay = 31;
    int totalWeeks = 20, currentWeek = 1;
};

// Presentation adapter: no persistence, no business writes.
TimetableViewData makeViewData(const ScheduleContext& context, EntityId groupId,
                               const LocalDate& today);

}  // namespace smartschedule::desktop
