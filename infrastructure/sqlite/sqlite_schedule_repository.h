#pragma once

#include "application/ports/schedule_repository.h"
#include "infrastructure/sqlite/database_connection.h"

#include <filesystem>
#include <memory>

namespace smartschedule {

// SQLite implementation of the frozen repository port. One instance owns one
// thread-confined connection; instances must not be shared across threads.
class SQLiteScheduleRepository final : public IScheduleRepository {
public:
    static Result<std::unique_ptr<SQLiteScheduleRepository>> open(const std::filesystem::path& path);
    // Throws std::runtime_error when the file cannot be opened or initialized.
    explicit SQLiteScheduleRepository(std::filesystem::path path);

    Result<ScheduleContext> loadContext() const override;
    Result<MutationReceipt> applyMutation(const CatalogOrScheduleMutation& mutation,
                                          Revision expectedRevision,
                                          const MutationValidator& validator) override;
    Result<PlanId> storeDraft(const SchedulePlan& plan) override;
    Result<StoredPlan> loadPlan(PlanId id) const override;
    Result<Unit> rejectDraft(PlanId id) override;
    Result<CommitReceipt> commitPlan(PlanId id, Revision expectedBaseRevision,
                                     const PlanCommitValidator& validator) override;

    DatabaseConnection& database() noexcept { return connection_; }

private:
    DatabaseConnection connection_;
};

}  // namespace smartschedule
