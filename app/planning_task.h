#pragma once
#include "application/services.h"
#include <condition_variable>
#include <mutex>
#include <thread>

namespace smartschedule::desktop {
enum class PlanningOperation { Generate, Load, Confirm, Reject };
struct PlanningOutcome {
    std::uint64_t taskId;
    PlanningOperation operation;
    std::variant<PlanPreview, CommitReceipt, Unit, ServiceError> value;
};

// A worker owns its repository connection for its entire lifetime. The window
// polls values; the worker never sends pointers/messages to a window handle.
class PlanningTask {
public:
    using RepositoryFactory = std::function<std::unique_ptr<IScheduleRepository>()>;
    explicit PlanningTask(RepositoryFactory factory);
    ~PlanningTask();
    PlanningTask(const PlanningTask&) = delete;
    PlanningTask& operator=(const PlanningTask&) = delete;
    bool generate(PlanningRequest request);
    bool load(PlanId id);
    bool confirm(PlanId id, Revision revision);
    bool reject(PlanId id);
    void cancel();
    void close();
    bool busy() const;
    SearchProgress progress() const;
    std::optional<PlanningOutcome> take();
private:
    struct Job {
        PlanningOperation operation;
        PlanningRequest request;
        PlanId planId = 0;
        Revision revision = 0;
        std::uint64_t taskId = 0;
        CancellationToken token{};
    };
    bool start(Job job);
    void run();
    RepositoryFactory factory_;
    mutable std::mutex mutex_;
    std::condition_variable ready_;
    std::optional<Job> job_;
    std::optional<PlanningOutcome> outcome_;
    SearchProgress progress_;
    CancellationSource cancellation_;
    bool busy_ = false, stopping_ = false;
    std::uint64_t sequence_ = 0;
    std::thread worker_;
};
} // namespace smartschedule::desktop
