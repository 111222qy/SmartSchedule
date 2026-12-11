#pragma once

#include "domain/result.h"

namespace smartschedule {

// B can inject an explicit test double while A implements the production checker.
class IConflictChecker {
public:
    virtual ~IConflictChecker() = default;
    virtual ValidationReport validateContext(const ScheduleContext& context) const = 0;
    virtual ValidationReport checkEntry(const ScheduleContext& context, const ProposedEntry& candidate,
        const std::vector<ProposedEntry>& additionalEntries,
        std::optional<EntityId> excludedEntryId = std::nullopt) const = 0;
    virtual ValidationReport validatePlan(const ScheduleContext& context,
        const std::vector<ProposedEntry>& additions,
        const std::vector<EntityId>& targetCourseIds, bool requireComplete) const = 0;
};

// Contract frozen for A. No placeholder implementation claims validity.
class ConflictChecker final : public IConflictChecker {
public:
    ValidationReport validateContext(const ScheduleContext& context) const override;
    ValidationReport checkEntry(const ScheduleContext& context, const ProposedEntry& candidate,
        const std::vector<ProposedEntry>& additionalEntries,
        std::optional<EntityId> excludedEntryId = std::nullopt) const override;
    ValidationReport validatePlan(const ScheduleContext& context,
        const std::vector<ProposedEntry>& additions,
        const std::vector<EntityId>& targetCourseIds, bool requireComplete) const override;
};

}  // namespace smartschedule
