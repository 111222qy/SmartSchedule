#include "infrastructure/sqlite/snapshot_json.h"

#include "infrastructure/sqlite/json.h"

#include <algorithm>
#include <initializer_list>
#include <utility>

namespace smartschedule {
namespace snapshot {
namespace {

using json::JsonValue;

JsonValue num(std::int64_t value) { return JsonValue::number(value); }
JsonValue num(int value) { return JsonValue::number(value); }
JsonValue str(std::string value) { return JsonValue::text(std::move(value)); }
JsonValue boolean(bool value) { return JsonValue::boolean(value); }

JsonValue object(std::initializer_list<std::pair<const char*, JsonValue>> members) {
    JsonValue::Object values;
    values.reserve(members.size());
    for (const auto& [key, value] : members) values.emplace_back(key, value);
    return JsonValue::object(std::move(values));
}

const JsonValue& required(const JsonValue& parent, const char* key) {
    const JsonValue* value = parent.find(key);
    if (value == nullptr) throw json::JsonError(std::string("Missing snapshot field: ") + key);
    return *value;
}

std::int64_t numberField(const JsonValue& parent, const char* key) {
    return required(parent, key).asNumber();
}

int intField(const JsonValue& parent, const char* key) {
    const std::int64_t value = numberField(parent, key);
    if (value < -2147483647LL || value > 2147483647LL)
        throw json::JsonError(std::string("Field out of 32-bit range: ") + key);
    return static_cast<int>(value);
}

std::string textField(const JsonValue& parent, const char* key) {
    return required(parent, key).asText();
}

bool boolField(const JsonValue& parent, const char* key) { return required(parent, key).asBoolean(); }

void checkContractVersion(const JsonValue& root) {
    const std::int64_t version = numberField(root, "contractVersion");
    if (version != 1) throw json::JsonError("Unsupported snapshot contract version");
}

JsonValue slotJson(const TimeSlot& slot) {
    return object({{"weekday", num(slot.weekday())},
                   {"startPeriod", num(slot.startPeriod())},
                   {"duration", num(slot.duration())}});
}

JsonValue weeksJson(const WeekPattern& weeks) {
    return object({{"weekFrom", num(weeks.weekFrom())},
                   {"weekTo", num(weeks.weekTo())},
                   {"rule", str(weekRuleName(weeks.rule()))}});
}

JsonValue unavailabilityJson(const Unavailability& item) {
    return object({{"slot", slotJson(item.slot)}, {"weeks", weeksJson(item.weeks)}});
}

TimeSlot parseSlot(const JsonValue& value) {
    return TimeSlot(intField(value, "weekday"), intField(value, "startPeriod"), intField(value, "duration"));
}

WeekPattern parseWeeks(const JsonValue& value) {
    return WeekPattern(intField(value, "weekFrom"), intField(value, "weekTo"),
                       weekRuleFromName(textField(value, "rule")));
}

std::vector<Unavailability> parseUnavailability(const JsonValue& value) {
    std::vector<Unavailability> items;
    for (const auto& item : value.asArray())
        items.push_back(Unavailability{parseSlot(required(item, "slot")), parseWeeks(required(item, "weeks"))});
    return items;
}

JsonValue entryJson(const ProposedEntry& entry) {
    return object({{"entryIndex", num(entry.entryIndex)},
                   {"courseId", num(entry.courseId)},
                   {"classroomId", num(entry.classroomId)},
                   {"slot", slotJson(entry.slot)}});
}

ProposedEntry parseEntry(const JsonValue& value) {
    return ProposedEntry{numberField(value, "entryIndex"), numberField(value, "courseId"),
                         numberField(value, "classroomId"), parseSlot(required(value, "slot"))};
}

JsonValue scoreComponentJson(const ScoreComponent& component) {
    return object(
        {{"raw", num(component.raw)}, {"weight", num(component.weight)}, {"weighted", num(component.weighted)}});
}

ScoreComponent parseScoreComponent(const JsonValue& value) {
    ScoreComponent component;
    component.raw = numberField(value, "raw");
    component.weight = intField(value, "weight");
    component.weighted = numberField(value, "weighted");
    return component;
}

JsonValue scoreJson(const ScoreBreakdown& score) {
    return object({{"latePeriods", scoreComponentJson(score.latePeriods)},
                   {"dailyLoad", scoreComponentJson(score.dailyLoad)},
                   {"consecutiveTeaching", scoreComponentJson(score.consecutiveTeaching)},
                   {"groupGaps", scoreComponentJson(score.groupGaps)},
                   {"spareCapacity", scoreComponentJson(score.spareCapacity)},
                   {"totalPenalty", num(score.totalPenalty)}});
}

ScoreBreakdown parseScore(const JsonValue& value) {
    ScoreBreakdown score;
    score.latePeriods = parseScoreComponent(required(value, "latePeriods"));
    score.dailyLoad = parseScoreComponent(required(value, "dailyLoad"));
    score.consecutiveTeaching = parseScoreComponent(required(value, "consecutiveTeaching"));
    score.groupGaps = parseScoreComponent(required(value, "groupGaps"));
    score.spareCapacity = parseScoreComponent(required(value, "spareCapacity"));
    score.totalPenalty = numberField(value, "totalPenalty");
    return score;
}

JsonValue statisticsJson(const SearchStatistics& statistics) {
    return object({{"nodesVisited", num(statistics.nodesVisited)},
                   {"elapsedMs", num(statistics.elapsedMs)},
                   {"completeSearch", boolean(statistics.completeSearch)},
                   {"optimalityProven", boolean(statistics.optimalityProven)}});
}

SearchStatistics parseStatistics(const JsonValue& value) {
    SearchStatistics statistics;
    statistics.nodesVisited = numberField(value, "nodesVisited");
    statistics.elapsedMs = numberField(value, "elapsedMs");
    statistics.completeSearch = boolField(value, "completeSearch");
    statistics.optimalityProven = boolField(value, "optimalityProven");
    return statistics;
}

JsonValue idArrayJson(const std::vector<EntityId>& ids) {
    JsonValue::Array values;
    values.reserve(ids.size());
    for (const EntityId id : ids) values.push_back(num(id));
    return JsonValue::array(std::move(values));
}

JsonValue indexArrayJson(const std::vector<std::int64_t>& indices) {
    JsonValue::Array values;
    values.reserve(indices.size());
    for (const std::int64_t index : indices) values.push_back(num(index));
    return JsonValue::array(std::move(values));
}

JsonValue intArrayJson(const std::vector<int>& numbers) {
    JsonValue::Array values;
    values.reserve(numbers.size());
    for (const int number : numbers) values.push_back(num(number));
    return JsonValue::array(std::move(values));
}

JsonValue stringArrayJson(const std::vector<std::string>& texts) {
    JsonValue::Array values;
    values.reserve(texts.size());
    for (const auto& text : texts) values.push_back(str(text));
    return JsonValue::array(std::move(values));
}

std::vector<EntityId> parseIdArray(const JsonValue& value) {
    std::vector<EntityId> ids;
    for (const auto& item : value.asArray()) ids.push_back(item.asNumber());
    return ids;
}

std::vector<int> parseIntArray(const JsonValue& value) {
    std::vector<int> numbers;
    for (const auto& item : value.asArray()) {
        const std::int64_t number = item.asNumber();
        if (number < -2147483647LL || number > 2147483647LL) throw json::JsonError("Integer out of 32-bit range");
        numbers.push_back(static_cast<int>(number));
    }
    return numbers;
}

std::vector<std::string> parseStringArray(const JsonValue& value) {
    std::vector<std::string> texts;
    for (const auto& item : value.asArray()) texts.push_back(item.asText());
    return texts;
}

JsonValue issueJson(const ConstraintIssue& issue) {
    return object({{"constraintCode", str(issue.constraintCode)},
                   {"type", str(issue.type)},
                   {"message", str(issue.message)},
                   {"courseIds", idArrayJson(issue.courseIds)},
                   {"entryIds", idArrayJson(issue.entryIds)},
                   {"resourceIds", idArrayJson(issue.resourceIds)},
                   {"proposedIndices", indexArrayJson(issue.proposedIndices)},
                   {"overlappingWeeks", intArrayJson(issue.overlappingWeeks)},
                   {"overlap", issue.overlap ? slotJson(*issue.overlap) : JsonValue::null()}});
}

ConstraintIssue parseIssue(const JsonValue& value) {
    ConstraintIssue issue;
    issue.constraintCode = textField(value, "constraintCode");
    issue.type = textField(value, "type");
    issue.message = textField(value, "message");
    issue.courseIds = parseIdArray(required(value, "courseIds"));
    issue.entryIds = parseIdArray(required(value, "entryIds"));
    issue.resourceIds = parseIdArray(required(value, "resourceIds"));
    issue.proposedIndices = parseIdArray(required(value, "proposedIndices"));
    issue.overlappingWeeks = parseIntArray(required(value, "overlappingWeeks"));
    const JsonValue& overlap = required(value, "overlap");
    if (!overlap.isNull()) issue.overlap = parseSlot(overlap);
    return issue;
}

JsonValue blockingReasonJson(const BlockingReason& reason) {
    JsonValue::Array examples;
    examples.reserve(reason.examples.size());
    for (const auto& issue : reason.examples) examples.push_back(issueJson(issue));
    return object({{"code", str(reason.code)},
                   {"candidateCount", num(reason.candidateCount)},
                   {"examples", JsonValue::array(std::move(examples))}});
}

BlockingReason parseBlockingReason(const JsonValue& value) {
    BlockingReason reason;
    reason.code = textField(value, "code");
    reason.candidateCount = numberField(value, "candidateCount");
    for (const auto& example : required(value, "examples").asArray())
        reason.examples.push_back(parseIssue(example));
    return reason;
}

JsonValue unscheduledJson(const UnscheduledItem& item) {
    JsonValue::Array blockers;
    blockers.reserve(item.blockers.size());
    for (const auto& blocker : item.blockers) blockers.push_back(blockingReasonJson(blocker));
    return object({{"courseId", num(item.courseId)},
                   {"remainingWeeklyPeriods", num(item.remainingWeeklyPeriods)},
                   {"blockers", JsonValue::array(std::move(blockers))}});
}

UnscheduledItem parseUnscheduled(const JsonValue& value) {
    UnscheduledItem item;
    item.courseId = numberField(value, "courseId");
    item.remainingWeeklyPeriods = intField(value, "remainingWeeklyPeriods");
    for (const auto& blocker : required(value, "blockers").asArray())
        item.blockers.push_back(parseBlockingReason(blocker));
    return item;
}

JsonValue choiceJson(const ChoiceExplanation& choice) {
    JsonValue::Array alternatives;
    alternatives.reserve(choice.examinedAlternatives.size());
    for (const auto& issue : choice.examinedAlternatives) alternatives.push_back(issueJson(issue));
    return object({{"entryIndex", num(choice.entryIndex)},
                   {"reasons", stringArrayJson(choice.reasons)},
                   {"examinedAlternatives", JsonValue::array(std::move(alternatives))}});
}

ChoiceExplanation parseChoice(const JsonValue& value) {
    ChoiceExplanation choice;
    choice.entryIndex = numberField(value, "entryIndex");
    choice.reasons = parseStringArray(required(value, "reasons"));
    for (const auto& issue : required(value, "examinedAlternatives").asArray())
        choice.examinedAlternatives.push_back(parseIssue(issue));
    return choice;
}

JsonValue explanationJson(const DecisionExplanation& explanation) {
    JsonValue::Array choices;
    choices.reserve(explanation.choices.size());
    for (const auto& choice : explanation.choices) choices.push_back(choiceJson(choice));
    return object({{"choices", JsonValue::array(std::move(choices))},
                   {"notes", stringArrayJson(explanation.notes)}});
}

DecisionExplanation parseExplanation(const JsonValue& value) {
    DecisionExplanation explanation;
    for (const auto& choice : required(value, "choices").asArray())
        explanation.choices.push_back(parseChoice(choice));
    explanation.notes = parseStringArray(required(value, "notes"));
    return explanation;
}

JsonValue receiptJson(const CommitReceipt& receipt) {
    return object({{"planId", num(receipt.planId)},
                   {"insertedEntryIds", idArrayJson(receipt.insertedEntryIds)},
                   {"appliedRevision", num(receipt.appliedRevision)},
                   {"appliedAt", str(receipt.appliedAt)},
                   {"alreadyApplied", boolean(receipt.alreadyApplied)}});
}

CommitReceipt parseReceipt(const JsonValue& value) {
    CommitReceipt receipt;
    receipt.planId = numberField(value, "planId");
    receipt.insertedEntryIds = parseIdArray(required(value, "insertedEntryIds"));
    receipt.appliedRevision = numberField(value, "appliedRevision");
    receipt.appliedAt = textField(value, "appliedAt");
    receipt.alreadyApplied = boolField(value, "alreadyApplied");
    return receipt;
}

JsonValue semesterJson(const SemesterSettings& semester) {
    JsonValue::Array slots;
    for (const auto& [weekday, period] : semester.allowedSlots())
        slots.push_back(object({{"weekday", num(weekday)}, {"period", num(period)}}));
    return object({{"startDate", str(semester.startDate().toString())},
                   {"totalWeeks", num(semester.totalWeeks())},
                   {"periodsPerDay", num(semester.periodsPerDay())},
                   {"allowedSlots", JsonValue::array(std::move(slots))}});
}

SemesterSettings parseSemester(const JsonValue& value) {
    SemesterSettings::AllowedSlots slots;
    for (const auto& item : required(value, "allowedSlots").asArray())
        slots.emplace(intField(item, "weekday"), intField(item, "period"));
    return SemesterSettings(LocalDate::parse(textField(value, "startDate")), intField(value, "totalWeeks"),
                            intField(value, "periodsPerDay"), std::move(slots));
}

}  // namespace

const char* roomTypeName(RoomType type) {
    switch (type) {
    case RoomType::General: return "general";
    case RoomType::Lab: return "lab";
    case RoomType::Sports: return "sports";
    }
    throw json::JsonError("Unknown room type value");
}

RoomType roomTypeFromName(const std::string& name) {
    if (name == "general") return RoomType::General;
    if (name == "lab") return RoomType::Lab;
    if (name == "sports") return RoomType::Sports;
    throw json::JsonError("Unknown room type text: " + name);
}

const char* weekRuleName(WeekRule rule) {
    switch (rule) {
    case WeekRule::Every: return "every";
    case WeekRule::Odd: return "odd";
    case WeekRule::Even: return "even";
    }
    throw json::JsonError("Unknown week rule value");
}

WeekRule weekRuleFromName(const std::string& name) {
    if (name == "every") return WeekRule::Every;
    if (name == "odd") return WeekRule::Odd;
    if (name == "even") return WeekRule::Even;
    throw json::JsonError("Unknown week rule text: " + name);
}

const char* planStatusName(PlanStatus status) {
    switch (status) {
    case PlanStatus::Complete: return "complete";
    case PlanStatus::Partial: return "partial";
    case PlanStatus::Infeasible: return "infeasible";
    case PlanStatus::BudgetExceeded: return "budget_exceeded";
    case PlanStatus::Cancelled: return "cancelled";
    case PlanStatus::InvalidInput: return "invalid_input";
    }
    throw json::JsonError("Unknown plan status value");
}

PlanStatus planStatusFromName(const std::string& name) {
    if (name == "complete") return PlanStatus::Complete;
    if (name == "partial") return PlanStatus::Partial;
    if (name == "infeasible") return PlanStatus::Infeasible;
    if (name == "budget_exceeded") return PlanStatus::BudgetExceeded;
    if (name == "cancelled") return PlanStatus::Cancelled;
    if (name == "invalid_input") return PlanStatus::InvalidInput;
    throw json::JsonError("Unknown plan status text: " + name);
}

const char* terminationReasonName(TerminationReason reason) {
    switch (reason) {
    case TerminationReason::Exhausted: return "exhausted";
    case TerminationReason::NodeLimit: return "node_limit";
    case TerminationReason::TimeLimit: return "time_limit";
    case TerminationReason::UserCancelled: return "user_cancelled";
    case TerminationReason::Precheck: return "precheck";
    }
    throw json::JsonError("Unknown termination reason value");
}

TerminationReason terminationReasonFromName(const std::string& name) {
    if (name == "exhausted") return TerminationReason::Exhausted;
    if (name == "node_limit") return TerminationReason::NodeLimit;
    if (name == "time_limit") return TerminationReason::TimeLimit;
    if (name == "user_cancelled") return TerminationReason::UserCancelled;
    if (name == "precheck") return TerminationReason::Precheck;
    throw json::JsonError("Unknown termination reason text: " + name);
}

const char* planLifecycleName(PlanLifecycle lifecycle) {
    switch (lifecycle) {
    case PlanLifecycle::Draft: return "draft";
    case PlanLifecycle::Applied: return "applied";
    case PlanLifecycle::Rejected: return "rejected";
    case PlanLifecycle::Stale: return "stale";
    }
    throw json::JsonError("Unknown plan lifecycle value");
}

PlanLifecycle planLifecycleFromName(const std::string& name) {
    if (name == "draft") return PlanLifecycle::Draft;
    if (name == "applied") return PlanLifecycle::Applied;
    if (name == "rejected") return PlanLifecycle::Rejected;
    if (name == "stale") return PlanLifecycle::Stale;
    throw json::JsonError("Unknown plan lifecycle text: " + name);
}

std::string serializeContext(const ScheduleContext& context) {
    JsonValue::Array teachers;
    teachers.reserve(context.teachers.size());
    for (const auto& teacher : context.teachers) {
        JsonValue::Array items;
        items.reserve(teacher.data().unavailability.size());
        for (const auto& item : teacher.data().unavailability) items.push_back(unavailabilityJson(item));
        teachers.push_back(object({{"id", num(teacher.id())},
                                   {"code", str(teacher.data().code)},
                                   {"name", str(teacher.data().name)},
                                   {"unavailability", JsonValue::array(std::move(items))}}));
    }

    JsonValue::Array groups;
    groups.reserve(context.groups.size());
    for (const auto& group : context.groups) {
        groups.push_back(object({{"id", num(group.id())},
                                 {"code", str(group.data().code)},
                                 {"name", str(group.data().name)},
                                 {"studentCount", num(group.data().studentCount)}}));
    }

    JsonValue::Array classrooms;
    classrooms.reserve(context.classrooms.size());
    for (const auto& classroom : context.classrooms) {
        JsonValue::Array items;
        items.reserve(classroom.data().unavailability.size());
        for (const auto& item : classroom.data().unavailability) items.push_back(unavailabilityJson(item));
        classrooms.push_back(object({{"id", num(classroom.id())},
                                     {"code", str(classroom.data().code)},
                                     {"name", str(classroom.data().name)},
                                     {"capacity", num(classroom.data().capacity)},
                                     {"roomType", str(roomTypeName(classroom.data().roomType))},
                                     {"unavailability", JsonValue::array(std::move(items))}}));
    }

    JsonValue::Array courses;
    courses.reserve(context.courses.size());
    for (const auto& course : context.courses) {
        courses.push_back(object({{"id", num(course.id())},
                                  {"code", str(course.data().code)},
                                  {"name", str(course.data().name)},
                                  {"teacherId", num(course.data().teacherId)},
                                  {"groupId", num(course.data().groupId)},
                                  {"weeklyPeriods", num(course.data().weeklyPeriods)},
                                  {"sessionPeriods", num(course.data().sessionPeriods)},
                                  {"requiredRoomType", str(roomTypeName(course.data().requiredRoomType))},
                                  {"weeks", weeksJson(course.data().weeks)}}));
    }

    JsonValue::Array entries;
    entries.reserve(context.currentEntries.size());
    for (const auto& entry : context.currentEntries) {
        entries.push_back(object({{"id", num(entry.id())},
                                  {"courseId", num(entry.data().courseId)},
                                  {"classroomId", num(entry.data().classroomId)},
                                  {"slot", slotJson(entry.data().slot)}}));
    }

    return object({{"contractVersion", num(1)},
                   {"revision", num(context.revision)},
                   {"semester", context.semester ? semesterJson(*context.semester) : JsonValue::null()},
                   {"teachers", JsonValue::array(std::move(teachers))},
                   {"groups", JsonValue::array(std::move(groups))},
                   {"classrooms", JsonValue::array(std::move(classrooms))},
                   {"courses", JsonValue::array(std::move(courses))},
                   {"currentEntries", JsonValue::array(std::move(entries))}})
        .dump();
}

ScheduleContext parseContext(const std::string& text) {
    const JsonValue root = JsonValue::parse(text);
    checkContractVersion(root);
    ScheduleContext context;
    context.revision = numberField(root, "revision");
    const JsonValue& semester = required(root, "semester");
    if (!semester.isNull()) context.semester.emplace(parseSemester(semester));

    for (const auto& item : required(root, "teachers").asArray()) {
        TeacherData data{textField(item, "code"), textField(item, "name"),
                         parseUnavailability(required(item, "unavailability"))};
        context.teachers.emplace_back(numberField(item, "id"), std::move(data));
    }
    for (const auto& item : required(root, "groups").asArray()) {
        StudentGroupData data{textField(item, "code"), textField(item, "name"), intField(item, "studentCount")};
        context.groups.emplace_back(numberField(item, "id"), std::move(data));
    }
    for (const auto& item : required(root, "classrooms").asArray()) {
        ClassroomData data{textField(item, "code"), textField(item, "name"), intField(item, "capacity"),
                           roomTypeFromName(textField(item, "roomType")),
                           parseUnavailability(required(item, "unavailability"))};
        context.classrooms.emplace_back(numberField(item, "id"), std::move(data));
    }
    for (const auto& item : required(root, "courses").asArray()) {
        CourseData data{textField(item, "code"),
                        textField(item, "name"),
                        numberField(item, "teacherId"),
                        numberField(item, "groupId"),
                        intField(item, "weeklyPeriods"),
                        intField(item, "sessionPeriods"),
                        roomTypeFromName(textField(item, "requiredRoomType")),
                        parseWeeks(required(item, "weeks"))};
        context.courses.emplace_back(numberField(item, "id"), std::move(data));
    }
    for (const auto& item : required(root, "currentEntries").asArray()) {
        ScheduleEntryData data{numberField(item, "courseId"), numberField(item, "classroomId"),
                               parseSlot(required(item, "slot"))};
        context.currentEntries.emplace_back(numberField(item, "id"), std::move(data));
    }
    return context;
}

std::string serializeRequest(const PlanningRequest& request) {
    std::vector<EntityId> targets = request.targetCourseIds;
    std::sort(targets.begin(), targets.end());
    targets.erase(std::unique(targets.begin(), targets.end()), targets.end());

    const SchedulingPreferences& preferences = request.preferences;
    return object({{"contractVersion", num(1)},
                   {"targetCourseIds", idArrayJson(targets)},
                   {"preferences",
                    object({{"latePeriods", num(preferences.latePeriods)},
                            {"dailyLoad", num(preferences.dailyLoad)},
                            {"consecutiveTeaching", num(preferences.consecutiveTeaching)},
                            {"groupGaps", num(preferences.groupGaps)},
                            {"spareCapacity", num(preferences.spareCapacity)}})},
                   {"budget",
                    object({{"maxNodes", num(request.budget.maxNodes)},
                            {"maxElapsedMs", request.budget.maxElapsedMs ? num(*request.budget.maxElapsedMs)
                                                                        : JsonValue::null()}})}})
        .dump();
}

PlanningRequest parseRequest(const std::string& text) {
    const JsonValue root = JsonValue::parse(text);
    checkContractVersion(root);
    PlanningRequest request;
    request.targetCourseIds = parseIdArray(required(root, "targetCourseIds"));
    const JsonValue& preferences = required(root, "preferences");
    request.preferences.latePeriods = intField(preferences, "latePeriods");
    request.preferences.dailyLoad = intField(preferences, "dailyLoad");
    request.preferences.consecutiveTeaching = intField(preferences, "consecutiveTeaching");
    request.preferences.groupGaps = intField(preferences, "groupGaps");
    request.preferences.spareCapacity = intField(preferences, "spareCapacity");
    const JsonValue& budget = required(root, "budget");
    request.budget.maxNodes = numberField(budget, "maxNodes");
    // A JSON null means "no wall-clock deadline" and must reset the field; leaving
    // the default in place would silently turn an unbounded request into a bounded one.
    const JsonValue& elapsed = required(budget, "maxElapsedMs");
    request.budget.maxElapsedMs =
        elapsed.isNull() ? std::nullopt : std::optional<std::int64_t>(elapsed.asNumber());
    return request;
}

std::string serializeResult(const SchedulePlan& plan, const std::optional<CommitReceipt>& receipt) {
    JsonValue::Array entries;
    entries.reserve(plan.entries.size());
    for (const auto& entry : plan.entries) entries.push_back(entryJson(entry));

    JsonValue::Array unscheduled;
    unscheduled.reserve(plan.unscheduled.size());
    for (const auto& item : plan.unscheduled) unscheduled.push_back(unscheduledJson(item));

    return object({{"contractVersion", num(plan.contractVersion)},
                   {"resultStatus", str(planStatusName(plan.resultStatus))},
                   {"terminationReason", str(terminationReasonName(plan.terminationReason))},
                   {"statistics", statisticsJson(plan.statistics)},
                   {"score", plan.score ? scoreJson(*plan.score) : JsonValue::null()},
                   {"unscheduled", JsonValue::array(std::move(unscheduled))},
                   {"explanation", explanationJson(plan.explanation)},
                   {"entries", JsonValue::array(std::move(entries))},
                   {"receipt", receipt ? receiptJson(*receipt) : JsonValue::null()}})
        .dump();
}

ResultDocument parseResult(const std::string& text) {
    const JsonValue root = JsonValue::parse(text);
    checkContractVersion(root);
    ResultDocument document;
    document.resultStatus = planStatusFromName(textField(root, "resultStatus"));
    document.terminationReason = terminationReasonFromName(textField(root, "terminationReason"));
    document.statistics = parseStatistics(required(root, "statistics"));
    const JsonValue& score = required(root, "score");
    if (!score.isNull()) document.score = parseScore(score);
    for (const auto& item : required(root, "unscheduled").asArray())
        document.unscheduled.push_back(parseUnscheduled(item));
    document.explanation = parseExplanation(required(root, "explanation"));
    for (const auto& item : required(root, "entries").asArray()) document.entries.push_back(parseEntry(item));
    const JsonValue& receipt = required(root, "receipt");
    if (!receipt.isNull()) document.receipt = parseReceipt(receipt);
    return document;
}

}  // namespace snapshot
}  // namespace smartschedule
