#pragma once

#include "domain/planning.h"

#include <optional>
#include <string>
#include <vector>

namespace smartschedule::test {

struct OracleCheckResult {
    bool ok = true;
    std::string failureReason;
};

struct ExhaustiveOptimum {
    bool hasComplete = false;
    std::int64_t bestCompletePenalty = 0;
    std::vector<ProposedEntry> bestCompleteEntries;

    bool hasPartial = false;
    int bestPartialPeriods = 0;
    std::int64_t bestPartialPenalty = 0;
    std::vector<ProposedEntry> bestPartialEntries;
};

/**
 * @brief Independent week-by-week occupancy verifier for H01-H10 (does not share code with agent or ConflictChecker).
 */
OracleCheckResult verifyPlanIndependently(const ScheduleContext& context,
                                          const std::vector<EntityId>& targetCourseIds,
                                          const std::vector<ProposedEntry>& additions,
                                          bool requireComplete);

/**
 * @brief Independent brute-force ScoreBreakdown calculator using explicit week-by-week tables.
 */
ScoreBreakdown computeScoreIndependently(const ScheduleContext& context,
                                         const std::vector<EntityId>& targetCourseIds,
                                         const std::vector<ProposedEntry>& additions,
                                         const SchedulingPreferences& preferences);

/**
 * @brief Independent small-scale exhaustive brute-force solver to benchmark ScheduleAgent optimality & completeness.
 */
ExhaustiveOptimum solveExhaustively(const ScheduleContext& context,
                                    const PlanningRequest& request);

}  // namespace smartschedule::test
