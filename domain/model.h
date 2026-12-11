#pragma once

#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace smartschedule {

using EntityId = std::int64_t;
using PlanId = std::int64_t;
using Revision = std::int64_t;

enum class WeekRule { Every, Odd, Even };
enum class RoomType { General, Lab, Sports };

class LocalDate {
public:
    LocalDate(int year, int month, int day);
    static LocalDate parse(const std::string& isoDate);
    int year() const noexcept { return year_; }
    int month() const noexcept { return month_; }
    int day() const noexcept { return day_; }
    int weekday() const noexcept;  // Monday=1, Sunday=7.
    int serialDay() const noexcept;
    std::string toString() const;
private:
    int year_, month_, day_;
};

class TimeSlot {
public:
    TimeSlot(int weekday, int startPeriod, int duration);
    int weekday() const noexcept { return weekday_; }
    int startPeriod() const noexcept { return startPeriod_; }
    int duration() const noexcept { return duration_; }
    int endPeriod() const noexcept { return startPeriod_ + duration_ - 1; }
    bool overlaps(const TimeSlot& other) const noexcept;
private:
    int weekday_, startPeriod_, duration_;
};

class WeekPattern {
public:
    WeekPattern(int weekFrom, int weekTo, WeekRule rule = WeekRule::Every);
    int weekFrom() const noexcept { return weekFrom_; }
    int weekTo() const noexcept { return weekTo_; }
    WeekRule rule() const noexcept { return rule_; }
    bool activeOn(int week) const noexcept;
    std::vector<int> activeWeeks(int totalWeeks) const;
    bool intersects(const WeekPattern& other) const noexcept;
private:
    int weekFrom_, weekTo_;
    WeekRule rule_;
};

class SemesterSettings {
public:
    using AllowedSlots = std::set<std::pair<int, int>>;
    SemesterSettings(LocalDate startDate, int totalWeeks, int periodsPerDay,
                     AllowedSlots allowedSlots);
    const LocalDate& startDate() const noexcept { return startDate_; }
    int totalWeeks() const noexcept { return totalWeeks_; }
    int periodsPerDay() const noexcept { return periodsPerDay_; }
    const AllowedSlots& allowedSlots() const noexcept { return allowedSlots_; }
    bool permits(const TimeSlot& slot) const noexcept;
    int weekFor(const LocalDate& date) const noexcept;
private:
    LocalDate startDate_;
    int totalWeeks_, periodsPerDay_;
    AllowedSlots allowedSlots_;
};

struct Unavailability {
    TimeSlot slot;
    WeekPattern weeks;
};

// Draft records carry form input; entities validate and own their private copy.
struct TeacherData {
    std::string code, name;
    std::vector<Unavailability> unavailability;
};
struct StudentGroupData {
    std::string code, name;
    int studentCount;
};
struct ClassroomData {
    std::string code, name;
    int capacity;
    RoomType roomType;
    std::vector<Unavailability> unavailability;
};
struct CourseData {
    std::string code, name;
    EntityId teacherId, groupId;
    int weeklyPeriods, sessionPeriods;
    RoomType requiredRoomType;
    WeekPattern weeks;
};

class Teacher {
public:
    Teacher(EntityId id, TeacherData data);
    EntityId id() const noexcept { return id_; }
    const TeacherData& data() const noexcept { return data_; }
private:
    EntityId id_;
    TeacherData data_;
};

class StudentGroup {
public:
    StudentGroup(EntityId id, StudentGroupData data);
    EntityId id() const noexcept { return id_; }
    const StudentGroupData& data() const noexcept { return data_; }
private:
    EntityId id_;
    StudentGroupData data_;
};

class Classroom {
public:
    Classroom(EntityId id, ClassroomData data);
    EntityId id() const noexcept { return id_; }
    const ClassroomData& data() const noexcept { return data_; }
private:
    EntityId id_;
    ClassroomData data_;
};

class Course {
public:
    Course(EntityId id, CourseData data);
    EntityId id() const noexcept { return id_; }
    const CourseData& data() const noexcept { return data_; }
    int sessionsPerWeek() const noexcept { return data_.weeklyPeriods / data_.sessionPeriods; }
private:
    EntityId id_;
    CourseData data_;
};

struct ScheduleEntryData {
    EntityId courseId, classroomId;
    TimeSlot slot;
};

class ScheduleEntry {
public:
    ScheduleEntry(EntityId id, ScheduleEntryData data);
    EntityId id() const noexcept { return id_; }
    const ScheduleEntryData& data() const noexcept { return data_; }
private:
    EntityId id_;
    ScheduleEntryData data_;
};

// Owning snapshot. Consumers receive const references or a private copy.
struct ScheduleContext {
    Revision revision = 0;
    std::optional<SemesterSettings> semester;
    std::vector<Teacher> teachers;
    std::vector<StudentGroup> groups;
    std::vector<Classroom> classrooms;
    std::vector<Course> courses;
    std::vector<ScheduleEntry> currentEntries;
};

struct ProposedEntry {
    std::int64_t entryIndex;
    EntityId courseId, classroomId;
    TimeSlot slot;
};

}  // namespace smartschedule
