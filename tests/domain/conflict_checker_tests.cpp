#include "domain/conflict_checker.h"

#include <iostream>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

using namespace smartschedule;

namespace {

void check(bool value, const std::string& message) {
    if (!value) throw std::runtime_error(message);
}

bool hasIssue(const ValidationReport& report, const std::string& code) {
    for (const auto& issue : report.issues)
        if (issue.constraintCode == code) return true;
    return false;
}

SemesterSettings makeSemester(int totalWeeks = 18, int firstDay = 1, int lastDay = 5,
                              int periods = 10) {
    SemesterSettings::AllowedSlots slots;
    for (int day = firstDay; day <= lastDay; ++day)
        for (int period = 1; period <= periods; ++period) slots.insert({day, period});
    return SemesterSettings(LocalDate(2026, 9, 7), totalWeeks, periods, slots);
}

TeacherData makeTeacherData(const std::string& code = "T01") {
    TeacherData data;
    data.code = code;
    data.name = "Teacher " + code;
    return data;
}

StudentGroupData makeGroupData(int students = 40) {
    StudentGroupData data;
    data.code = "G01";
    data.name = "Group G01";
    data.studentCount = students;
    return data;
}

ClassroomData makeRoomData(int capacity = 50, RoomType type = RoomType::General) {
    ClassroomData data;
    data.code = "R01";
    data.name = "Room R01";
    data.capacity = capacity;
    data.roomType = type;
    return data;
}

CourseData makeCourseData(EntityId teacherId, EntityId groupId, int weekly = 4, int session = 2,
                          RoomType type = RoomType::General) {
    // WeekPattern has no default constructor, so the aggregate is built in one go.
    return CourseData{"C01", "Course C01", teacherId, groupId, weekly, session, type,
                      WeekPattern(1, 18, WeekRule::Every)};
}

// Minimal valid context: one teacher, one group, one room and one course.
ScheduleContext makeContext() {
    ScheduleContext context;
    context.semester = makeSemester();
    context.teachers.emplace_back(1, makeTeacherData());
    context.groups.emplace_back(1, makeGroupData());
    context.classrooms.emplace_back(1, makeRoomData());
    context.courses.emplace_back(1, makeCourseData(1, 1));
    return context;
}

ProposedEntry propose(std::int64_t index, EntityId courseId, EntityId roomId, int weekday,
                      int start, int duration) {
    return ProposedEntry{index, courseId, roomId, TimeSlot(weekday, start, duration)};
}

void testValidContextPasses() {
    const ScheduleContext context = makeContext();
    ConflictChecker checker;
    const ValidationReport report = checker.validateContext(context);
    check(report.ok(), "A valid context must produce no issues");
}

void testMissingSemesterIsReported() {
    ScheduleContext context = makeContext();
    context.semester.reset();
    ConflictChecker checker;
    check(!checker.validateContext(context).ok(), "A context without semester must be rejected");
}

void testH01MissingTeacherReference() {
    ScheduleContext context = makeContext();
    context.courses.clear();
    context.courses.emplace_back(1, makeCourseData(99, 1));
    ConflictChecker checker;
    check(hasIssue(checker.validateContext(context), "H01"), "H01 must report a dangling teacher id");
}

void testH02SlotOutsideAllowedSet() {
    const ScheduleContext context = makeContext();
    ConflictChecker checker;
    // Period 11 is beyond the configured 10 periods.
    const ValidationReport report = checker.checkEntry(context, propose(1, 1, 1, 1, 11, 2), {});
    check(hasIssue(report, "H02"), "H02 must reject a slot outside the allowed set");
}

void testH02DurationMustMatchCourse() {
    const ScheduleContext context = makeContext();
    ConflictChecker checker;
    // Course sessions are 2 periods long, a 3-period session is invalid.
    const ValidationReport report = checker.checkEntry(context, propose(1, 1, 1, 1, 1, 3), {});
    check(hasIssue(report, "H02"), "H02 must reject a duration that differs from the course");
}

void testH03H04H05FromStoredEntry() {
    ScheduleContext context = makeContext();
    context.currentEntries.emplace_back(10, ScheduleEntryData{1, 1, TimeSlot(1, 1, 2)});
    ConflictChecker checker;

    // Same teacher, same group and same room because there is only one of each.
    const ValidationReport report = checker.checkEntry(context, propose(1, 1, 1, 1, 2, 2), {});
    check(hasIssue(report, "H03"), "H03 must detect a teacher overlap");
    check(hasIssue(report, "H04"), "H04 must detect a group overlap");
    check(hasIssue(report, "H05"), "H05 must detect a classroom overlap");
}

void testH06SameCourseOverlap() {
    ScheduleContext context = makeContext();
    context.currentEntries.emplace_back(10, ScheduleEntryData{1, 1, TimeSlot(1, 1, 2)});
    ConflictChecker checker;
    const ValidationReport report = checker.checkEntry(context, propose(1, 1, 1, 1, 2, 2), {});
    check(hasIssue(report, "H06"), "H06 must detect the same course booked twice");
}

void testExcludedEntryIsIgnored() {
    ScheduleContext context = makeContext();
    context.currentEntries.emplace_back(10, ScheduleEntryData{1, 1, TimeSlot(1, 1, 2)});
    ConflictChecker checker;
    const ValidationReport report =
        checker.checkEntry(context, propose(1, 1, 1, 1, 1, 2), {}, EntityId{10});
    check(report.ok(), "Editing a record must not conflict with itself");
}

void testH07CapacityAndRoomType() {
    ScheduleContext context = makeContext();
    context.classrooms.clear();
    context.classrooms.emplace_back(1, makeRoomData(30, RoomType::General));
    ConflictChecker checker;
    check(hasIssue(checker.checkEntry(context, propose(1, 1, 1, 1, 1, 2), {}), "H07"),
          "H07 must reject a classroom that is too small");

    ScheduleContext labContext = makeContext();
    labContext.classrooms.clear();
    labContext.classrooms.emplace_back(1, makeRoomData(50, RoomType::Lab));
    check(hasIssue(checker.checkEntry(labContext, propose(1, 1, 1, 1, 1, 2), {}), "H07"),
          "H07 must reject a classroom with the wrong type");
}

void testH08TeacherUnavailability() {
    ScheduleContext context = makeContext();
    TeacherData teacher = makeTeacherData();
    teacher.unavailability.push_back(Unavailability{TimeSlot(1, 1, 2), WeekPattern(1, 18)});
    context.teachers.clear();
    context.teachers.emplace_back(1, teacher);
    ConflictChecker checker;
    check(hasIssue(checker.checkEntry(context, propose(1, 1, 1, 1, 1, 2), {}), "H08"),
          "H08 must respect teacher unavailability");
}

void testH08RespectsWeekIntersection() {
    ScheduleContext context = makeContext();
    TeacherData teacher = makeTeacherData();
    // The teacher is only blocked on odd weeks.
    teacher.unavailability.push_back(
        Unavailability{TimeSlot(1, 1, 2), WeekPattern(1, 18, WeekRule::Odd)});
    context.teachers.clear();
    context.teachers.emplace_back(1, teacher);

    // Course runs on even weeks only, so there is no overlap.
    context.courses.clear();
    CourseData course = makeCourseData(1, 1);
    course.weeks = WeekPattern(2, 18, WeekRule::Even);
    context.courses.emplace_back(1, course);

    ConflictChecker checker;
    check(checker.checkEntry(context, propose(1, 1, 1, 1, 1, 2), {}).ok(),
          "H08 must not fire when the week sets do not intersect");
}

void testH09RejectsOverload() {
    ScheduleContext context = makeContext();
    // Course needs 4 periods per week, 2 periods per session.
    context.currentEntries.emplace_back(10, ScheduleEntryData{1, 1, TimeSlot(1, 1, 2)});
    context.currentEntries.emplace_back(11, ScheduleEntryData{1, 1, TimeSlot(3, 1, 2)});
    ConflictChecker checker;
    const ValidationReport report = checker.checkEntry(context, propose(1, 1, 1, 5, 1, 2), {});
    check(hasIssue(report, "H09"), "H09 must reject a third session for a 4-period course");
}

void testValidatePlanScopeAndCompleteness() {
    const ScheduleContext context = makeContext();
    ConflictChecker checker;

    // Adding a course that is not a target violates H10.
    const std::vector<ProposedEntry> foreign{propose(1, 1, 1, 1, 1, 2)};
    check(hasIssue(checker.validatePlan(context, foreign, {2}, false), "H10"),
          "H10 must reject additions outside the target courses");

    // One session of two periods does not complete a 4-period course.
    check(hasIssue(checker.validatePlan(context, foreign, {1}, true), "H09"),
          "H09 must reject an incomplete plan when completeness is required");
    check(checker.validatePlan(context, foreign, {1}, false).ok(),
          "An incomplete plan is acceptable when completeness is not required");

    const std::vector<ProposedEntry> full{propose(1, 1, 1, 1, 1, 2), propose(2, 1, 1, 3, 1, 2)};
    check(checker.validatePlan(context, full, {1}, true).ok(),
          "A complete legal plan must pass validation");
}

void testValidatePlanRejectsInternalClash() {
    const ScheduleContext context = makeContext();
    ConflictChecker checker;
    // Two additions at the same time share the single teacher.
    const std::vector<ProposedEntry> clash{propose(1, 1, 1, 1, 1, 2), propose(2, 1, 1, 1, 2, 2)};
    check(hasIssue(checker.validatePlan(context, clash, {1}, false), "H03"),
          "Two additions must not clash with each other");
}

void testStoredEntryDurationMustMatchCourse() {
    const ScheduleContext context = makeContext();
    ConflictChecker checker;
    check(checker.validateContext(context).ok(), "The empty context must be valid");

    // The course declares 2-period sessions, so a stored 3-period entry is invalid
    // even though it was written directly instead of through a candidate check.
    ScheduleContext wrong = makeContext();
    wrong.currentEntries.emplace_back(10, ScheduleEntryData{1, 1, TimeSlot(1, 4, 3)});
    const ValidationReport report = checker.validateContext(wrong);
    check(hasIssue(report, "H02"), "H02 must reject a stored entry whose length differs from the course");

    bool namesEntry = false;
    for (const auto& issue : report.issues) {
        if (issue.type == "InvalidDuration" && !issue.entryIds.empty() && issue.entryIds.front() == 10) {
            namesEntry = true;
        }
    }
    check(namesEntry, "The duration issue must name the offending entry");
}

}  // namespace

int main() {
    try {
        testValidContextPasses();
        testMissingSemesterIsReported();
        testH01MissingTeacherReference();
        testH02SlotOutsideAllowedSet();
        testH02DurationMustMatchCourse();
        testH03H04H05FromStoredEntry();
        testH06SameCourseOverlap();
        testExcludedEntryIsIgnored();
        testH07CapacityAndRoomType();
        testH08TeacherUnavailability();
        testH08RespectsWeekIntersection();
        testH09RejectsOverload();
        testValidatePlanScopeAndCompleteness();
        testValidatePlanRejectsInternalClash();
        testStoredEntryDurationMustMatchCourse();
    } catch (const std::exception& error) {
        std::cerr << "FAILED: " << error.what() << '\n';
        return 1;
    }
    std::cout << "conflict checker tests passed\n";
    return 0;
}
