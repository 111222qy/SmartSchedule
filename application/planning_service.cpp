#include "application/services.h"
#include "agent/plan_evaluator.h"

#include <algorithm>
#include <chrono>
#include <sstream>

namespace smartschedule {
namespace {
ServiceError error(ErrorCode code, const std::string& message) {
    return {code, message, std::nullopt, "planning/service"};
}
void issue(ValidationReport& report, const std::string& message) {
    ConstraintIssue item;
    item.constraintCode = "CONTRACT";
    item.type = "InvalidPlan";
    item.message = message;
    report.issues.push_back(std::move(item));
}

// An exact value encoding, internal to the application. No persistence format
// or infrastructure dependency is used to compare the frozen business input.
class Values {
public:
    template<class T> void add(T value) { out_ << value << ';'; }
    void add(const std::string& value) { out_ << value.size() << ':' << value << ';'; }
    void add(const TimeSlot& s) { add(s.weekday()); add(s.startPeriod()); add(s.duration()); }
    void add(const WeekPattern& w) { add(w.weekFrom()); add(w.weekTo()); add(static_cast<int>(w.rule())); }
    void add(const std::vector<Unavailability>& values) {
        add(values.size());
        for (const auto& v : values) { add(v.slot); add(v.weeks); }
    }
    std::string str() const { return out_.str(); }
private:
    std::ostringstream out_;
};
std::string values(const ScheduleContext& c) {
    Values v;
    v.add(c.revision); v.add(c.semester.has_value());
    if (c.semester) {
        const auto& s = *c.semester;
        v.add(s.startDate().toString()); v.add(s.totalWeeks()); v.add(s.periodsPerDay());
        v.add(s.allowedSlots().size());
        for (const auto& slot : s.allowedSlots()) { v.add(slot.first); v.add(slot.second); }
    }
    v.add(c.teachers.size());
    for (const auto& t : c.teachers) {
        v.add(t.id()); v.add(t.data().code); v.add(t.data().name); v.add(t.data().unavailability);
    }
    v.add(c.groups.size());
    for (const auto& g : c.groups) {
        v.add(g.id()); v.add(g.data().code); v.add(g.data().name); v.add(g.data().studentCount);
    }
    v.add(c.classrooms.size());
    for (const auto& r : c.classrooms) {
        v.add(r.id()); v.add(r.data().code); v.add(r.data().name); v.add(r.data().capacity);
        v.add(static_cast<int>(r.data().roomType)); v.add(r.data().unavailability);
    }
    v.add(c.courses.size());
    for (const auto& course : c.courses) {
        const auto& d = course.data();
        v.add(course.id()); v.add(d.code); v.add(d.name); v.add(d.teacherId); v.add(d.groupId);
        v.add(d.weeklyPeriods); v.add(d.sessionPeriods); v.add(static_cast<int>(d.requiredRoomType)); v.add(d.weeks);
    }
    v.add(c.currentEntries.size());
    for (const auto& e : c.currentEntries) {
        v.add(e.id()); v.add(e.data().courseId); v.add(e.data().classroomId); v.add(e.data().slot);
    }
    return v.str();
}
std::string values(const PlanningRequest& r) {
    Values v;
    v.add(r.targetCourseIds.size());
    for (auto id : r.targetCourseIds) v.add(id);
    v.add(r.preferences.latePeriods); v.add(r.preferences.dailyLoad);
    v.add(r.preferences.consecutiveTeaching); v.add(r.preferences.groupGaps); v.add(r.preferences.spareCapacity);
    v.add(r.budget.maxNodes); v.add(r.budget.maxElapsedMs.has_value());
    if (r.budget.maxElapsedMs) v.add(*r.budget.maxElapsedMs);
    return v.str();
}
std::string values(const ScoreBreakdown& s) {
    Values v;
    for (const auto& c : {s.latePeriods, s.dailyLoad, s.consecutiveTeaching, s.groupGaps, s.spareCapacity}) {
        v.add(c.raw); v.add(c.weight); v.add(c.weighted);
    }
    v.add(s.totalPenalty); return v.str();
}
ValidationReport requestIssues(const ScheduleContext& context, const PlanningRequest& request) {
    ValidationReport report;
    std::set<EntityId> targets;
    if (request.targetCourseIds.empty()) issue(report, "请选择需要排课的课程");
    for (auto id : request.targetCourseIds) {
        if (!targets.insert(id).second || std::none_of(context.courses.begin(), context.courses.end(),
            [id](const Course& c) { return c.id() == id; })) issue(report, "课程不存在或目标课程重复");
    }
    for (int weight : {request.preferences.latePeriods, request.preferences.dailyLoad,
         request.preferences.consecutiveTeaching, request.preferences.groupGaps, request.preferences.spareCapacity})
        if (weight < 0 || weight > 10) issue(report, "偏好权重必须在 0 至 10 之间");
    const auto safeMs = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::duration::max()).count() / 2;
    if (request.budget.maxNodes <= 0 || (request.budget.maxElapsedMs &&
        (*request.budget.maxElapsedMs <= 0 || *request.budget.maxElapsedMs > safeMs)))
        issue(report, "搜索预算无效或超出时钟可表示范围");
    return report;
}
ValidationReport validate(const IConflictChecker& checker, const ScheduleContext& current,
                          const SchedulePlan& plan) {
    auto report = requestIssues(current, plan.request);
    if (values(current) != values(plan.baseContext)) issue(report, "方案改变了冻结的业务快照");
    if (plan.contractVersion != 1 || plan.algorithmVersion.empty()) issue(report, "方案版本无效");
    std::set<std::int64_t> indices;
    for (const auto& e : plan.entries) {
        if (e.entryIndex < 0 || !indices.insert(e.entryIndex).second) issue(report, "候选安排编号无效或重复");
        if (std::find(plan.request.targetCourseIds.begin(), plan.request.targetCourseIds.end(), e.courseId)
            == plan.request.targetCourseIds.end()) issue(report, "方案包含未选择的课程");
    }
    if (!report.ok()) return report;
    auto contextReport = checker.validateContext(current);
    report.issues.insert(report.issues.end(), contextReport.issues.begin(), contextReport.issues.end());
    auto checked = checker.validatePlan(current, plan.entries, plan.request.targetCourseIds,
                                        plan.resultStatus == PlanStatus::Complete);
    report.issues.insert(report.issues.end(), checked.issues.begin(), checked.issues.end());
    if (report.ok()) {
        const auto score = PlanEvaluator::evaluate(current, plan.request.targetCourseIds, plan.entries, plan.request.preferences);
        if (plan.score && values(*plan.score) != values(score)) issue(report, "方案评分与独立重算结果不一致");
        if (plan.resultStatus == PlanStatus::Complete && (!plan.score || !plan.unscheduled.empty()))
            issue(report, "完整方案缺少评分或仍有未排课时");
    }
    return report;
}
PlanPreview cancelled() {
    PlanPreview preview;
    preview.result.resultStatus = PlanStatus::Cancelled;
    preview.result.terminationReason = TerminationReason::UserCancelled;
    return preview;
}
} // namespace

