#include "domain/conflict_checker.h"

#include <algorithm>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace smartschedule {
namespace {

ConstraintIssue makeIssue(const char* code, const char* type, std::string message) {
    ConstraintIssue issue;
    issue.constraintCode = code;
    issue.type = type;
    issue.message = std::move(message);
    return issue;
}

// Weeks on which both patterns are active. Odd/Even use absolute semester weeks.
std::vector<int> overlappingWeeks(const WeekPattern& left, const WeekPattern& right) {
    std::vector<int> weeks;
    const int from = std::max(left.weekFrom(), right.weekFrom());
    const int to = std::min(left.weekTo(), right.weekTo());
    for (int week = from; week <= to; ++week)
        if (left.activeOn(week) && right.activeOn(week)) weeks.push_back(week);
    return weeks;
}

struct ResourceIndex {
    std::unordered_map<EntityId, const Teacher*> teachers;
    std::unordered_map<EntityId, const StudentGroup*> groups;
    std::unordered_map<EntityId, const Classroom*> classrooms;
    std::unordered_map<EntityId, const Course*> courses;
};

ResourceIndex buildIndex(const ScheduleContext& context) {
    ResourceIndex index;
    for (const auto& item : context.teachers) index.teachers[item.id()] = &item;
    for (const auto& item : context.groups) index.groups[item.id()] = &item;
    for (const auto& item : context.classrooms) index.classrooms[item.id()] = &item;
    for (const auto& item : context.courses) index.courses[item.id()] = &item;
    return index;
}

bool clashes(const Unavailability& blocked, const TimeSlot& slot, const WeekPattern& weeks) {
    return blocked.slot.overlaps(slot) && blocked.weeks.intersects(weeks);
}

// Periods already booked for a course. `excludedEntry` drops one existing record so
// an edit does not count itself; `skipAddition` drops one candidate from additions.
int bookedPeriods(const ScheduleContext& context, EntityId courseId,
                  const std::optional<EntityId>& excludedEntry,
                  const std::vector<ProposedEntry>& additions, std::int64_t skipAddition = -1) {
    int total = 0;
    for (const auto& entry : context.currentEntries) {
        if (excludedEntry && entry.id() == *excludedEntry) continue;
        if (entry.data().courseId == courseId) total += entry.data().slot.duration();
    }
    for (const auto& addition : additions) {
        if (addition.entryIndex == skipAddition) continue;
        if (addition.courseId == courseId) total += addition.slot.duration();
    }
    return total;
}

void checkReferences(const ScheduleContext& context, const SemesterSettings& semester,
                     const ResourceIndex& index, ValidationReport& report) {
    std::unordered_set<std::string> teacherCodes, groupCodes, roomCodes, courseCodes;
    for (const auto& item : context.teachers)
        if (!teacherCodes.insert(item.data().code).second)
            report.issues.push_back(makeIssue("H01", "DuplicateCode",
                "Duplicate teacher code: " + item.data().code));
    for (const auto& item : context.groups)
        if (!groupCodes.insert(item.data().code).second)
            report.issues.push_back(makeIssue("H01", "DuplicateCode",
                "Duplicate student group code: " + item.data().code));
    for (const auto& item : context.classrooms)
        if (!roomCodes.insert(item.data().code).second)
            report.issues.push_back(makeIssue("H01", "DuplicateCode",
                "Duplicate classroom code: " + item.data().code));
    for (const auto& item : context.courses)
        if (!courseCodes.insert(item.data().code).second)
            report.issues.push_back(makeIssue("H01", "DuplicateCode",
                "Duplicate course code: " + item.data().code));

    for (const auto& course : context.courses) {
        const auto& data = course.data();
        ConstraintIssue base = makeIssue("H01", "InvalidReference",
            "Course " + data.code + " refers to a missing record");
        bool broken = false;
        if (index.teachers.count(data.teacherId) == 0) {
            base.resourceIds.push_back(data.teacherId);
            broken = true;
        }
        if (index.groups.count(data.groupId) == 0) {
            base.resourceIds.push_back(data.groupId);
            broken = true;
        }
        if (broken) {
            base.courseIds.push_back(course.id());
            report.issues.push_back(base);
        }
        // Every course must keep at least one active week inside the semester.
        if (course.data().weeks.weekTo() > semester.totalWeeks()) {
            ConstraintIssue outside = makeIssue("H01", "InvalidWeekRange",
                "Course " + data.code + " exceeds the semester week range");
            outside.courseIds.push_back(course.id());
            report.issues.push_back(outside);
        }
    }

    for (const auto& entry : context.currentEntries) {
        const auto& data = entry.data();
        ConstraintIssue base = makeIssue("H01", "InvalidReference",
            "Schedule entry refers to a missing record");
        bool broken = false;
        if (index.courses.count(data.courseId) == 0) {
            base.courseIds.push_back(data.courseId);
            broken = true;
        }
        if (index.classrooms.count(data.classroomId) == 0) {
            base.resourceIds.push_back(data.classroomId);
            broken = true;
        }
        if (broken) {
            base.entryIds.push_back(entry.id());
            report.issues.push_back(base);
        }
    }
}

// H02, H07, H08 and H09 for one candidate against the current context.
void checkCandidate(const SemesterSettings& semester, const ResourceIndex& index,
                    const ScheduleContext& context, const ProposedEntry& candidate,
                    const std::vector<ProposedEntry>& additions,
                    const std::optional<EntityId>& excludedEntry, ValidationReport& report) {
    const auto courseIt = index.courses.find(candidate.courseId);
    if (courseIt == index.courses.end()) {
        ConstraintIssue missing = makeIssue("H01", "InvalidReference",
            "Candidate refers to a missing course");
        missing.courseIds.push_back(candidate.courseId);
        missing.proposedIndices.push_back(candidate.entryIndex);
        report.issues.push_back(missing);
        return;
    }
    const Course& course = *courseIt->second;
    const auto roomIt = index.classrooms.find(candidate.classroomId);
    if (roomIt == index.classrooms.end()) {
        ConstraintIssue missing = makeIssue("H01", "InvalidReference",
            "Candidate refers to a missing classroom");
        missing.courseIds.push_back(candidate.courseId);
        missing.resourceIds.push_back(candidate.classroomId);
        missing.proposedIndices.push_back(candidate.entryIndex);
        report.issues.push_back(missing);
        return;
    }
    const Classroom& room = *roomIt->second;
    const StudentGroup* group = nullptr;
    if (const auto it = index.groups.find(course.data().groupId); it != index.groups.end())
        group = it->second;

    // H02: the whole span must sit inside the allowed slot set.
    if (!semester.permits(candidate.slot)) {
        ConstraintIssue outside = makeIssue("H02", "SlotNotAllowed",
            "Candidate uses a period outside the semester allowed slots");
        outside.courseIds.push_back(course.id());
        outside.proposedIndices.push_back(candidate.entryIndex);
        outside.overlap = candidate.slot;
        report.issues.push_back(outside);
    }
    // A session must match the course's declared length exactly.
    if (candidate.slot.duration() != course.data().sessionPeriods) {
        ConstraintIssue length = makeIssue("H02", "InvalidDuration",
            "Session length does not match the course session length");
        length.courseIds.push_back(course.id());
        length.proposedIndices.push_back(candidate.entryIndex);
        length.overlap = candidate.slot;
        report.issues.push_back(length);
    }

    // H07: capacity and exact room type.
    if (group != nullptr && room.data().capacity < group->data().studentCount) {
        ConstraintIssue capacity = makeIssue("H07", "CapacityExceeded",
            "Classroom " + room.data().code + " is too small for the group");
        capacity.courseIds.push_back(course.id());
        capacity.resourceIds.push_back(room.id());
        capacity.proposedIndices.push_back(candidate.entryIndex);
        report.issues.push_back(capacity);
    }
    if (room.data().roomType != course.data().requiredRoomType) {
        ConstraintIssue type = makeIssue("H07", "RoomTypeMismatch",
            "Classroom " + room.data().code + " does not match the required room type");
        type.courseIds.push_back(course.id());
        type.resourceIds.push_back(room.id());
        type.proposedIndices.push_back(candidate.entryIndex);
        report.issues.push_back(type);
    }

    // H08: teacher and classroom unavailability.
    if (const auto it = index.teachers.find(course.data().teacherId); it != index.teachers.end()) {
        for (const auto& blocked : it->second->data().unavailability) {
            if (!clashes(blocked, candidate.slot, course.data().weeks)) continue;
            ConstraintIssue issue = makeIssue("H08", "TeacherUnavailable",
                "Teacher " + it->second->data().code + " is unavailable at that time");
            issue.courseIds.push_back(course.id());
            issue.resourceIds.push_back(it->second->id());
            issue.proposedIndices.push_back(candidate.entryIndex);
            issue.overlappingWeeks = overlappingWeeks(blocked.weeks, course.data().weeks);
            issue.overlap = candidate.slot;
            report.issues.push_back(issue);
            break;
        }
    }
    for (const auto& blocked : room.data().unavailability) {
        if (!clashes(blocked, candidate.slot, course.data().weeks)) continue;
        ConstraintIssue issue = makeIssue("H08", "ClassroomUnavailable",
            "Classroom " + room.data().code + " is unavailable at that time");
        issue.courseIds.push_back(course.id());
        issue.resourceIds.push_back(room.id());
        issue.proposedIndices.push_back(candidate.entryIndex);
        issue.overlappingWeeks = overlappingWeeks(blocked.weeks, course.data().weeks);
        issue.overlap = candidate.slot;
        report.issues.push_back(issue);
        break;
    }

    // H09: booking must not exceed the weekly requirement. The candidate itself is
    // excluded from `additions` when it is already part of that list.
    const int booked = bookedPeriods(context, course.id(), excludedEntry, additions,
                                     candidate.entryIndex) +
                       candidate.slot.duration();
    if (booked > course.data().weeklyPeriods) {
        ConstraintIssue overload = makeIssue("H09", "WeeklyPeriodsExceeded",
            "Course " + course.data().code + " exceeds its weekly periods");
        overload.courseIds.push_back(course.id());
        overload.proposedIndices.push_back(candidate.entryIndex);
        report.issues.push_back(overload);
    }
}

}  // namespace

