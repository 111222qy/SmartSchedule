#include "domain/model.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <stdexcept>

namespace smartschedule {
namespace {
bool leap(int year) { return year % 4 == 0 && (year % 100 != 0 || year % 400 == 0); }
int monthDays(int year, int month) {
    constexpr int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return days[month - 1] + (month == 2 && leap(year) ? 1 : 0);
}
void require(bool condition, const char* message) {
    if (!condition) throw std::invalid_argument(message);
}
void requireId(EntityId id) { require(id > 0, "Entity ID must be positive"); }
void normalize(std::string& value) {
    const auto notSpace = [](unsigned char c) { return !std::isspace(c); };
    value.erase(value.begin(), std::find_if(value.begin(), value.end(), notSpace));
    value.erase(std::find_if(value.rbegin(), value.rend(), notSpace).base(), value.end());
    require(!value.empty(), "Code and name must not be blank");
}
void roomTypeValid(RoomType type) {
    require(type == RoomType::General || type == RoomType::Lab || type == RoomType::Sports,
            "Unknown room type");
}
}  // namespace

LocalDate::LocalDate(int year, int month, int day) : year_(year), month_(month), day_(day) {
    require(year >= 1900 && year <= 9999, "Year must be between 1900 and 9999");
    require(month >= 1 && month <= 12, "Invalid month");
    require(day >= 1 && day <= monthDays(year, month), "Invalid day");
}

LocalDate LocalDate::parse(const std::string& text) {
    require(text.size() == 10 && text[4] == '-' && text[7] == '-', "Expected YYYY-MM-DD");
    for (std::size_t i = 0; i < text.size(); ++i)
        if (i != 4 && i != 7) require(text[i] >= '0' && text[i] <= '9', "Invalid date digit");
    return LocalDate(std::stoi(text.substr(0, 4)), std::stoi(text.substr(5, 2)),
                     std::stoi(text.substr(8, 2)));
}

int LocalDate::serialDay() const noexcept {
    const int previousYear = year_ - 1;
    int result = 365 * previousYear + previousYear / 4 - previousYear / 100 + previousYear / 400;
    for (int month = 1; month < month_; ++month) result += monthDays(year_, month);
    return result + day_ - 1;
}
int LocalDate::weekday() const noexcept { return serialDay() % 7 + 1; }
std::string LocalDate::toString() const {
    char buffer[16]{};
    std::snprintf(buffer, sizeof(buffer), "%04d-%02d-%02d", year_, month_, day_);
    return buffer;
}

TimeSlot::TimeSlot(int weekday, int startPeriod, int duration)
    : weekday_(weekday), startPeriod_(startPeriod), duration_(duration) {
    require(weekday >= 1 && weekday <= 7, "Weekday must be 1..7");
    require(startPeriod >= 1 && startPeriod <= 14 && duration >= 1 && duration <= 14,
            "Periods and duration must be 1..14");
    require(endPeriod() <= 14, "Session cannot extend beyond period 14");
}
bool TimeSlot::overlaps(const TimeSlot& other) const noexcept {
    return weekday_ == other.weekday_ && startPeriod_ <= other.endPeriod()
           && other.startPeriod_ <= endPeriod();
}

WeekPattern::WeekPattern(int from, int to, WeekRule rule)
    : weekFrom_(from), weekTo_(to), rule_(rule) {
    require(from >= 1 && to >= from && to <= 30, "Invalid week range");
    require(rule == WeekRule::Every || rule == WeekRule::Odd || rule == WeekRule::Even,
            "Unknown week rule");
    require(activeOn(from) || (from < to && activeOn(from + 1)), "Week pattern is empty");
}
bool WeekPattern::activeOn(int week) const noexcept {
    return week >= weekFrom_ && week <= weekTo_ &&
           (rule_ == WeekRule::Every || (rule_ == WeekRule::Odd && week % 2 == 1) ||
            (rule_ == WeekRule::Even && week % 2 == 0));
}
std::vector<int> WeekPattern::activeWeeks(int totalWeeks) const {
    require(totalWeeks >= 1 && totalWeeks <= 30 && weekTo_ <= totalWeeks,
            "Week pattern exceeds semester");
    std::vector<int> weeks;
    for (int week = weekFrom_; week <= weekTo_; ++week)
        if (activeOn(week)) weeks.push_back(week);
    return weeks;
}
bool WeekPattern::intersects(const WeekPattern& other) const noexcept {
    for (int week = std::max(weekFrom_, other.weekFrom_); week <= std::min(weekTo_, other.weekTo_); ++week)
        if (activeOn(week) && other.activeOn(week)) return true;
    return false;
}

SemesterSettings::SemesterSettings(LocalDate startDate, int weeks, int periods, AllowedSlots slots)
    : startDate_(startDate), totalWeeks_(weeks), periodsPerDay_(periods), allowedSlots_(std::move(slots)) {
    require(startDate.weekday() == 1, "Semester must start on a Monday");
    require(weeks >= 1 && weeks <= 30, "Total weeks must be 1..30");
    require(periods >= 1 && periods <= 14, "Periods per day must be 1..14");
    for (const auto& [day, period] : allowedSlots_)
        require(day >= 1 && day <= 7 && period >= 1 && period <= periods, "Invalid allowed slot");
}
bool SemesterSettings::permits(const TimeSlot& slot) const noexcept {
    if (slot.endPeriod() > periodsPerDay_) return false;
    for (int period = slot.startPeriod(); period <= slot.endPeriod(); ++period)
        if (allowedSlots_.count({slot.weekday(), period}) == 0) return false;
    return true;
}
int SemesterSettings::weekFor(const LocalDate& date) const noexcept {
    const int days = date.serialDay() - startDate_.serialDay();
    if (days < 0) return 1;
    return std::clamp(days / 7 + 1, 1, totalWeeks_);
}

Teacher::Teacher(EntityId id, TeacherData data) : id_(id), data_(std::move(data)) {
    requireId(id); normalize(data_.code); normalize(data_.name);
}
StudentGroup::StudentGroup(EntityId id, StudentGroupData data) : id_(id), data_(std::move(data)) {
    requireId(id); normalize(data_.code); normalize(data_.name);
    require(data_.studentCount >= 1 && data_.studentCount <= 10000, "Invalid student count");
}
Classroom::Classroom(EntityId id, ClassroomData data) : id_(id), data_(std::move(data)) {
    requireId(id); normalize(data_.code); normalize(data_.name); roomTypeValid(data_.roomType);
    require(data_.capacity >= 1 && data_.capacity <= 10000, "Invalid classroom capacity");
}
Course::Course(EntityId id, CourseData data) : id_(id), data_(std::move(data)) {
    requireId(id); normalize(data_.code); normalize(data_.name);
    requireId(data_.teacherId); requireId(data_.groupId); roomTypeValid(data_.requiredRoomType);
    require(data_.weeklyPeriods >= 1 && data_.weeklyPeriods <= 98, "Invalid weekly periods");
    require(data_.sessionPeriods >= 1 && data_.sessionPeriods <= 14 &&
            data_.weeklyPeriods % data_.sessionPeriods == 0, "Invalid session length");
}
ScheduleEntry::ScheduleEntry(EntityId id, ScheduleEntryData data) : id_(id), data_(std::move(data)) {
    requireId(id); requireId(data_.courseId); requireId(data_.classroomId);
}

}  // namespace smartschedule
