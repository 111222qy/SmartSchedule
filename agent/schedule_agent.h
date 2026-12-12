#pragma once

#include "domain/conflict_checker.h"
#include "domain/planning.h"

namespace smartschedule {

class IScheduleAgent {
public:
    virtual ~IScheduleAgent() = default;
    virtual Result<PlanResult> generatePlan(const ScheduleContext& context,
        const PlanningRequest& request, const CancellationToken& cancellation,
        ProgressCallback progress) const = 0;
};

/**
 * @brief Local constraint-based scheduling agent implementing the perception-decision-verification loop.
 */
class ScheduleAgent final : public IScheduleAgent {
public:
    static constexpr const char* kAlgorithmVersion = "v1-bounded-mrv-backtracking";

    explicit ScheduleAgent(const IConflictChecker& checker);

    Result<PlanResult> generatePlan(const ScheduleContext& context,
        const PlanningRequest& request, const CancellationToken& cancellation,
        ProgressCallback progress) const override;

private:
    const IConflictChecker& checker_;
};

// B implements ScheduleAgent, CandidateGenerator and PlanEvaluator against this port.

}  // namespace smartschedule