ValidationReport ConflictChecker::validateContext(const ScheduleContext& context) const {
    ValidationReport report;
    if (!context.semester) {
        report.issues.push_back(makeIssue("H01", "NotConfigured",
            "Semester settings are missing"));
        return report;
    }
    const SemesterSettings& semester = *context.semester;
    const ResourceIndex index = buildIndex(context);
    checkReferences(context, semester, index, report);

    // H02 for the stored schedule.
    for (const auto& entry : context.currentEntries) {
        // The stored schedule must obey the same session length rule the candidate
        // path applies, otherwise a manual write could bypass it.
        const auto courseIt = index.courses.find(entry.data().courseId);
        if (courseIt != index.courses.end() &&
            entry.data().slot.duration() != courseIt->second->data().sessionPeriods) {
            ConstraintIssue length = makeIssue("H02", "InvalidDuration",
                "Stored entry length does not match the course session length");
            length.entryIds.push_back(entry.id());
            length.courseIds.push_back(entry.data().courseId);
            length.overlap = entry.data().slot;
            report.issues.push_back(length);
        }
        if (semester.permits(entry.data().slot)) continue;
        ConstraintIssue outside = makeIssue("H02", "SlotNotAllowed",
            "Stored entry uses a period outside the semester allowed slots");
        outside.entryIds.push_back(entry.id());
        outside.courseIds.push_back(entry.data().courseId);
        outside.overlap = entry.data().slot;
        report.issues.push_back(outside);
    }

    // H03–H06 and H07–H09 between stored entries.
    for (std::size_t i = 0; i < context.currentEntries.size(); ++i) {
        const ScheduleEntry& left = context.currentEntries[i];
        const auto leftCourseIt = index.courses.find(left.data().courseId);
        if (leftCourseIt == index.courses.end()) continue;
        const Course& leftCourse = *leftCourseIt->second;

        for (std::size_t j = i + 1; j < context.currentEntries.size(); ++j) {
            const ScheduleEntry& right = context.currentEntries[j];
            const auto rightCourseIt = index.courses.find(right.data().courseId);
            if (rightCourseIt == index.courses.end()) continue;
            const Course& rightCourse = *rightCourseIt->second;
            if (!left.data().slot.overlaps(right.data().slot)) continue;
            const std::vector<int> weeks =
                overlappingWeeks(leftCourse.data().weeks, rightCourse.data().weeks);
            if (weeks.empty()) continue;

            const std::vector<EntityId> both{left.id(), right.id()};
            if (leftCourse.data().teacherId == rightCourse.data().teacherId) {
                report.issues.push_back([&] {
                    ConstraintIssue issue = makeIssue("H03", "TeacherConflict",
                        "Teacher is booked twice in the same slot");
                    issue.courseIds = {leftCourse.id(), rightCourse.id()};
                    issue.entryIds = both;
                    issue.resourceIds = {leftCourse.data().teacherId};
                    issue.overlappingWeeks = weeks;
                    issue.overlap = left.data().slot;
                    return issue;
                }());
            }
            if (leftCourse.data().groupId == rightCourse.data().groupId) {
                ConstraintIssue issue = makeIssue("H04", "GroupConflict",
                    "Student group is booked twice in the same slot");
                issue.courseIds = {leftCourse.id(), rightCourse.id()};
                issue.entryIds = both;
                issue.resourceIds = {leftCourse.data().groupId};
                issue.overlappingWeeks = weeks;
                issue.overlap = left.data().slot;
                report.issues.push_back(issue);
            }
            if (left.data().classroomId == right.data().classroomId) {
                ConstraintIssue issue = makeIssue("H05", "ClassroomConflict",
                    "Classroom is booked twice in the same slot");
                issue.courseIds = {leftCourse.id(), rightCourse.id()};
                issue.entryIds = both;
                issue.resourceIds = {left.data().classroomId};
                issue.overlappingWeeks = weeks;
                issue.overlap = left.data().slot;
                report.issues.push_back(issue);
            }
            if (leftCourse.id() == rightCourse.id()) {
                ConstraintIssue issue = makeIssue("H06", "CourseConflict",
                    "The same course is booked twice in the same slot");
                issue.courseIds = {leftCourse.id()};
                issue.entryIds = both;
                issue.overlappingWeeks = weeks;
                issue.overlap = left.data().slot;
                report.issues.push_back(issue);
            }
        }
    }

    // H07 and H08 for stored entries.
    for (const auto& entry : context.currentEntries) {
        const auto courseIt = index.courses.find(entry.data().courseId);
        const auto roomIt = index.classrooms.find(entry.data().classroomId);
        if (courseIt == index.courses.end() || roomIt == index.classrooms.end()) continue;
        const Course& course = *courseIt->second;
        const Classroom& room = *roomIt->second;

        if (const auto groupIt = index.groups.find(course.data().groupId); groupIt != index.groups.end()) {
            if (room.data().capacity < groupIt->second->data().studentCount) {
                ConstraintIssue capacity = makeIssue("H07", "CapacityExceeded",
                    "Classroom " + room.data().code + " is too small for the group");
                capacity.courseIds.push_back(course.id());
                capacity.entryIds.push_back(entry.id());
                capacity.resourceIds.push_back(room.id());
                report.issues.push_back(capacity);
            }
        }
        if (room.data().roomType != course.data().requiredRoomType) {
            ConstraintIssue type = makeIssue("H07", "RoomTypeMismatch",
                "Classroom " + room.data().code + " does not match the required room type");
            type.courseIds.push_back(course.id());
            type.entryIds.push_back(entry.id());
            type.resourceIds.push_back(room.id());
            report.issues.push_back(type);
        }
        if (const auto teacherIt = index.teachers.find(course.data().teacherId);
            teacherIt != index.teachers.end()) {
            for (const auto& blocked : teacherIt->second->data().unavailability) {
                if (!clashes(blocked, entry.data().slot, course.data().weeks)) continue;
                ConstraintIssue issue = makeIssue("H08", "TeacherUnavailable",
                    "Teacher " + teacherIt->second->data().code + " is unavailable at that time");
                issue.courseIds.push_back(course.id());
                issue.entryIds.push_back(entry.id());
                issue.resourceIds.push_back(teacherIt->second->id());
                issue.overlappingWeeks = overlappingWeeks(blocked.weeks, course.data().weeks);
                issue.overlap = entry.data().slot;
                report.issues.push_back(issue);
                break;
            }
        }
        for (const auto& blocked : room.data().unavailability) {
            if (!clashes(blocked, entry.data().slot, course.data().weeks)) continue;
            ConstraintIssue issue = makeIssue("H08", "ClassroomUnavailable",
                "Classroom " + room.data().code + " is unavailable at that time");
            issue.courseIds.push_back(course.id());
            issue.entryIds.push_back(entry.id());
            issue.resourceIds.push_back(room.id());
            issue.overlappingWeeks = overlappingWeeks(blocked.weeks, course.data().weeks);
            issue.overlap = entry.data().slot;
            report.issues.push_back(issue);
            break;
        }
    }

    // H09 for the stored schedule: never above the weekly requirement.
    for (const auto& course : context.courses) {
        const int booked = bookedPeriods(context, course.id(), std::nullopt, {});
        if (booked > course.data().weeklyPeriods) {
            ConstraintIssue overload = makeIssue("H09", "WeeklyPeriodsExceeded",
                "Course " + course.data().code + " exceeds its weekly periods");
            overload.courseIds.push_back(course.id());
            report.issues.push_back(overload);
        }
    }
    return report;
}

