#pragma once

#include "agent/schedule_agent.h"
#include "application/ports/schedule_repository.h"
#include "domain/conflict_checker.h"
#include <filesystem>

namespace smartschedule {

struct WeekSchedule {
    ScheduleContext context;
    EntityId groupId;
    int week;
    std::vector<ScheduleEntry> entries;
};

// Signatures are frozen; A implements catalog/schedule, A+B integrate planning.
class CatalogService {
public:
    CatalogService(IScheduleRepository& repository, const IConflictChecker& checker);
    Result<MutationReceipt> execute(const CatalogMutation& command, Revision expectedRevision);
private:
    IScheduleRepository& repository_;
    const IConflictChecker& checker_;
};
class ScheduleService {
public:
    ScheduleService(IScheduleRepository& repository, const IConflictChecker& checker);
    Result<MutationReceipt> execute(const ManualScheduleMutation& command, Revision expectedRevision);
    Result<WeekSchedule> loadWeek(EntityId groupId, int week) const;
    Result<Unit> exportWeek(EntityId groupId, int week, const std::filesystem::path& path) const;
private:
    IScheduleRepository& repository_;
    const IConflictChecker& checker_;
};
class PlanningService {
public:
    PlanningService(IScheduleRepository& repository, const IScheduleAgent& agent,
                    const IConflictChecker& checker);
    Result<PlanPreview> generate(const PlanningRequest& request,
        const CancellationToken& cancellation, ProgressCallback progress);
    Result<PlanPreview> loadPreview(PlanId id) const;
    Result<CommitReceipt> confirm(PlanId id, Revision baseRevision);
    Result<Unit> reject(PlanId id);
private:
    IScheduleRepository& repository_;
    const IScheduleAgent& agent_;
    const IConflictChecker& checker_;
};

}  // namespace smartschedule
