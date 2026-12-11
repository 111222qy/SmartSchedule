#pragma once

#include "domain/planning.h"

namespace smartschedule {

class IScheduleAgent {
public:
    virtual ~IScheduleAgent() = default;
    virtual Result<PlanResult> generatePlan(const ScheduleContext& context,
        const PlanningRequest& request, const CancellationToken& cancellation,
        ProgressCallback progress) const = 0;
};

// B implements ScheduleAgent, CandidateGenerator and PlanEvaluator against this port.

}  // namespace smartschedule
