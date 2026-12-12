#pragma once

#include "domain/conflict_checker.h"
#include "domain/planning.h"

#include <chrono>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace smartschedule {

/**
 * @brief Indexed view of a valid single-session placement option for a target course.
 */
struct CandidateOption {
    std::size_t staticIndex = 0;
    EntityId courseId = 0;
    EntityId classroomId = 0;
    std::string classroomCode;
    TimeSlot slot{1, 1, 1};
    std::uint64_t weekMask = 0;
};

/**
 * @brief Prepared target course metadata and statically feasible candidates.
 */
struct TargetCoursePrep {
    std::size_t courseIndex = 0;
    EntityId courseId = 0;
    std::string courseCode;
    std::string courseName;
    EntityId teacherId = 0;
    EntityId groupId = 0;
    int studentCount = 0;
    int weeklyPeriods = 0;
    int sessionPeriods = 0;
    int existingSessions = 0;
    int remainingSessions = 0;
    std::vector<int> activeWeeks;
    std::uint64_t weekMask = 0;
    std::vector<CandidateOption> candidates;
    std::size_t distinctValidSlotCount = 0;
    std::vector<BlockingReason> staticBlockers;
};

/**
 * @brief Validated and indexed scheduling problem built during the perception phase.
 */
struct PreparedProblem {
    ValidationReport inputIssues;
    bool cancelled = false;
    bool timedOut = false;
    int totalWeeks = 0;
    int periodsPerDay = 0;

    std::map<EntityId, std::size_t> teacherIndexById;
    std::map<EntityId, std::size_t> groupIndexById;
    std::map<EntityId, std::size_t> classroomIndexById;
    std::map<EntityId, std::size_t> courseIndexById;

    std::vector<TargetCoursePrep> targets;
    int totalRemainingSessions = 0;
    int totalRemainingPeriods = 0;
};

/**
 * @brief Converts a list of 1-based semester weeks (1..30) into a deterministic bitmask.
 */
std::uint64_t weeksToMask(const std::vector<int>& weeks) noexcept;

/**
 * @brief Converts a WeekPattern clipped to [1, totalWeeks] into a deterministic bitmask.
 */
std::uint64_t patternToMask(const WeekPattern& pattern, int totalWeeks) noexcept;

/**
 * @brief Performs perception validation and static candidate generation for ScheduleAgent.
 */
class CandidateGenerator {
public:
    static constexpr std::size_t kMaxExamplesPerBlocker = 5;

    PreparedProblem prepare(
        const ScheduleContext& context,
        const PlanningRequest& request,
        const IConflictChecker& checker,
        const CancellationToken& cancellation,
        std::optional<std::chrono::steady_clock::time_point> deadline = std::nullopt) const;
};

}  // namespace smartschedule
