#pragma once

#include "application/services.h"
#include "infrastructure/sqlite/sqlite_schedule_repository.h"

#include <filesystem>
#include <memory>
#include <string>

namespace smartschedule::desktop {

// Owns the single SQLite connection plus the services bound to it, and keeps
// the last read snapshot for the window. Every write goes through a service,
// so the interface layer never touches SQL or files directly.
class Session {
public:
    explicit Session(const std::filesystem::path& databasePath);

    bool reload();
    const ScheduleContext& context() const noexcept { return context_; }
    Revision revision() const noexcept { return context_.revision; }
    bool configured() const noexcept { return context_.semester.has_value(); }

    EntityId groupId() const noexcept { return groupId_; }
    void selectGroup(EntityId id) noexcept { groupId_ = id; }
    EntityId firstGroupId() const noexcept;

    const std::wstring& lastError() const noexcept { return lastError_; }

    bool apply(const CatalogMutation& command);
    bool apply(const ManualScheduleMutation& command);
    bool exportWeek(int week, const std::filesystem::path& path);

    SQLiteScheduleRepository& repository() noexcept { return *repository_; }
    const std::filesystem::path& databasePath() const noexcept { return databasePath_; }

private:
    void adopt(ScheduleContext context);

    std::filesystem::path databasePath_;
    std::unique_ptr<SQLiteScheduleRepository> repository_;
    ConflictChecker checker_;
    CatalogService catalog_;
    ScheduleService schedule_;
    ScheduleContext context_;
    EntityId groupId_ = 0;
    std::wstring lastError_;
};

// Renders a structured failure for a message box, including H-code details.
std::wstring describe(const ServiceError& error);

}  // namespace smartschedule::desktop
