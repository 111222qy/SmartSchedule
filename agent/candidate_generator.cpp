#include "agent/candidate_generator.h"

#include <algorithm>
#include <set>
#include <sstream>
#include <tuple>
#include <unordered_map>

namespace smartschedule {
namespace {

std::vector<int> overlappingWeeksFromMask(std::uint64_t mask, int totalWeeks) {
    std::vector<int> weeks;
    for (int w = 1; w <= totalWeeks; ++w) {
        if ((mask & (1ULL << w)) != 0ULL) {
            weeks.push_back(w);
        }
    }
    return weeks;
}

ConstraintIssue makeIssue(const std::string& code,
                          const std::string& type,
                          const std::string& message,
                          std::vector<EntityId> courseIds = {},
                          std::vector<EntityId> entryIds = {},
                          std::vector<EntityId> resourceIds = {},
                          std::vector<int> weeks = {},
                          std::optional<TimeSlot> overlap = std::nullopt) {
    ConstraintIssue issue;
    issue.constraintCode = code;
    issue.type = type;
    issue.message = message;
    issue.courseIds = std::move(courseIds);
    issue.entryIds = std::move(entryIds);
    issue.resourceIds = std::move(resourceIds);
    issue.overlappingWeeks = std::move(weeks);
    issue.overlap = std::move(overlap);
    return issue;
}

std::string classifyCheckerIssue(const ConstraintIssue& issue) {
    if (!issue.type.empty()) {
        return issue.type;
    }
    if (!issue.constraintCode.empty()) {
        return issue.constraintCode;
    }
    return "ConflictCheckerRejected";
}

void recordBlocker(std::map<std::string, BlockingReason>& blockers,
                   const std::string& code,
                   std::int64_t countDelta,
                   const ConstraintIssue& example) {
    auto& entry = blockers[code];
    if (entry.code.empty()) {
        entry.code = code;
    }
    entry.candidateCount += countDelta;
    if (entry.examples.size() < CandidateGenerator::kMaxExamplesPerBlocker) {
        entry.examples.push_back(example);
    }
}

bool weightValid(int weight) noexcept {
    return weight >= 0 && weight <= 10;
}

}  // namespace

std::uint64_t weeksToMask(const std::vector<int>& weeks) noexcept {
    std::uint64_t mask = 0;
    for (int w : weeks) {
        if (w >= 1 && w <= 30) {
            mask |= (1ULL << w);
        }
    }
    return mask;
}

std::uint64_t patternToMask(const WeekPattern& pattern, int totalWeeks) noexcept {
    std::uint64_t mask = 0;
    const int limit = std::min(pattern.weekTo(), totalWeeks);
    for (int w = pattern.weekFrom(); w <= limit; ++w) {
        if (pattern.activeOn(w)) {
            mask |= (1ULL << w);
        }
    }
    return mask;
}

PreparedProblem CandidateGenerator::prepare(
    const ScheduleContext& context,
    const PlanningRequest& request,
    const IConflictChecker& checker,
    const CancellationToken& cancellation,
    std::optional<std::chrono::steady_clock::time_point> deadline) const {
    PreparedProblem problem;

    auto shouldAbort = [&]() -> bool {
        if (cancellation.isCancellationRequested()) {
            problem.cancelled = true;
            return true;
        }
        if (deadline.has_value() && std::chrono::steady_clock::now() >= *deadline) {
            problem.timedOut = true;
            return true;
        }
        return false;
    };

    if (shouldAbort()) {
        return problem;
    }

    // 1. Validate semester configuration and request parameters.
    if (!context.semester.has_value()) {
        problem.inputIssues.issues.push_back(makeIssue(
            "H01", "NotConfigured", "Semester settings are required before scheduling."));
        return problem;
    }

    const SemesterSettings& semester = *context.semester;
    problem.totalWeeks = semester.totalWeeks();
    problem.periodsPerDay = semester.periodsPerDay();

    if (context.revision < 0) {
        problem.inputIssues.issues.push_back(makeIssue(
            "H01", "InvalidRevision", "Context revision must be non-negative."));
    }

    if (request.targetCourseIds.empty()) {
        problem.inputIssues.issues.push_back(makeIssue(
            "H01", "EmptyTargetCourses", "targetCourseIds must not be empty."));
    }

    if (!weightValid(request.preferences.latePeriods) ||
        !weightValid(request.preferences.dailyLoad) ||
        !weightValid(request.preferences.consecutiveTeaching) ||
        !weightValid(request.preferences.groupGaps) ||
        !weightValid(request.preferences.spareCapacity)) {
        problem.inputIssues.issues.push_back(makeIssue(
            "H01", "InvalidPreferences", "Preference weights must be in range 0..10."));
    }

    if (request.budget.maxNodes <= 0) {
        problem.inputIssues.issues.push_back(makeIssue(
            "H01", "InvalidBudget", "SearchBudget.maxNodes must be positive."));
    }
    if (request.budget.maxElapsedMs.has_value() && *request.budget.maxElapsedMs <= 0) {
        problem.inputIssues.issues.push_back(makeIssue(
            "H01", "InvalidBudget", "SearchBudget.maxElapsedMs must be positive when provided."));
    }

    // 2. Index entities and check duplicate IDs.
    for (std::size_t i = 0; i < context.teachers.size(); ++i) {
        if (!problem.teacherIndexById.emplace(context.teachers[i].id(), i).second) {
            problem.inputIssues.issues.push_back(makeIssue(
                "H01", "DuplicateTeacherId", "Duplicate teacher ID in context.",
                {}, {}, {context.teachers[i].id()}));
        }
    }
    for (std::size_t i = 0; i < context.groups.size(); ++i) {
        if (!problem.groupIndexById.emplace(context.groups[i].id(), i).second) {
            problem.inputIssues.issues.push_back(makeIssue(
                "H01", "DuplicateGroupId", "Duplicate student group ID in context.",
                {}, {}, {context.groups[i].id()}));
        }
    }
    for (std::size_t i = 0; i < context.classrooms.size(); ++i) {
        if (!problem.classroomIndexById.emplace(context.classrooms[i].id(), i).second) {
            problem.inputIssues.issues.push_back(makeIssue(
                "H01", "DuplicateClassroomId", "Duplicate classroom ID in context.",
                {}, {}, {context.classrooms[i].id()}));
        }
    }
    for (std::size_t i = 0; i < context.courses.size(); ++i) {
        if (!problem.courseIndexById.emplace(context.courses[i].id(), i).second) {
            problem.inputIssues.issues.push_back(makeIssue(
                "H01", "DuplicateCourseId", "Duplicate course ID in context.",
                {context.courses[i].id()}));
        }
    }

    // 3. Validate targetCourseIds uniqueness and existence.
    std::set<EntityId> seenTargets;
    for (EntityId courseId : request.targetCourseIds) {
        if (!seenTargets.insert(courseId).second) {
            problem.inputIssues.issues.push_back(makeIssue(
                "H01", "DuplicateTargetCourse", "Duplicate course ID in targetCourseIds.",
                {courseId}));
        } else if (problem.courseIndexById.count(courseId) == 0) {
            problem.inputIssues.issues.push_back(makeIssue(
                "H01", "MissingTargetCourse", "Target course ID does not exist in context.",
                {courseId}));
        }
    }

    // 4. Validate course references and week boundaries.
    std::vector<std::uint64_t> courseWeekMasks(context.courses.size(), 0);
    for (std::size_t i = 0; i < context.courses.size(); ++i) {
        const Course& course = context.courses[i];
        if (problem.teacherIndexById.count(course.data().teacherId) == 0) {
            problem.inputIssues.issues.push_back(makeIssue(
                "H01", "MissingTeacher", "Course references non-existent teacher.",
                {course.id()}, {}, {course.data().teacherId}));
        }
        if (problem.groupIndexById.count(course.data().groupId) == 0) {
            problem.inputIssues.issues.push_back(makeIssue(
                "H01", "MissingGroup", "Course references non-existent student group.",
                {course.id()}, {}, {course.data().groupId}));
        }
        if (course.data().weeks.weekTo() > problem.totalWeeks) {
            problem.inputIssues.issues.push_back(makeIssue(
                "H01", "WeekOutOfBounds", "Course week pattern exceeds semester totalWeeks.",
                {course.id()}));
        } else {
            const std::uint64_t mask = patternToMask(course.data().weeks, problem.totalWeeks);
            if (mask == 0) {
                problem.inputIssues.issues.push_back(makeIssue(
                    "H01", "EmptyActiveWeeks", "Course has no active weeks within semester.",
                    {course.id()}));
            }
            courseWeekMasks[i] = mask;
        }
    }

    if (problem.inputIssues.ok() && shouldAbort()) {
        return problem;
    }

    // 5. Delegate context validation to shared IConflictChecker.
    ValidationReport checkerReport = checker.validateContext(context);
    if (!checkerReport.ok()) {
        for (auto& issue : checkerReport.issues) {
            problem.inputIssues.issues.push_back(std::move(issue));
        }
    }
    if (problem.inputIssues.ok() && shouldAbort()) {
        return problem;
    }

    // 6. Independent structural and existing-entry checks (guards against permissive stubs).
    std::set<EntityId> seenEntryIds;
    std::unordered_map<EntityId, int> existingSessionsByCourse;
    std::size_t entryCheckTick = 0;
    for (const auto& entry : context.currentEntries) {
        if ((++entryCheckTick % 32U) == 0U && problem.inputIssues.ok() && shouldAbort()) {
            return problem;
        }
        if (!seenEntryIds.insert(entry.id()).second) {
            problem.inputIssues.issues.push_back(makeIssue(
                "H01", "DuplicateEntryId", "Duplicate ScheduleEntry ID in context.",
                {entry.data().courseId}, {entry.id()}));
        }
        const auto cIt = problem.courseIndexById.find(entry.data().courseId);
        const auto rIt = problem.classroomIndexById.find(entry.data().classroomId);
        if (cIt == problem.courseIndexById.end()) {
            problem.inputIssues.issues.push_back(makeIssue(
                "H01", "MissingCourse", "ScheduleEntry references non-existent course.",
                {entry.data().courseId}, {entry.id()}));
            continue;
        }
        if (rIt == problem.classroomIndexById.end()) {
            problem.inputIssues.issues.push_back(makeIssue(
                "H01", "MissingClassroom", "ScheduleEntry references non-existent classroom.",
                {entry.data().courseId}, {entry.id()}, {entry.data().classroomId}));
            continue;
        }
        ++existingSessionsByCourse[entry.data().courseId];
        const Course& course = context.courses[cIt->second];
        if (entry.data().slot.duration() != course.data().sessionPeriods) {
            problem.inputIssues.issues.push_back(makeIssue(
                "H01", "SessionDurationMismatch",
                "Existing ScheduleEntry duration does not match course sessionPeriods.",
                {course.id()}, {entry.id()}, {}, {}, entry.data().slot));
        }
        if (!semester.permits(entry.data().slot)) {
            problem.inputIssues.issues.push_back(makeIssue(
                "H02", "SlotNotAllowed",
                "Existing ScheduleEntry occupies a disallowed semester period.",
                {course.id()}, {entry.id()}, {}, {}, entry.data().slot));
        }
        const auto gIt = problem.groupIndexById.find(course.data().groupId);
        const auto tIt = problem.teacherIndexById.find(course.data().teacherId);
        if (gIt != problem.groupIndexById.end()) {
            const Classroom& room = context.classrooms[rIt->second];
            const StudentGroup& group = context.groups[gIt->second];
            if (room.data().capacity < group.data().studentCount) {
                problem.inputIssues.issues.push_back(makeIssue(
                    "H07", "CapacityViolation",
                    "Existing ScheduleEntry classroom capacity is smaller than student count.",
                    {course.id()}, {entry.id()}, {room.id(), group.id()}, {}, entry.data().slot));
            }
            if (room.data().roomType != course.data().requiredRoomType) {
                problem.inputIssues.issues.push_back(makeIssue(
                    "H07", "RoomTypeMismatch",
                    "Existing ScheduleEntry classroom type mismatches course requirement.",
                    {course.id()}, {entry.id()}, {room.id()}, {}, entry.data().slot));
            }
        }
        const std::uint64_t cMask = courseWeekMasks[cIt->second];
        if (tIt != problem.teacherIndexById.end()) {
            for (const auto& unavail : context.teachers[tIt->second].data().unavailability) {
                const std::uint64_t uMask = patternToMask(unavail.weeks, problem.totalWeeks);
                if ((cMask & uMask) != 0ULL && entry.data().slot.overlaps(unavail.slot)) {
                    problem.inputIssues.issues.push_back(makeIssue(
                        "H08", "TeacherUnavailable",
                        "Existing ScheduleEntry overlaps teacher unavailability.",
                        {course.id()}, {entry.id()}, {course.data().teacherId},
                        overlappingWeeksFromMask(cMask & uMask, problem.totalWeeks), entry.data().slot));
                }
            }
        }
        for (const auto& unavail : context.classrooms[rIt->second].data().unavailability) {
            const std::uint64_t uMask = patternToMask(unavail.weeks, problem.totalWeeks);
            if ((cMask & uMask) != 0ULL && entry.data().slot.overlaps(unavail.slot)) {
                problem.inputIssues.issues.push_back(makeIssue(
                    "H08", "RoomUnavailable",
                    "Existing ScheduleEntry overlaps classroom unavailability.",
                    {course.id()}, {entry.id()}, {entry.data().classroomId},
                    overlappingWeeksFromMask(cMask & uMask, problem.totalWeeks), entry.data().slot));
            }
        }
    }

    // Check pairwise overlaps among existing entries and H09 weekly period limits.
    std::size_t pairCheckTick = 0;
    for (std::size_t i = 0; i < context.currentEntries.size(); ++i) {
        const auto& e1 = context.currentEntries[i];
        const auto c1It = problem.courseIndexById.find(e1.data().courseId);
        if (c1It == problem.courseIndexById.end()) continue;
        const Course& c1 = context.courses[c1It->second];
        const std::uint64_t m1 = courseWeekMasks[c1It->second];

        for (std::size_t j = i + 1; j < context.currentEntries.size(); ++j) {
            if ((++pairCheckTick % 64U) == 0U && problem.inputIssues.ok() && shouldAbort()) {
                return problem;
            }
            const auto& e2 = context.currentEntries[j];
            const auto c2It = problem.courseIndexById.find(e2.data().courseId);
            if (c2It == problem.courseIndexById.end()) continue;
            const Course& c2 = context.courses[c2It->second];
            const std::uint64_t commonMask = m1 & courseWeekMasks[c2It->second];
            if (commonMask == 0ULL || !e1.data().slot.overlaps(e2.data().slot)) {
                continue;
            }
            const auto overlapWeeks = overlappingWeeksFromMask(commonMask, problem.totalWeeks);
            const TimeSlot overlapSlot(
                e1.data().slot.weekday(),
                std::max(e1.data().slot.startPeriod(), e2.data().slot.startPeriod()),
                std::min(e1.data().slot.endPeriod(), e2.data().slot.endPeriod()) -
                    std::max(e1.data().slot.startPeriod(), e2.data().slot.startPeriod()) + 1);
            if (c1.data().teacherId == c2.data().teacherId) {
                problem.inputIssues.issues.push_back(makeIssue(
                    "H03", "TeacherOverlap", "Existing schedule has teacher time conflict.",
                    {c1.id(), c2.id()}, {e1.id(), e2.id()}, {c1.data().teacherId},
                    overlapWeeks, overlapSlot));
            }
            if (c1.data().groupId == c2.data().groupId) {
                problem.inputIssues.issues.push_back(makeIssue(
                    "H04", "GroupOverlap", "Existing schedule has student group time conflict.",
                    {c1.id(), c2.id()}, {e1.id(), e2.id()}, {c1.data().groupId},
                    overlapWeeks, overlapSlot));
            }
            if (e1.data().classroomId == e2.data().classroomId) {
                problem.inputIssues.issues.push_back(makeIssue(
                    "H05", "RoomOverlap", "Existing schedule has classroom time conflict.",
                    {c1.id(), c2.id()}, {e1.id(), e2.id()}, {e1.data().classroomId},
                    overlapWeeks, overlapSlot));
            }
            if (c1.id() == c2.id()) {
                problem.inputIssues.issues.push_back(makeIssue(
                    "H06", "CourseOverlap", "Existing schedule has same-course time conflict.",
                    {c1.id()}, {e1.id(), e2.id()}, {}, overlapWeeks, overlapSlot));
            }
        }
    }

    for (const auto& course : context.courses) {
        const int existingCount = existingSessionsByCourse[course.id()];
        if (existingCount > course.sessionsPerWeek()) {
            problem.inputIssues.issues.push_back(makeIssue(
                "H09", "OverScheduledCourse",
                "Existing sessions exceed course weeklyPeriods / sessionPeriods.",
                {course.id()}));
        }
    }

    if (!problem.inputIssues.ok()) {
        return problem;
    }

    // 7. Sort target courses deterministically by (course.code, course.id) and classrooms by (code, id).
    std::vector<std::size_t> sortedTargetIndices;
    sortedTargetIndices.reserve(request.targetCourseIds.size());
    for (EntityId id : request.targetCourseIds) {
        sortedTargetIndices.push_back(problem.courseIndexById.at(id));
    }
    std::sort(sortedTargetIndices.begin(), sortedTargetIndices.end(),
              [&](std::size_t a, std::size_t b) {
                  const auto& ca = context.courses[a];
                  const auto& cb = context.courses[b];
                  if (ca.data().code != cb.data().code) return ca.data().code < cb.data().code;
                  return ca.id() < cb.id();
              });

    std::vector<std::size_t> sortedClassroomIndices(context.classrooms.size());
    for (std::size_t i = 0; i < context.classrooms.size(); ++i) {
        sortedClassroomIndices[i] = i;
    }
    std::sort(sortedClassroomIndices.begin(), sortedClassroomIndices.end(),
              [&](std::size_t a, std::size_t b) {
                  const auto& ra = context.classrooms[a];
                  const auto& rb = context.classrooms[b];
                  if (ra.data().code != rb.data().code) return ra.data().code < rb.data().code;
                  return ra.id() < rb.id();
              });

    // Build pre-indexed existing entry metadata for fast static conflict checking.
    struct ExistingEntryInfo {
        EntityId entryId;
        EntityId courseId;
        EntityId teacherId;
        EntityId groupId;
        EntityId classroomId;
        TimeSlot slot;
        std::uint64_t weekMask;
    };
    std::vector<ExistingEntryInfo> existingInfos;
    existingInfos.reserve(context.currentEntries.size());
    for (const auto& entry : context.currentEntries) {
        const std::size_t cIdx = problem.courseIndexById.at(entry.data().courseId);
        const Course& course = context.courses[cIdx];
        existingInfos.push_back(ExistingEntryInfo{
            entry.id(),
            course.id(),
            course.data().teacherId,
            course.data().groupId,
            entry.data().classroomId,
            entry.data().slot,
            courseWeekMasks[cIdx]
        });
    }

    // 8. Generate static valid candidates and collect blocker statistics for each target course.
    const std::int64_t roomCount = static_cast<std::int64_t>(sortedClassroomIndices.size());
    for (std::size_t cIdx : sortedTargetIndices) {
        if (shouldAbort()) {
            return problem;
        }

        const Course& course = context.courses[cIdx];
        const Teacher& teacher = context.teachers[problem.teacherIndexById.at(course.data().teacherId)];
        const StudentGroup& group = context.groups[problem.groupIndexById.at(course.data().groupId)];

        TargetCoursePrep prep;
        prep.courseIndex = cIdx;
        prep.courseId = course.id();
        prep.courseCode = course.data().code;
        prep.courseName = course.data().name;
        prep.teacherId = teacher.id();
        prep.groupId = group.id();
        prep.studentCount = group.data().studentCount;
        prep.weeklyPeriods = course.data().weeklyPeriods;
        prep.sessionPeriods = course.data().sessionPeriods;
        prep.existingSessions = existingSessionsByCourse[course.id()];
        prep.remainingSessions = course.sessionsPerWeek() - prep.existingSessions;
        prep.activeWeeks = course.data().weeks.activeWeeks(problem.totalWeeks);
        prep.weekMask = courseWeekMasks[cIdx];

        if (prep.remainingSessions <= 0) {
            problem.targets.push_back(std::move(prep));
            continue;
        }

        problem.totalRemainingSessions += prep.remainingSessions;
        problem.totalRemainingPeriods += prep.remainingSessions * prep.sessionPeriods;

        std::map<std::string, BlockingReason> blockerMap;
        std::set<std::pair<int, int>> distinctSlots;
        auto finalizePrep = [&]() {
            prep.distinctValidSlotCount = distinctSlots.size();
            for (auto& [code, blocker] : blockerMap) {
                prep.staticBlockers.push_back(std::move(blocker));
            }
            std::sort(prep.staticBlockers.begin(), prep.staticBlockers.end(),
                      [](const BlockingReason& a, const BlockingReason& b) {
                          if (a.candidateCount != b.candidateCount) {
                              return a.candidateCount > b.candidateCount;
                          }
                          return a.code < b.code;
                      });
            problem.targets.push_back(std::move(prep));
        };

        const int maxStart = problem.periodsPerDay - prep.sessionPeriods + 1;
        for (int weekday = 1; weekday <= 7; ++weekday) {
            for (int start = 1; start <= maxStart; ++start) {
                if (shouldAbort()) {
                    finalizePrep();
                    return problem;
                }

                const TimeSlot slot(weekday, start, prep.sessionPeriods);

                if (!semester.permits(slot)) {
                    if (roomCount > 0) {
                        recordBlocker(
                            blockerMap, "NoAllowedSlot", roomCount,
                            makeIssue("H02", "NoAllowedSlot",
                                      "Time slot is outside semester allowedSlots.",
                                      {prep.courseId}, {}, {}, {}, slot));
                    }
                    continue;
                }

                // Check teacher unavailability (H08).
                bool teacherBlocked = false;
                for (const auto& unavail : teacher.data().unavailability) {
                    const std::uint64_t uMask = patternToMask(unavail.weeks, problem.totalWeeks);
                    const std::uint64_t overlapMask = prep.weekMask & uMask;
                    if (overlapMask != 0ULL && slot.overlaps(unavail.slot)) {
                        if (roomCount > 0) {
                            recordBlocker(
                                blockerMap, "TeacherUnavailable", roomCount,
                                makeIssue("H08", "TeacherUnavailable",
                                          "Teacher is unavailable during this time slot.",
                                          {prep.courseId}, {}, {teacher.id()},
                                          overlappingWeeksFromMask(overlapMask, problem.totalWeeks), slot));
                        }
                        teacherBlocked = true;
                        break;
                    }
                }
                if (teacherBlocked) continue;

                // Check existing-entry conflicts for teacher (H03), group (H04), course (H06).
                bool slotBlockedByExisting = false;
                for (const auto& existing : existingInfos) {
                    const std::uint64_t overlapMask = prep.weekMask & existing.weekMask;
                    if (overlapMask == 0ULL || !slot.overlaps(existing.slot)) {
                        continue;
                    }
                    if (existing.teacherId == prep.teacherId) {
                        if (roomCount > 0) {
                            recordBlocker(
                                blockerMap, "TeacherOverlap", roomCount,
                                makeIssue("H03", "TeacherOverlap",
                                          "Teacher already has a scheduled session at this slot.",
                                          {prep.courseId, existing.courseId}, {existing.entryId},
                                          {prep.teacherId},
                                          overlappingWeeksFromMask(overlapMask, problem.totalWeeks), slot));
                        }
                        slotBlockedByExisting = true;
                        break;
                    }
                    if (existing.groupId == prep.groupId) {
                        if (roomCount > 0) {
                            recordBlocker(
                                blockerMap, "GroupOverlap", roomCount,
                                makeIssue("H04", "GroupOverlap",
                                          "Student group already has a scheduled session at this slot.",
                                          {prep.courseId, existing.courseId}, {existing.entryId},
                                          {prep.groupId},
                                          overlappingWeeksFromMask(overlapMask, problem.totalWeeks), slot));
                        }
                        slotBlockedByExisting = true;
                        break;
                    }
                    if (existing.courseId == prep.courseId) {
                        if (roomCount > 0) {
                            recordBlocker(
                                blockerMap, "CourseOverlap", roomCount,
                                makeIssue("H06", "CourseOverlap",
                                          "Course already has an existing session at this slot.",
                                          {prep.courseId}, {existing.entryId}, {},
                                          overlappingWeeksFromMask(overlapMask, problem.totalWeeks), slot));
                        }
                        slotBlockedByExisting = true;
                        break;
                    }
                }
                if (slotBlockedByExisting) continue;

                // Check each classroom in deterministic (code, id) order.
                std::size_t roomTick = 0;
                for (std::size_t rIdx : sortedClassroomIndices) {
                    if ((deadline.has_value() || (++roomTick % 16U) == 0U) && shouldAbort()) {
                        finalizePrep();
                        return problem;
                    }
                    const Classroom& room = context.classrooms[rIdx];
                    bool staticRoomRejected = false;
                    if (room.data().capacity < prep.studentCount) {
                        recordBlocker(
                            blockerMap, "NoCapacityMatch", 1,
                            makeIssue("H07", "NoCapacityMatch",
                                      "Classroom capacity is smaller than student group count.",
                                      {prep.courseId}, {}, {room.id(), prep.groupId}, {}, slot));
                        staticRoomRejected = true;
                    }
                    if (room.data().roomType != course.data().requiredRoomType) {
                        recordBlocker(
                            blockerMap, "NoRoomTypeMatch", 1,
                            makeIssue("H07", "NoRoomTypeMatch",
                                      "Classroom type does not match course requiredRoomType.",
                                      {prep.courseId}, {}, {room.id()}, {}, slot));
                        staticRoomRejected = true;
                    }
                    if (staticRoomRejected) {
                        continue;
                    }

                    bool roomUnavailable = false;
                    for (const auto& unavail : room.data().unavailability) {
                        const std::uint64_t uMask = patternToMask(unavail.weeks, problem.totalWeeks);
                        const std::uint64_t overlapMask = prep.weekMask & uMask;
                        if (overlapMask != 0ULL && slot.overlaps(unavail.slot)) {
                            recordBlocker(
                                blockerMap, "RoomUnavailable", 1,
                                makeIssue("H08", "RoomUnavailable",
                                          "Classroom is unavailable during this time slot.",
                                          {prep.courseId}, {}, {room.id()},
                                          overlappingWeeksFromMask(overlapMask, problem.totalWeeks), slot));
                            roomUnavailable = true;
                            break;
                        }
                    }
                    if (roomUnavailable) continue;

                    bool roomOverlap = false;
                    for (const auto& existing : existingInfos) {
                        const std::uint64_t overlapMask = prep.weekMask & existing.weekMask;
                        if (overlapMask != 0ULL && existing.classroomId == room.id() &&
                            slot.overlaps(existing.slot)) {
                            recordBlocker(
                                blockerMap, "RoomOverlap", 1,
                                makeIssue("H05", "RoomOverlap",
                                          "Classroom is already occupied at this time slot.",
                                          {prep.courseId, existing.courseId}, {existing.entryId},
                                          {room.id()},
                                          overlappingWeeksFromMask(overlapMask, problem.totalWeeks), slot));
                            roomOverlap = true;
                            break;
                        }
                    }
                    if (roomOverlap) continue;

                    // Delegate static single-entry verification to shared IConflictChecker.
                    ProposedEntry candidate{0, prep.courseId, room.id(), slot};
                    ValidationReport report = checker.checkEntry(context, candidate, {}, std::nullopt);
                    if (shouldAbort()) {
                        finalizePrep();
                        return problem;
                    }
                    if (!report.ok()) {
                        for (const auto& issue : report.issues) {
                            recordBlocker(blockerMap, classifyCheckerIssue(issue), 1, issue);
                        }
                        continue;
                    }

                    CandidateOption option;
                    option.staticIndex = prep.candidates.size();
                    option.courseId = prep.courseId;
                    option.classroomId = room.id();
                    option.classroomCode = room.data().code;
                    option.slot = slot;
                    option.weekMask = prep.weekMask;
                    prep.candidates.push_back(std::move(option));
                    distinctSlots.emplace(weekday, start);
                }
            }
        }

        if (roomCount == 0) {
            recordBlocker(
                blockerMap, "NoCapacityMatch", 1,
                makeIssue("H07", "NoCapacityMatch",
                          "No classrooms exist in the context.",
                          {prep.courseId}));
        }

        finalizePrep();
    }

    return problem;
}

}  // namespace smartschedule