PlanningService::PlanningService(IScheduleRepository& repository, const IScheduleAgent& agent,
                                 const IConflictChecker& checker)
    : repository_(repository), agent_(agent), checker_(checker) {}

Result<PlanPreview> PlanningService::generate(const PlanningRequest& request, const CancellationToken& cancellation,
                                             ProgressCallback progress) {
    try {
        if (cancellation.isCancellationRequested()) return Result<PlanPreview>::success(cancelled());
        auto context = repository_.loadContext();
        if (!context.hasValue()) return Result<PlanPreview>::failure(context.error());
        if (!context.value().semester) return Result<PlanPreview>::failure(error(ErrorCode::NotConfigured, "请先配置学期"));
        auto report = requestIssues(context.value(), request);
        auto checked = checker_.validateContext(context.value());
        report.issues.insert(report.issues.end(), checked.issues.begin(), checked.issues.end());
        if (!report.ok()) return Result<PlanPreview>::failure({ErrorCode::InvalidInput, "排课输入无效", report, "planning/input"});
        auto generated = agent_.generatePlan(context.value(), request, cancellation, std::move(progress));
        if (!generated.hasValue()) return Result<PlanPreview>::failure(generated.error());
        if (cancellation.isCancellationRequested() || generated.value().resultStatus == PlanStatus::Cancelled)
            return Result<PlanPreview>::success(cancelled());
        PlanPreview preview;
        preview.result = std::move(generated.value());
        if (preview.result.plan) {
            auto& plan = *preview.result.plan;
            auto validation = validate(checker_, context.value(), plan);
            if (plan.planId || values(request) != values(plan.request) || plan.resultStatus != preview.result.resultStatus ||
                plan.terminationReason != preview.result.terminationReason || plan.resultStatus == PlanStatus::InvalidInput ||
                plan.resultStatus == PlanStatus::Cancelled) issue(validation, "智能体返回结果不符合请求契约");
            if (!validation.ok()) return Result<PlanPreview>::failure({ErrorCode::ValidationFailed, "生成方案未通过复核", validation, "planning/generated"});
            if (cancellation.isCancellationRequested()) return Result<PlanPreview>::success(cancelled());
            auto stored = repository_.storeDraft(plan);
            if (!stored.hasValue()) return Result<PlanPreview>::failure(stored.error());
            if (cancellation.isCancellationRequested()) {
                auto rejected = repository_.rejectDraft(stored.value());
                if (!rejected.hasValue()) return Result<PlanPreview>::failure(rejected.error());
                return Result<PlanPreview>::success(cancelled());
            }
            preview.planId = stored.value(); plan.planId = stored.value();
            auto latest = repository_.loadContext();
            if (!latest.hasValue()) return Result<PlanPreview>::failure(latest.error());
            preview.stale = latest.value().revision != plan.baseContext.revision;
        } else if (preview.result.resultStatus != PlanStatus::InvalidInput) {
            return Result<PlanPreview>::failure(error(ErrorCode::InternalError, "智能体未返回候选方案"));
        }
        return Result<PlanPreview>::success(std::move(preview));
    } catch (const std::exception& e) {
        return Result<PlanPreview>::failure(error(ErrorCode::InternalError, e.what()));
    }
}
Result<PlanPreview> PlanningService::loadPreview(PlanId id) const {
    try {
        auto stored = repository_.loadPlan(id);
        if (!stored.hasValue()) return Result<PlanPreview>::failure(stored.error());
        auto current = repository_.loadContext();
        if (!current.hasValue()) return Result<PlanPreview>::failure(current.error());
        PlanPreview preview;
        preview.planId = id; preview.lifecycle = stored.value().lifecycle; preview.receipt = stored.value().receipt;
        preview.stale = preview.lifecycle == PlanLifecycle::Stale ||
            (preview.lifecycle == PlanLifecycle::Draft && current.value().revision != stored.value().plan.baseContext.revision);
        preview.result.resultStatus = stored.value().plan.resultStatus;
        preview.result.terminationReason = stored.value().plan.terminationReason;
        preview.result.statistics = stored.value().plan.statistics;
        preview.result.plan = std::move(stored.value().plan);
        return Result<PlanPreview>::success(std::move(preview));
    } catch (const std::exception& e) { return Result<PlanPreview>::failure(error(ErrorCode::InternalError, e.what())); }
}
Result<CommitReceipt> PlanningService::confirm(PlanId id, Revision baseRevision) {
    try {
        return repository_.commitPlan(id, baseRevision, [this](const ScheduleContext& current, const SchedulePlan& plan) {
            return validate(checker_, current, plan);
        });
    } catch (const std::exception& e) { return Result<CommitReceipt>::failure(error(ErrorCode::InternalError, e.what())); }
}
Result<Unit> PlanningService::reject(PlanId id) {
    try { return repository_.rejectDraft(id); }
    catch (const std::exception& e) { return Result<Unit>::failure(error(ErrorCode::InternalError, e.what())); }
}
} // namespace smartschedule
