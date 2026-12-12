#pragma once

#include "domain/result.h"
#include <atomic>
#include <functional>
#include <memory>

namespace smartschedule {

struct SchedulingPreferences {
    int latePeriods = 3;
    int dailyLoad = 2;
    int consecutiveTeaching = 2;
    int groupGaps = 1;
    int spareCapacity = 1;
};
struct SearchBudget {
    std::int64_t maxNodes = 50000;
    std::optional<std::int64_t> maxElapsedMs = 3000;
};
struct PlanningRequest {
    std::vector<EntityId> targetCourseIds;
    SchedulingPreferences preferences;
    SearchBudget budget;
};
enum class PlanStatus { Complete, Partial, Infeasible, BudgetExceeded, Cancelled, InvalidInput };
enum class TerminationReason { Exhausted, NodeLimit, TimeLimit, UserCancelled, Precheck };
enum class PlanLifecycle { Draft, Applied, Rejected, Stale };
struct SearchStatistics {
    std::int64_t nodesVisited = 0;
    std::int64_t elapsedMs = 0;
    bool completeSearch = false;
    bool optimalityProven = false;
};
struct ScoreComponent {
    std::int64_t raw = 0;
    int weight = 0;
    std::int64_t weighted = 0;
};
struct ScoreBreakdown {
    ScoreComponent latePeriods, dailyLoad, consecutiveTeaching, groupGaps, spareCapacity;
    std::int64_t totalPenalty = 0;
};
struct BlockingReason {
    std::string code;
    std::int64_t candidateCount = 0;
    std::vector<ConstraintIssue> examples;
};
struct UnscheduledItem {
    EntityId courseId;
    int remainingWeeklyPeriods;
    std::vector<BlockingReason> blockers;
};
struct ChoiceExplanation {
    std::int64_t entryIndex;
    std::vector<std::string> reasons;
    std::vector<ConstraintIssue> examinedAlternatives;
};
struct DecisionExplanation {
    std::vector<ChoiceExplanation> choices;
    std::vector<std::string> notes;
};
struct SchedulePlan {
    std::optional<PlanId> planId;
    ScheduleContext baseContext;
    PlanningRequest request;
    std::vector<ProposedEntry> entries;
    PlanStatus resultStatus = PlanStatus::InvalidInput;
    TerminationReason terminationReason = TerminationReason::Precheck;
    SearchStatistics statistics;
    std::optional<ScoreBreakdown> score;
    std::vector<UnscheduledItem> unscheduled;
    DecisionExplanation explanation;
    std::string algorithmVersion;
    int contractVersion = 1;
};
struct PlanResult {
    PlanStatus resultStatus = PlanStatus::InvalidInput;
    TerminationReason terminationReason = TerminationReason::Precheck;
    std::optional<SchedulePlan> plan;
    ValidationReport inputIssues;
    SearchStatistics statistics;
};
struct CommitReceipt {
    PlanId planId;
    std::vector<EntityId> insertedEntryIds;
    Revision appliedRevision;
    std::string appliedAt;
    bool alreadyApplied = false;
};
struct StoredPlan {
    SchedulePlan plan;
    PlanLifecycle lifecycle = PlanLifecycle::Draft;
    std::optional<CommitReceipt> receipt;
};
struct PlanPreview {
    PlanResult result;
    std::optional<PlanId> planId;
    bool stale = false;
    PlanLifecycle lifecycle = PlanLifecycle::Draft;
    std::optional<CommitReceipt> receipt;
};
struct SearchProgress {
    std::int64_t nodesVisited = 0;
    int placedWeeklyPeriods = 0;
    int remainingWeeklyPeriods = 0;
};
using ProgressCallback = std::function<void(const SearchProgress&)>;

class CancellationSource;
class CancellationToken {
public:
    CancellationToken() : flag_(std::make_shared<std::atomic_bool>(false)) {}
    bool isCancellationRequested() const noexcept { return flag_->load(std::memory_order_relaxed); }
private:
    explicit CancellationToken(std::shared_ptr<std::atomic_bool> flag) : flag_(std::move(flag)) {}
    std::shared_ptr<std::atomic_bool> flag_;
    friend class CancellationSource;
};
class CancellationSource {
public:
    CancellationSource() : flag_(std::make_shared<std::atomic_bool>(false)) {}
    CancellationToken token() const { return CancellationToken(flag_); }
    void cancel() noexcept { flag_->store(true, std::memory_order_relaxed); }
private:
    std::shared_ptr<std::atomic_bool> flag_;
};

}  // namespace smartschedule
