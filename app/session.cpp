#include "app/session.h"

#include "app/text.h"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace smartschedule::desktop {

Session::Session(const std::filesystem::path& databasePath)
    : databasePath_(databasePath), repository_(std::make_unique<SQLiteScheduleRepository>(databasePath)),
      checker_(),
      catalog_(*repository_, checker_),
      schedule_(*repository_, checker_) {
    if (!reload()) throw std::runtime_error("Cannot load the schedule database; existing data was preserved");
}

void Session::adopt(ScheduleContext context) {
    context_ = std::move(context);
    if (groupId_ != 0) {
        const auto found = std::find_if(context_.groups.begin(), context_.groups.end(),
                                        [this](const StudentGroup& group) { return group.id() == groupId_; });
        if (found == context_.groups.end()) groupId_ = 0;
    }
    if (groupId_ == 0) groupId_ = firstGroupId();
}

EntityId Session::firstGroupId() const noexcept {
    return context_.groups.empty() ? 0 : context_.groups.front().id();
}

bool Session::reload() {
    auto loaded = repository_->loadContext();
    if (!loaded.hasValue()) {
        lastError_ = describe(loaded.error());
        return false;
    }
    adopt(std::move(loaded.value()));
    return true;
}

bool Session::apply(const CatalogMutation& command) {
    lastError_.clear();
    auto result = catalog_.execute(command, context_.revision);
    if (!result.hasValue()) {
        lastError_ = describe(result.error());
        return false;
    }
    return reload();
}

bool Session::apply(const ManualScheduleMutation& command) {
    lastError_.clear();
    auto result = schedule_.execute(command, context_.revision);
    if (!result.hasValue()) {
        lastError_ = describe(result.error());
        return false;
    }
    return reload();
}

bool Session::exportWeek(int week, const std::filesystem::path& path) {
    lastError_.clear();
    if (groupId_ == 0) {
        lastError_ = L"请先选择班级";
        return false;
    }
    auto result = schedule_.exportWeek(groupId_, week, path);
    if (!result.hasValue()) {
        lastError_ = describe(result.error());
        return false;
    }
    return true;
}

std::wstring describe(const ServiceError& error) {
    std::wstring text = toWide(error.userMessage);
    if (error.validation.has_value()) {
        std::size_t shown = 0;
        for (const ConstraintIssue& issue : error.validation->issues) {
            if (shown == 4) {
                text += L"\n…";
                break;
            }
            ++shown;
            text += L"\n· ";
            text += toWide(issue.constraintCode);
            text += L" ";
            text += toWide(issue.message);
        }
    }
    return text;
}

}  // namespace smartschedule::desktop
