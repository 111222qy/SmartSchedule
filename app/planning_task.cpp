#include "app/planning_task.h"
#include <set>

namespace smartschedule::desktop {
PlanningTask::PlanningTask(RepositoryFactory factory) : factory_(std::move(factory)), worker_([this] { run(); }) {}
PlanningTask::~PlanningTask() { close(); }
bool PlanningTask::start(Job job) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (stopping_ || busy_ || outcome_) return false;
    cancellation_ = CancellationSource{};
    job.token = cancellation_.token(); job.taskId = ++sequence_;
    job_ = std::move(job); progress_ = {}; busy_ = true;
    ready_.notify_one(); return true;
}
bool PlanningTask::generate(PlanningRequest request) { return start({PlanningOperation::Generate, std::move(request)}); }
bool PlanningTask::load(PlanId id) { return start({PlanningOperation::Load, {}, id}); }
bool PlanningTask::confirm(PlanId id, Revision revision) { return start({PlanningOperation::Confirm, {}, id, revision}); }
bool PlanningTask::reject(PlanId id) { return start({PlanningOperation::Reject, {}, id}); }
void PlanningTask::cancel() { std::lock_guard<std::mutex> lock(mutex_); cancellation_.cancel(); }
void PlanningTask::close() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopping_ = true; cancellation_.cancel(); ready_.notify_one();
    }
    if (worker_.joinable()) worker_.join();
}
bool PlanningTask::busy() const { std::lock_guard<std::mutex> lock(mutex_); return busy_; }
SearchProgress PlanningTask::progress() const { std::lock_guard<std::mutex> lock(mutex_); return progress_; }
std::optional<PlanningOutcome> PlanningTask::take() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (outcome_ && outcome_->operation == PlanningOperation::Generate && cancellation_.token().isCancellationRequested() &&
        std::holds_alternative<PlanPreview>(outcome_->value)) {
        PlanPreview cancelled;
        cancelled.result.resultStatus = PlanStatus::Cancelled;
        cancelled.result.terminationReason = TerminationReason::UserCancelled;
        outcome_->value = std::move(cancelled);
    }
    auto result = std::move(outcome_); outcome_.reset(); return result;
}
void PlanningTask::run() {
    std::unique_ptr<IScheduleRepository> repository;
    std::set<PlanId> ownedDrafts;
    const ConflictChecker checker;
    const ScheduleAgent agent(checker);
    for (;;) {
        Job job;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            ready_.wait(lock, [this] { return stopping_ || job_.has_value(); });
            if (!job_) break;
            job = std::move(*job_); job_.reset();
        }
        PlanningOutcome outcome{job.taskId, job.operation, Unit{}};
        try {
            if (!repository) repository = factory_();
            if (!repository) throw std::runtime_error("无法打开排课数据库");
            PlanningService service(*repository, agent, checker);
            const auto adopt = [&outcome](auto result) {
                if (result.hasValue()) outcome.value = std::move(result.value());
                else outcome.value = result.error();
            };
            switch (job.operation) {
            case PlanningOperation::Generate:
                adopt(service.generate(job.request, job.token, [this](const SearchProgress& progress) {
                    std::lock_guard<std::mutex> lock(mutex_); progress_ = progress;
                }));
                if (auto* p = std::get_if<PlanPreview>(&outcome.value); p && p->planId) ownedDrafts.insert(*p->planId);
                break;
            case PlanningOperation::Load:
                adopt(service.loadPreview(job.planId));
                if (auto* p = std::get_if<PlanPreview>(&outcome.value); p && p->planId &&
                    (p->lifecycle == PlanLifecycle::Draft || p->lifecycle == PlanLifecycle::Stale)) ownedDrafts.insert(*p->planId);
                break;
            case PlanningOperation::Confirm: adopt(service.confirm(job.planId, job.revision)); break;
            case PlanningOperation::Reject: adopt(service.reject(job.planId)); break;
            }
        } catch (const std::exception& e) {
            outcome.value = ServiceError{ErrorCode::InternalError, e.what(), std::nullopt, "planning/worker"};
        } catch (...) {
            outcome.value = ServiceError{ErrorCode::InternalError, "排课后台任务异常", std::nullopt, "planning/worker"};
        }
        {
            std::lock_guard<std::mutex> lock(mutex_);
            outcome_ = std::move(outcome); busy_ = false;
            if (stopping_) break;
        }
    }
    // Includes cancellation after a result was published but before the UI
    // consumed it. Applied plans are deliberately left intact.
    if (repository) {
        for (auto id : ownedDrafts) {
            try {
                auto stored = repository->loadPlan(id);
                if (stored.hasValue() && (stored.value().lifecycle == PlanLifecycle::Draft ||
                    stored.value().lifecycle == PlanLifecycle::Stale)) repository->rejectDraft(id);
            } catch (...) { /* A retained draft is never auto-applied. */ }
        }
    }
}
} // namespace smartschedule::desktop