ValidationReport ConflictChecker::checkEntry(const ScheduleContext& context,
                                             const ProposedEntry& candidate,
                                             const std::vector<ProposedEntry>& additionalEntries,
                                             std::optional<EntityId> excludedEntryId) const {
    ValidationReport report;
    if (!context.semester) {
        report.issues.push_back(makeIssue("H01", "NotConfigured",
            "Semester settings are missing"));
        return report;
    }
    const SemesterSettings& semester = *context.semester;
    const ResourceIndex index = buildIndex(context);

    checkCandidate(semester, index, context, candidate, additionalEntries, excludedEntryId, report);

    const auto courseIt = index.courses.find(candidate.courseId);
    if (courseIt == index.courses.end()) return report;
    const Course& course = *courseIt->second;

    // H03–H06 against stored entries, skipping the record being edited.
    for (const auto& entry : context.currentEntries) {
        if (excludedEntryId && entry.id() == *excludedEntryId) continue;
        if (!entry.data().slot.overlaps(candidate.slot)) continue;
        const auto otherIt = index.courses.find(entry.data().courseId);
        if (otherIt == index.courses.end()) continue;
        const Course& other = *otherIt->second;
        const std::vector<int> weeks =
            overlappingWeeks(course.data().weeks, other.data().weeks);
        if (weeks.empty()) continue;

        if (course.data().teacherId == other.data().teacherId) {
            ConstraintIssue issue = makeIssue("H03", "TeacherConflict",
                "Teacher is already booked in that slot");
            issue.courseIds = {course.id(), other.id()};
            issue.entryIds = {entry.id()};
            issue.resourceIds = {course.data().teacherId};
            issue.proposedIndices = {candidate.entryIndex};
            issue.overlappingWeeks = weeks;
            issue.overlap = candidate.slot;
            report.issues.push_back(issue);
        }
        if (course.data().groupId == other.data().groupId) {
            ConstraintIssue issue = makeIssue("H04", "GroupConflict",
                "Student group is already booked in that slot");
            issue.courseIds = {course.id(), other.id()};
            issue.entryIds = {entry.id()};
            issue.resourceIds = {course.data().groupId};
            issue.proposedIndices = {candidate.entryIndex};
            issue.overlappingWeeks = weeks;
            issue.overlap = candidate.slot;
            report.issues.push_back(issue);
        }
        if (candidate.classroomId == entry.data().classroomId) {
            ConstraintIssue issue = makeIssue("H05", "ClassroomConflict",
                "Classroom is already booked in that slot");
            issue.courseIds = {course.id(), other.id()};
            issue.entryIds = {entry.id()};
            issue.resourceIds = {candidate.classroomId};
            issue.proposedIndices = {candidate.entryIndex};
            issue.overlappingWeeks = weeks;
            issue.overlap = candidate.slot;
            report.issues.push_back(issue);
        }
        if (course.id() == other.id()) {
            ConstraintIssue issue = makeIssue("H06", "CourseConflict",
                "The same course is already booked in that slot");
            issue.courseIds = {course.id()};
            issue.entryIds = {entry.id()};
            issue.proposedIndices = {candidate.entryIndex};
            issue.overlappingWeeks = weeks;
            issue.overlap = candidate.slot;
            report.issues.push_back(issue);
        }
    }

    // H03–H06 against the other additions of the same plan.
    for (const auto& other : additionalEntries) {
        if (other.entryIndex == candidate.entryIndex) continue;
        if (!other.slot.overlaps(candidate.slot)) continue;
        const auto otherIt = index.courses.find(other.courseId);
        if (otherIt == index.courses.end()) continue;
        const Course& otherCourse = *otherIt->second;
        const std::vector<int> weeks =
            overlappingWeeks(course.data().weeks, otherCourse.data().weeks);
        if (weeks.empty()) continue;

        const std::vector<std::int64_t> indices{candidate.entryIndex, other.entryIndex};
        if (course.data().teacherId == otherCourse.data().teacherId) {
            ConstraintIssue issue = makeIssue("H03", "TeacherConflict",
                "Teacher is booked twice in the same plan");
            issue.courseIds = {course.id(), otherCourse.id()};
            issue.proposedIndices = indices;
            issue.resourceIds = {course.data().teacherId};
            issue.overlappingWeeks = weeks;
            issue.overlap = candidate.slot;
            report.issues.push_back(issue);
        }
        if (course.data().groupId == otherCourse.data().groupId) {
            ConstraintIssue issue = makeIssue("H04", "GroupConflict",
                "Student group is booked twice in the same plan");
            issue.courseIds = {course.id(), otherCourse.id()};
            issue.proposedIndices = indices;
            issue.resourceIds = {course.data().groupId};
            issue.overlappingWeeks = weeks;
            issue.overlap = candidate.slot;
            report.issues.push_back(issue);
        }
        if (candidate.classroomId == other.classroomId) {
            ConstraintIssue issue = makeIssue("H05", "ClassroomConflict",
                "Classroom is booked twice in the same plan");
            issue.courseIds = {course.id(), otherCourse.id()};
            issue.proposedIndices = indices;
            issue.resourceIds = {candidate.classroomId};
            issue.overlappingWeeks = weeks;
            issue.overlap = candidate.slot;
            report.issues.push_back(issue);
        }
        if (course.id() == otherCourse.id()) {
            ConstraintIssue issue = makeIssue("H06", "CourseConflict",
                "The same course is booked twice in the same plan");
            issue.courseIds = {course.id()};
            issue.proposedIndices = indices;
            issue.overlappingWeeks = weeks;
            issue.overlap = candidate.slot;
            report.issues.push_back(issue);
        }
    }
    return report;
}

