#pragma once

#include "domain/conflict_checker.h"

#include <atomic>
#include <functional>
#include <stdexcept>
#include <string>

namespace smartschedule::test {

/**
 * @brief Explicit IConflictChecker test double for Member B's agent module tests.
 *
 * NOTE: This is strictly a test double and MUST NOT be shipped or used as A's production
 * ConflictChecker implementation.
 */
class ConflictCheckerDouble final : public IConflictChecker {
public:
    using EntryPredicate = std::function<bool(const ProposedEntry&)>;

    enum class Mode {
        Permissive,
        FailValidateContext,
        RejectSpecificEntry,
        FailValidatePlan,
        ThrowOnValidateContext,
        ThrowOnCheckEntry
    };

    explicit ConflictCheckerDouble(Mode mode = Mode::Permissive) : mode_(mode) {}

    void setMode(Mode mode) { mode_ = mode; }
    void setEntryRejectPredicate(EntryPredicate predicate) { rejectPredicate_ = std::move(predicate); }

    std::int64_t validateContextCalls() const noexcept { return validateContextCalls_.load(); }
    std::int64_t checkEntryCalls() const noexcept { return checkEntryCalls_.load(); }
    std::int64_t validatePlanCalls() const noexcept { return validatePlanCalls_.load(); }

    ValidationReport validateContext(const ScheduleContext&) const override {
        ++validateContextCalls_;
        if (mode_ == Mode::ThrowOnValidateContext) {
            throw std::runtime_error("Simulated ConflictChecker::validateContext exception");
        }
        ValidationReport report;
        if (mode_ == Mode::FailValidateContext) {
            ConstraintIssue issue;
            issue.constraintCode = "MOCK_CTX";
            issue.type = "MockContextFailure";
            issue.message = "Injected validateContext failure from test double.";
            report.issues.push_back(std::move(issue));
        }
        return report;
    }

    ValidationReport checkEntry(const ScheduleContext&,
                                const ProposedEntry& candidate,
                                const std::vector<ProposedEntry>&,
                                std::optional<EntityId> = std::nullopt) const override {
        ++checkEntryCalls_;
        if (mode_ == Mode::ThrowOnCheckEntry) {
            throw std::runtime_error("Simulated ConflictChecker::checkEntry exception");
        }
        ValidationReport report;
        if (mode_ == Mode::RejectSpecificEntry && rejectPredicate_ && rejectPredicate_(candidate)) {
            ConstraintIssue issue;
            issue.constraintCode = "MOCK_ENTRY";
            issue.type = "MockEntryRejected";
            issue.message = "Test double rejected candidate entry.";
            issue.courseIds = {candidate.courseId};
            issue.resourceIds = {candidate.classroomId};
            issue.overlap = candidate.slot;
            report.issues.push_back(std::move(issue));
        }
        return report;
    }

    ValidationReport validatePlan(const ScheduleContext&,
                                  const std::vector<ProposedEntry>&,
                                  const std::vector<EntityId>&,
                                  bool) const override {
        ++validatePlanCalls_;
        ValidationReport report;
        if (mode_ == Mode::FailValidatePlan) {
            ConstraintIssue issue;
            issue.constraintCode = "MOCK_PLAN";
            issue.type = "MockSecondaryValidationFailure";
            issue.message = "Injected validatePlan secondary verification failure.";
            report.issues.push_back(std::move(issue));
        }
        return report;
    }

private:
    Mode mode_;
    EntryPredicate rejectPredicate_;
    mutable std::atomic<std::int64_t> validateContextCalls_{0};
    mutable std::atomic<std::int64_t> checkEntryCalls_{0};
    mutable std::atomic<std::int64_t> validatePlanCalls_{0};
};

}  // namespace smartschedule::test
