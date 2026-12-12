#pragma once

#include "domain/planning.h"

#include <optional>
#include <string>
#include <vector>

namespace smartschedule {
namespace snapshot {

// Storage text forms shared by the SQL columns and the JSON documents.
const char* roomTypeName(RoomType type);
RoomType roomTypeFromName(const std::string& name);
const char* weekRuleName(WeekRule rule);
WeekRule weekRuleFromName(const std::string& name);
const char* planStatusName(PlanStatus status);
PlanStatus planStatusFromName(const std::string& name);
const char* terminationReasonName(TerminationReason reason);
TerminationReason terminationReasonFromName(const std::string& name);
const char* planLifecycleName(PlanLifecycle lifecycle);
PlanLifecycle planLifecycleFromName(const std::string& name);

// context_json / request_json / result_json per docs/snapshot-format.md v1.
// Every parser restores objects through the domain constructors, so a
// syntactically valid document can still be rejected as invalid data.
std::string serializeContext(const ScheduleContext& context);
ScheduleContext parseContext(const std::string& text);

std::string serializeRequest(const PlanningRequest& request);
PlanningRequest parseRequest(const std::string& text);

struct ResultDocument {
    PlanStatus resultStatus = PlanStatus::InvalidInput;
    TerminationReason terminationReason = TerminationReason::Precheck;
    SearchStatistics statistics;
    std::optional<ScoreBreakdown> score;
    std::vector<UnscheduledItem> unscheduled;
    DecisionExplanation explanation;
    std::vector<ProposedEntry> entries;
    std::optional<CommitReceipt> receipt;
};

std::string serializeResult(const SchedulePlan& plan, const std::optional<CommitReceipt>& receipt);
ResultDocument parseResult(const std::string& text);

}  // namespace snapshot
}  // namespace smartschedule