ValidationReport ConflictChecker::validatePlan(const ScheduleContext& context,
                                               const std::vector<ProposedEntry>& additions,
                                               const std::vector<EntityId>& targetCourseIds,
                                               bool requireComplete) const {
    ValidationReport report = validateContext(context);
    if (!context.semester) return report;

    const SemesterSettings& semester = *context.semester;
    const ResourceIndex index = buildIndex(context);
    const std::unordered_set<EntityId> targets(targetCourseIds.begin(), targetCourseIds.end());

    for (const auto& addition : additions) {
        // H10: a plan may only add entries for the courses it targets.
        if (targets.count(addition.courseId) == 0) {
            ConstraintIssue outside = makeIssue("H10", "OutOfScope",
                "Plan adds an entry for a course outside the target set");
            outside.courseIds.push_back(addition.courseId);
            outside.proposedIndices.push_back(addition.entryIndex);
            report.issues.push_back(outside);
            continue;
        }
        checkCandidate(semester, index, context, addition, additions, std::nullopt, report);
    }

    // H03–H06 between additions and stored entries, and between additions.
    for (std::size_t i = 0; i < additions.size(); ++i) {
        const ProposedEntry& left = additions[i];
        const auto leftIt = index.courses.find(left.courseId);
        if (leftIt == index.courses.end()) continue;
        const Course& leftCourse = *leftIt->second;

        for (const auto& entry : context.currentEntries) {
            if (!entry.data().slot.overlaps(left.slot)) continue;
            const auto otherIt = index.courses.find(entry.data().courseId);
            if (otherIt == index.courses.end()) continue;
            const Course& other = *otherIt->second;
            const std::vector<int> weeks =
                overlappingWeeks(leftCourse.data().weeks, other.data().weeks);
            if (weeks.empty()) continue;
            if (leftCourse.data().teacherId == other.data().teacherId) {
                ConstraintIssue issue = makeIssue("H03", "TeacherConflict",
                    "Addition clashes with a stored entry on the teacher");
                issue.courseIds = {leftCourse.id(), other.id()};
                issue.entryIds = {entry.id()};
                issue.resourceIds = {leftCourse.data().teacherId};
                issue.proposedIndices = {left.entryIndex};
                issue.overlappingWeeks = weeks;
                issue.overlap = left.slot;
                report.issues.push_back(issue);
            }
            if (leftCourse.data().groupId == other.data().groupId) {
                ConstraintIssue issue = makeIssue("H04", "GroupConflict",
                    "Addition clashes with a stored entry on the group");
                issue.courseIds = {leftCourse.id(), other.id()};
                issue.entryIds = {entry.id()};
                issue.resourceIds = {leftCourse.data().groupId};
                issue.proposedIndices = {left.entryIndex};
                issue.overlappingWeeks = weeks;
                issue.overlap = left.slot;
                report.issues.push_back(issue);
            }
            if (left.classroomId == entry.data().classroomId) {
                ConstraintIssue issue = makeIssue("H05", "ClassroomConflict",
                    "Addition clashes with a stored entry on the classroom");
                issue.courseIds = {leftCourse.id(), other.id()};
                issue.entryIds = {entry.id()};
                issue.resourceIds = {left.classroomId};
                issue.proposedIndices = {left.entryIndex};
                issue.overlappingWeeks = weeks;
                issue.overlap = left.slot;
                report.issues.push_back(issue);
            }
        }

        for (std::size_t j = i + 1; j < additions.size(); ++j) {
            const ProposedEntry& right = additions[j];
            if (!right.slot.overlaps(left.slot)) continue;
            const auto rightIt = index.courses.find(right.courseId);
            if (rightIt == index.courses.end()) continue;
            const Course& rightCourse = *rightIt->second;
            const std::vector<int> weeks =
                overlappingWeeks(leftCourse.data().weeks, rightCourse.data().weeks);
            if (weeks.empty()) continue;
            const std::vector<std::int64_t> indices{left.entryIndex, right.entryIndex};
            if (leftCourse.data().teacherId == rightCourse.data().teacherId) {
                ConstraintIssue issue = makeIssue("H03", "TeacherConflict",
                    "Two additions clash on the teacher");
                issue.courseIds = {leftCourse.id(), rightCourse.id()};
                issue.proposedIndices = indices;
                issue.resourceIds = {leftCourse.data().teacherId};
                issue.overlappingWeeks = weeks;
                issue.overlap = left.slot;
                report.issues.push_back(issue);
            }
            if (leftCourse.data().groupId == rightCourse.data().groupId) {
                ConstraintIssue issue = makeIssue("H04", "GroupConflict",
                    "Two additions clash on the group");
                issue.courseIds = {leftCourse.id(), rightCourse.id()};
                issue.proposedIndices = indices;
                issue.resourceIds = {leftCourse.data().groupId};
                issue.overlappingWeeks = weeks;
                issue.overlap = left.slot;
                report.issues.push_back(issue);
            }
            if (left.classroomId == right.classroomId) {
                ConstraintIssue issue = makeIssue("H05", "ClassroomConflict",
                    "Two additions clash on the classroom");
                issue.courseIds = {leftCourse.id(), rightCourse.id()};
                issue.proposedIndices = indices;
                issue.resourceIds = {left.classroomId};
                issue.overlappingWeeks = weeks;
                issue.overlap = left.slot;
                report.issues.push_back(issue);
            }
            if (leftCourse.id() == rightCourse.id()) {
                ConstraintIssue issue = makeIssue("H06", "CourseConflict",
                    "Two additions clash on the same course");
                issue.courseIds = {leftCourse.id()};
                issue.proposedIndices = indices;
                issue.overlappingWeeks = weeks;
                issue.overlap = left.slot;
                report.issues.push_back(issue);
            }
        }
    }

    // H09: per target course the weekly requirement must not be exceeded, and with
    // requireComplete the course must be exactly full.
    for (const EntityId courseId : targetCourseIds) {
        const auto courseIt = index.courses.find(courseId);
        if (courseIt == index.courses.end()) {
            ConstraintIssue missing = makeIssue("H01", "InvalidReference",
                "Target course does not exist");
            missing.courseIds.push_back(courseId);
            report.issues.push_back(missing);
            continue;
        }
        const Course& course = *courseIt->second;
        const int booked = bookedPeriods(context, courseId, std::nullopt, additions);
        if (booked > course.data().weeklyPeriods) {
            ConstraintIssue overload = makeIssue("H09", "WeeklyPeriodsExceeded",
                "Course " + course.data().code + " exceeds its weekly periods");
            overload.courseIds.push_back(courseId);
            report.issues.push_back(overload);
        } else if (requireComplete && booked != course.data().weeklyPeriods) {
            ConstraintIssue incomplete = makeIssue("H09", "IncompleteWeeklyPeriods",
                "Course " + course.data().code + " is not fully scheduled");
            incomplete.courseIds.push_back(courseId);
            report.issues.push_back(incomplete);
        }
    }
    return report;
}

}  // namespace smartschedule
