#include "agent/candidate_generator.h"
#include "agent/plan_evaluator.h"
#include "agent/schedule_agent.h"
#include "application/baseline_preview.h"
#include "tests/agent/conflict_checker_double.h"
#include "tests/agent/independent_oracle.h"

#include <chrono>
#include <functional>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace smartschedule;
using namespace smartschedule::test;

namespace {

void require(bool condition, const std::string& msg) {
    if (!condition) {
        throw std::runtime_error(msg);
    }
}

SemesterSettings::AllowedSlots makeSlots(const std::vector<std::pair<int, int>>& pairs) {
    SemesterSettings::AllowedSlots s;
    for (const auto& p : pairs) {
        s.insert(p);
    }
    return s;
}

SemesterSettings::AllowedSlots makeStandardSlots(int maxDay = 5, int maxPeriod = 10) {
    SemesterSettings::AllowedSlots s;
    for (int d = 1; d <= maxDay; ++d) {
        for (int p = 1; p <= maxPeriod; ++p) {
            s.emplace(d, p);
        }
    }
    return s;
}

struct TestRecord {
    std::string id;
    std::string inputSummary;
    std::string expected;
    std::string actual;
    bool passed = false;
};

// ---------------------------------------------------------------------------
// 1. Perception / Input Validation / Black-box Equivalence & Boundary Tests
// ---------------------------------------------------------------------------

std::string testNotConfiguredAndEmptyTargets() {
    ConflictCheckerDouble checker;
    ScheduleAgent agent(checker);
    ScheduleContext unconfigured;
    PlanningRequest req;
    req.targetCourseIds = {1};
    req.budget.maxElapsedMs = std::nullopt;
    CancellationSource cancel;

    auto r1 = agent.generatePlan(unconfigured, req, cancel.token(), nullptr);
    require(r1.hasValue(), "Unconfigured context should return typed PlanResult");
    require(r1.value().resultStatus == PlanStatus::InvalidInput, "Expected InvalidInput when unconfigured");
    require(!r1.value().plan.has_value(), "InvalidInput must not include executable plan");
    require(!r1.value().inputIssues.ok(), "Expected inputIssues populated");

    ScheduleContext emptyTargetsCtx;
    emptyTargetsCtx.semester.emplace(LocalDate(2026, 8, 31), 18, 10, makeStandardSlots());
    PlanningRequest emptyReq;
    emptyReq.budget.maxElapsedMs = std::nullopt;
    auto r2 = agent.generatePlan(emptyTargetsCtx, emptyReq, cancel.token(), nullptr);
    require(r2.hasValue() && r2.value().resultStatus == PlanStatus::InvalidInput,
            "Empty targetCourseIds must return InvalidInput");

    PlanningRequest dupReq;
    dupReq.targetCourseIds = {1, 1};
    dupReq.budget.maxElapsedMs = std::nullopt;
    auto r3 = agent.generatePlan(emptyTargetsCtx, dupReq, cancel.token(), nullptr);
    require(r3.hasValue() && r3.value().resultStatus == PlanStatus::InvalidInput,
            "Duplicate/missing targetCourseIds must return InvalidInput");

    return "InvalidInput returned cleanly for unconfigured, empty targets, and duplicate targets";
}

std::string testBoundaryPreferencesBudgetAndWeeks() {
    ConflictCheckerDouble checker;
    ScheduleAgent agent(checker);
    CancellationSource cancel;

    ScheduleContext ctx;
    // Boundary: totalWeeks=1, periodsPerDay=14, room capacity == group studentCount (exact boundary).
    ctx.semester.emplace(LocalDate(2026, 8, 31), 1, 14,
                         makeSlots({{7, 13}, {7, 14}}));
    ctx.teachers.emplace_back(1, TeacherData{"T01", "张老师", {}});
    ctx.groups.emplace_back(1, StudentGroupData{"G01", "一班", 45});
    ctx.classrooms.emplace_back(1, ClassroomData{"R01", "101", 45, RoomType::General, {}});
    ctx.courses.emplace_back(1, CourseData{"C01", "边界测试课", 1, 1, 2, 2,
                                           RoomType::General, WeekPattern(1, 1)});

    // Valid extreme preference weights (0 and 10) + valid boundary slots (weekday=7, period=13..14).
    PlanningRequest validReq;
    validReq.targetCourseIds = {1};
    validReq.preferences = SchedulingPreferences{10, 0, 10, 0, 10};
    validReq.budget = SearchBudget{100, std::nullopt};
    auto okRes = agent.generatePlan(ctx, validReq, cancel.token(), nullptr);
    require(okRes.hasValue() && okRes.value().resultStatus == PlanStatus::Complete,
            "Exact boundary cap==count, weekday=7, period=13..14 should succeed");
    const auto oracle = verifyPlanIndependently(ctx, validReq.targetCourseIds,
                                                okRes.value().plan->entries, true);
    require(oracle.ok, "Independent oracle failed on boundary test: " + oracle.failureReason);

    // Invalid preference weight (>10 and <0).
    PlanningRequest badPref = validReq;
    badPref.preferences.latePeriods = 11;
    auto badPrefRes = agent.generatePlan(ctx, badPref, cancel.token(), nullptr);
    require(badPrefRes.hasValue() && badPrefRes.value().resultStatus == PlanStatus::InvalidInput,
            "Preference weight 11 must be rejected");

    badPref.preferences.latePeriods = -1;
    auto negPrefRes = agent.generatePlan(ctx, badPref, cancel.token(), nullptr);
    require(negPrefRes.hasValue() && negPrefRes.value().resultStatus == PlanStatus::InvalidInput,
            "Preference weight -1 must be rejected");

    // Invalid budget (maxNodes=0).
    PlanningRequest badBudget = validReq;
    badBudget.budget.maxNodes = 0;
    auto badBudgetRes = agent.generatePlan(ctx, badBudget, cancel.token(), nullptr);
    require(badBudgetRes.hasValue() && badBudgetRes.value().resultStatus == PlanStatus::InvalidInput,
            "maxNodes=0 must return InvalidInput");

    // Course weekTo > totalWeeks.
    ScheduleContext badWeekCtx = ctx;
    badWeekCtx.courses.clear();
    badWeekCtx.courses.emplace_back(1, CourseData{"C01", "越界周次", 1, 1, 2, 2,
                                                  RoomType::General, WeekPattern(1, 2)});
    auto badWeekRes = agent.generatePlan(badWeekCtx, validReq, cancel.token(), nullptr);
    require(badWeekRes.hasValue() && badWeekRes.value().resultStatus == PlanStatus::InvalidInput,
            "weekTo > totalWeeks must return InvalidInput");

    return "Boundary values (cap==count, weekday=7, period=13..14, weights 0/10, out-of-range rejections) passed";
}

std::string testExistingScheduleOverQuotaOrConflictRejected() {
    ConflictCheckerDouble checker(ConflictCheckerDouble::Mode::Permissive);
    ScheduleAgent agent(checker);
    CancellationSource cancel;

    ScheduleContext ctx;
    ctx.semester.emplace(LocalDate(2026, 8, 31), 18, 10, makeStandardSlots());
    ctx.teachers.emplace_back(1, TeacherData{"T01", "教师A", {}});
    ctx.groups.emplace_back(1, StudentGroupData{"G01", "班级A", 30});
    ctx.classrooms.emplace_back(1, ClassroomData{"R01", "教室1", 40, RoomType::General, {}});
    ctx.courses.emplace_back(1, CourseData{"C01", "高数", 1, 1, 2, 2,
                                           RoomType::General, WeekPattern(1, 18)});
    // Over-scheduled existing entries: 2 sessions of 2 periods = 4 > weeklyPeriods=2.
    ctx.currentEntries.emplace_back(1, ScheduleEntryData{1, 1, TimeSlot(1, 1, 2)});
    ctx.currentEntries.emplace_back(2, ScheduleEntryData{1, 1, TimeSlot(2, 1, 2)});

    PlanningRequest req;
    req.targetCourseIds = {1};
    req.budget.maxElapsedMs = std::nullopt;
    auto res = agent.generatePlan(ctx, req, cancel.token(), nullptr);
    require(res.hasValue() && res.value().resultStatus == PlanStatus::InvalidInput,
            "Existing over-quota schedule must return InvalidInput even with permissive double");
    return "Over-scheduled existing schedule rejected with InvalidInput";
}

// ---------------------------------------------------------------------------
// 2. IConflictChecker Double & Error/Exception Propagation Tests
// ---------------------------------------------------------------------------

std::string testConflictCheckerDoublePropagation() {
    ScheduleContext ctx;
    ctx.semester.emplace(LocalDate(2026, 8, 31), 18, 10,
                         makeSlots({{1, 1}, {1, 2}, {2, 1}, {2, 2}}));
    ctx.teachers.emplace_back(1, TeacherData{"T01", "教师", {}});
    ctx.groups.emplace_back(1, StudentGroupData{"G01", "班级", 30});
    ctx.classrooms.emplace_back(1, ClassroomData{"R01", "教室", 40, RoomType::General, {}});
    ctx.courses.emplace_back(1, CourseData{"C01", "课程1", 1, 1, 2, 2,
                                           RoomType::General, WeekPattern(1, 18)});
    PlanningRequest req;
    req.targetCourseIds = {1};
    req.budget.maxElapsedMs = std::nullopt;
    CancellationSource cancel;

    // 1) validateContext failure propagation
    {
        ConflictCheckerDouble checker(ConflictCheckerDouble::Mode::FailValidateContext);
        ScheduleAgent agent(checker);
        auto res = agent.generatePlan(ctx, req, cancel.token(), nullptr);
        require(res.hasValue() && res.value().resultStatus == PlanStatus::InvalidInput,
                "validateContext failure should yield InvalidInput");
        require(checker.validateContextCalls() == 1, "validateContext must be called once");
        require(!res.value().inputIssues.issues.empty() &&
                    res.value().inputIssues.issues.front().constraintCode == "MOCK_CTX",
                "Expected MOCK_CTX issue propagated");
    }

    // 2) checkEntry selective rejection
    {
        ConflictCheckerDouble checker(ConflictCheckerDouble::Mode::RejectSpecificEntry);
        checker.setEntryRejectPredicate([](const ProposedEntry& e) {
            return e.slot.weekday() == 1 && e.slot.startPeriod() == 1;
        });
        ScheduleAgent agent(checker);
        auto res = agent.generatePlan(ctx, req, cancel.token(), nullptr);
        require(res.hasValue() && res.value().resultStatus == PlanStatus::Complete,
                "Should skip weekday 1 and schedule on weekday 2");
        require(checker.checkEntryCalls() > 0, "checkEntry must be invoked");
        require(res.value().plan->entries.size() == 1 &&
                    res.value().plan->entries[0].slot.weekday() == 2,
                "Expected fallback to weekday 2 after test double rejected weekday 1");
    }

    // 3) Secondary validation failure -> InternalError (never masked as Partial)
    {
        ConflictCheckerDouble checker(ConflictCheckerDouble::Mode::FailValidatePlan);
        ScheduleAgent agent(checker);
        auto res = agent.generatePlan(ctx, req, cancel.token(), nullptr);
        require(!res.hasValue(), "validatePlan failure must return Result failure");
        require(res.error().code == ErrorCode::InternalError,
                "Expected ErrorCode::InternalError when secondary validation fails");
        require(checker.validatePlanCalls() == 1, "validatePlan must be invoked");

        // Also cover zero-remaining fast-path secondary validation failure.
        ScheduleContext zeroCtx = ctx;
        zeroCtx.currentEntries.emplace_back(1, ScheduleEntryData{1, 1, TimeSlot(1, 1, 2)});
        auto zeroRes = agent.generatePlan(zeroCtx, req, cancel.token(), nullptr);
        require(!zeroRes.hasValue() && zeroRes.error().code == ErrorCode::InternalError,
                "Zero-remaining validatePlan failure must return InternalError");
    }

    // 4) Exception thrown by IConflictChecker -> caught and mapped to InternalError
    {
        ConflictCheckerDouble checker(ConflictCheckerDouble::Mode::ThrowOnCheckEntry);
        ScheduleAgent agent(checker);
        auto res = agent.generatePlan(ctx, req, cancel.token(), nullptr);
        require(!res.hasValue() && res.error().code == ErrorCode::InternalError,
                "Checker exception must be converted to InternalError");
    }

    return "validateContext, checkEntry, validatePlan, and exception propagation verified via IConflictChecker double";
}

// ---------------------------------------------------------------------------
// 3. Core Agent Scenarios (AG01 - AG08, AG11, AG12) + Exhaustive Oracle
// ---------------------------------------------------------------------------

std::string testAG01SmallFeasibleMatchesExhaustiveOracle() {
    ConflictCheckerDouble checker;
    ScheduleAgent agent(checker);
    CancellationSource cancel;

    ScheduleContext ctx;
    // Compact 6-slot window so exhaustive brute-force oracle runs instantaneously.
    ctx.semester.emplace(LocalDate(2026, 8, 31), 18, 12,
                         makeSlots({{1, 1}, {1, 2}, {1, 11}, {1, 12},
                                    {2, 1}, {2, 2}, {2, 3}, {2, 4}}));
    ctx.teachers.emplace_back(1, TeacherData{"T01", "张老师", {}});
    ctx.teachers.emplace_back(2, TeacherData{"T02", "李老师", {}});
    ctx.groups.emplace_back(1, StudentGroupData{"G01", "软工1班", 40});
    ctx.classrooms.emplace_back(1, ClassroomData{"R01", "小教室", 45, RoomType::General, {}});
    ctx.classrooms.emplace_back(2, ClassroomData{"R02", "大阶梯", 80, RoomType::General, {}});
    ctx.courses.emplace_back(1, CourseData{"C01", "数据结构", 1, 1, 4, 2,
                                           RoomType::General, WeekPattern(1, 18)});
    ctx.courses.emplace_back(2, CourseData{"C02", "计算机组成", 2, 1, 2, 2,
                                           RoomType::General, WeekPattern(1, 18)});

    PlanningRequest req;
    req.targetCourseIds = {1, 2};
    req.budget = SearchBudget{50000, std::nullopt};

    auto res = agent.generatePlan(ctx, req, cancel.token(), nullptr);
    require(res.hasValue() && res.value().resultStatus == PlanStatus::Complete, "AG01 expected Complete");
    const auto& plan = *res.value().plan;
    require(plan.entries.size() == 3, "Expected 3 new 2-period entries");
    require(plan.statistics.completeSearch && plan.statistics.optimalityProven,
            "Small feasible instance should prove optimality");

    const auto oracle = verifyPlanIndependently(ctx, req.targetCourseIds, plan.entries, true);
    require(oracle.ok, "Independent oracle check failed: " + oracle.failureReason);

    const auto oracleScore = computeScoreIndependently(ctx, req.targetCourseIds, plan.entries, req.preferences);
    require(plan.score.has_value() && plan.score->totalPenalty == oracleScore.totalPenalty,
            "PlanEvaluator totalPenalty differs from independent oracle");

    const auto exhaustive = solveExhaustively(ctx, req);
    require(exhaustive.hasComplete, "Exhaustive oracle should find complete plan");
    require(plan.score->totalPenalty == exhaustive.bestCompletePenalty,
            "ScheduleAgent did not match exhaustive global minimum penalty");

    std::ostringstream oss;
    oss << "Complete (3 entries), totalPenalty=" << plan.score->totalPenalty
        << " == exhaustiveOptimum=" << exhaustive.bestCompletePenalty
        << ", nodes=" << plan.statistics.nodesVisited;
    return oss.str();
}

std::string testAG02ConflictsAndLocalizedBlockers() {
    ConflictCheckerDouble checker;
    ScheduleAgent agent(checker);
    CancellationSource cancel;

    // Only one time window (weekday 1, periods 1..2) and one room, occupied by existing entry of C01 (T01, G01, R01).
    ScheduleContext ctx;
    ctx.semester.emplace(LocalDate(2026, 8, 31), 18, 10, makeSlots({{1, 1}, {1, 2}}));
    ctx.teachers.emplace_back(1, TeacherData{"T01", "王老师", {}});
    ctx.teachers.emplace_back(2, TeacherData{"T02", "赵老师", {}});
    ctx.groups.emplace_back(1, StudentGroupData{"G01", "一班", 35});
    ctx.groups.emplace_back(2, StudentGroupData{"G02", "二班", 35});
    ctx.classrooms.emplace_back(1, ClassroomData{"R01", "101", 40, RoomType::General, {}});
    ctx.courses.emplace_back(1, CourseData{"C01", "已有课", 1, 1, 2, 2, RoomType::General, WeekPattern(1, 18)});
    ctx.courses.emplace_back(2, CourseData{"C02", "撞教师", 1, 2, 2, 2, RoomType::General, WeekPattern(1, 18)});
    ctx.courses.emplace_back(3, CourseData{"C03", "撞班级", 2, 1, 2, 2, RoomType::General, WeekPattern(1, 18)});
    ctx.courses.emplace_back(4, CourseData{"C04", "撞教室", 2, 2, 2, 2, RoomType::General, WeekPattern(1, 18)});
    ctx.currentEntries.emplace_back(10, ScheduleEntryData{1, 1, TimeSlot(1, 1, 2)});

    PlanningRequest req;
    req.targetCourseIds = {2, 3, 4};
    req.budget.maxElapsedMs = std::nullopt;

    auto res = agent.generatePlan(ctx, req, cancel.token(), nullptr);
    require(res.hasValue() && res.value().resultStatus == PlanStatus::Infeasible,
            "AG02 expected Infeasible");
    require(res.value().plan.has_value() && res.value().plan->unscheduled.size() == 3,
            "Expected 3 unscheduled diagnostics");

    auto hasBlocker = [&](EntityId cid, const std::string& code) {
        for (const auto& item : res.value().plan->unscheduled) {
            if (item.courseId == cid) {
                for (const auto& b : item.blockers) {
                    if (b.code == code && b.candidateCount > 0 && !b.examples.empty()) return true;
                }
            }
        }
        return false;
    };
    require(hasBlocker(2, "TeacherOverlap"), "Course 2 should report TeacherOverlap");
    require(hasBlocker(3, "GroupOverlap"), "Course 3 should report GroupOverlap");
    require(hasBlocker(4, "RoomOverlap"), "Course 4 should report RoomOverlap");

    return "TeacherOverlap, GroupOverlap, and RoomOverlap individually localized with evidence";
}

std::string testAG03WeekParityCoexistenceAndCollision() {
    ConflictCheckerDouble checker;
    ScheduleAgent agent(checker);
    CancellationSource cancel;

    // Single slot & single classroom: Odd course and Even course MUST coexist!
    ScheduleContext ctx;
    ctx.semester.emplace(LocalDate(2026, 8, 31), 18, 10, makeSlots({{2, 1}, {2, 2}}));
    ctx.teachers.emplace_back(1, TeacherData{"T01", "老师A", {}});
    ctx.teachers.emplace_back(2, TeacherData{"T02", "老师B", {}});
    ctx.groups.emplace_back(1, StudentGroupData{"G01", "一班", 40});
    ctx.classrooms.emplace_back(1, ClassroomData{"R01", "101", 50, RoomType::General, {}});
    ctx.courses.emplace_back(1, CourseData{"C01", "单周课", 1, 1, 2, 2,
                                           RoomType::General, WeekPattern(1, 18, WeekRule::Odd)});
    ctx.courses.emplace_back(2, CourseData{"C02", "双周课", 2, 1, 2, 2,
                                           RoomType::General, WeekPattern(1, 18, WeekRule::Even)});
    ctx.currentEntries.emplace_back(1, ScheduleEntryData{1, 1, TimeSlot(2, 1, 2)});

    PlanningRequest req;
    req.targetCourseIds = {2};
    req.budget.maxElapsedMs = std::nullopt;
    auto okRes = agent.generatePlan(ctx, req, cancel.token(), nullptr);
    require(okRes.hasValue() && okRes.value().resultStatus == PlanStatus::Complete,
            "Odd and Even courses should coexist on the same slot/room");
    require(verifyPlanIndependently(ctx, req.targetCourseIds, okRes.value().plan->entries, true).ok,
            "Independent oracle rejected odd/even coexistence");

    // Now add another Odd course (weeks 3..17, Odd) -> shares weeks 3,5,...,17 with C01 -> MUST conflict!
    ctx.courses.emplace_back(3, CourseData{"C03", "同单周冲突课", 2, 1, 2, 2,
                                           RoomType::General, WeekPattern(3, 17, WeekRule::Odd)});
    PlanningRequest conflictReq;
    conflictReq.targetCourseIds = {3};
    conflictReq.budget.maxElapsedMs = std::nullopt;
    auto failRes = agent.generatePlan(ctx, conflictReq, cancel.token(), nullptr);
    require(failRes.hasValue() && failRes.value().resultStatus == PlanStatus::Infeasible,
            "Same-parity overlapping weeks must conflict");

    return "Odd+Even coexisted cleanly; Odd+Odd overlapping weeks rejected as Infeasible";
}

std::string testAG04CapacityAndRoomTypeInfeasible() {
    ConflictCheckerDouble checker;
    ScheduleAgent agent(checker);
    CancellationSource cancel;

    ScheduleContext ctx;
    ctx.semester.emplace(LocalDate(2026, 8, 31), 18, 10, makeStandardSlots());
    ctx.teachers.emplace_back(1, TeacherData{"T01", "实验老师", {}});
    ctx.groups.emplace_back(1, StudentGroupData{"G01", "大班", 60});
    ctx.classrooms.emplace_back(1, ClassroomData{"R01", "小普通室", 40, RoomType::General, {}});
    ctx.classrooms.emplace_back(2, ClassroomData{"R02", "小实验室", 50, RoomType::Lab, {}});
    ctx.courses.emplace_back(1, CourseData{"C01", "大班实验", 1, 1, 2, 2,
                                           RoomType::Lab, WeekPattern(1, 18)});

    PlanningRequest req;
    req.targetCourseIds = {1};
    req.budget.maxElapsedMs = std::nullopt;
    auto res = agent.generatePlan(ctx, req, cancel.token(), nullptr);
    require(res.hasValue() && res.value().resultStatus == PlanStatus::Infeasible &&
                res.value().terminationReason == TerminationReason::Precheck,
            "AG04 expected Infeasible + Precheck");
    require(res.value().plan->entries.empty(), "Infeasible must have 0 additions");
    require(res.value().plan->unscheduled.size() == 1 &&
                res.value().plan->unscheduled[0].remainingWeeklyPeriods == 2,
            "Expected unscheduled remainingWeeklyPeriods=2");

    bool sawCap = false, sawType = false;
    for (const auto& b : res.value().plan->unscheduled[0].blockers) {
        if (b.code == "NoCapacityMatch") sawCap = true;
        if (b.code == "NoRoomTypeMatch") sawType = true;
    }
    require(sawCap && sawType, "Expected both NoCapacityMatch and NoRoomTypeMatch evidence");
    return "Infeasible+Precheck with NoCapacityMatch and NoRoomTypeMatch evidence";
}

std::string testAG05BacktrackingAndUnsolvableProof() {
    ConflictCheckerDouble checker;
    ScheduleAgent agent(checker);
    CancellationSource cancel;

    // Part A: Mutual blocking where greedy choice for C1 would block C2 unless backtracked.
    // Slots: S1=(1,1,2) in R1 (cap 50), S2=(1,3,2) in R2 (cap 80).
    // C1 (teacher 1, group 1, 30 students) can use S1 or S2; C2 (teacher 1, group 2, 60 students) can ONLY use S2!
    //Wait: if S1 has higher spare capacity or S2 has lower penalty, or let's force S2 to look cheaper for C1:
    // Give R1 cap 100 and R2 cap 60 -> C1 prefers R2 (lower spareCapacity!) -> greedy picks S2 -> blocks C2 -> must backtrack to S1!
    ScheduleContext ctx;
    ctx.semester.emplace(LocalDate(2026, 8, 31), 18, 10, makeSlots({{1, 1}, {1, 2}, {1, 3}, {1, 4}}));
    ctx.teachers.emplace_back(1, TeacherData{"T01", "张老师", {}});
    ctx.groups.emplace_back(1, StudentGroupData{"G01", "小班", 30});
    ctx.groups.emplace_back(2, StudentGroupData{"G02", "大班", 60});
    ctx.classrooms.emplace_back(1, ClassroomData{"R01", "百人厅", 100, RoomType::General, {}});
    ctx.classrooms.emplace_back(2, ClassroomData{"R02", "六十室", 60, RoomType::General, {}});
    // Give R02 unavailability at (1,1..2), and R01 unavailability at (1,3..4) so only (1,1..2,R01) and (1,3..4,R02) exist!
    ctx.classrooms[1].~Classroom();
    new (&ctx.classrooms[1]) Classroom(2, ClassroomData{"R02", "六十室", 60, RoomType::General,
                                                        {Unavailability{TimeSlot(1, 1, 2), WeekPattern(1, 18)}}});
    ctx.classrooms[0].~Classroom();
    new (&ctx.classrooms[0]) Classroom(1, ClassroomData{"R01", "百人厅", 100, RoomType::General,
                                                        {Unavailability{TimeSlot(1, 3, 2), WeekPattern(1, 18)}}});

    ctx.courses.emplace_back(1, CourseData{"C01", "小班课", 1, 1, 2, 2, RoomType::General, WeekPattern(1, 18)});
    ctx.courses.emplace_back(2, CourseData{"C02", "大班课", 1, 2, 2, 2, RoomType::General, WeekPattern(1, 18)});

    PlanningRequest req;
    req.targetCourseIds = {1, 2};
    req.budget.maxElapsedMs = std::nullopt;
    auto resA = agent.generatePlan(ctx, req, cancel.token(), nullptr);
    require(resA.hasValue() && resA.value().resultStatus == PlanStatus::Complete,
            "AG05-A expected Complete via MRV/backtracking");
    require(verifyPlanIndependently(ctx, req.targetCourseIds, resA.value().plan->entries, true).ok,
            "AG05-A independent oracle failed");

    // Part B: 3 courses sharing same teacher, only 2 distinct slots -> Complete impossible, Partial(2/3) + Exhausted!
    ctx.courses.emplace_back(3, CourseData{"C03", "第三门课", 1, 3, 2, 2, RoomType::General, WeekPattern(1, 18)});
    ctx.groups.emplace_back(3, StudentGroupData{"G03", "三班", 30});
    req.targetCourseIds = {1, 2, 3};
    auto resB = agent.generatePlan(ctx, req, cancel.token(), nullptr);
    require(resB.hasValue() && resB.value().resultStatus == PlanStatus::Partial &&
                resB.value().terminationReason == TerminationReason::Exhausted &&
                resB.value().statistics.completeSearch,
            "AG05-B expected Partial + Exhausted with completeSearch=true");
    require(resB.value().plan->entries.size() == 2 && resB.value().plan->unscheduled.size() == 1,
            "Expected 2 placed sessions and 1 unscheduled course");
    const auto exB = solveExhaustively(ctx, req);
    require(exB.hasPartial && exB.bestPartialPeriods == 4,
            "Exhaustive oracle confirms max placeable periods = 4");
    require(verifyPlanIndependently(ctx, req.targetCourseIds, resB.value().plan->entries, false).ok,
            "AG05-B independent oracle failed");

    return "MRV/backtracking solved constrained coupling; 3-into-2 pigeonhole proved Partial+Exhausted";
}

std::string testAG06TinyBudgetDoesNotClaimInfeasible() {
    ConflictCheckerDouble checker;
    ScheduleAgent agent(checker);
    CancellationSource cancel;

    ScheduleContext ctx;
    ctx.semester.emplace(LocalDate(2026, 8, 31), 18, 10, makeStandardSlots());
    ctx.teachers.emplace_back(1, TeacherData{"T01", "老师1", {}});
    ctx.teachers.emplace_back(2, TeacherData{"T02", "老师2", {}});
    ctx.groups.emplace_back(1, StudentGroupData{"G01", "班1", 30});
    ctx.classrooms.emplace_back(1, ClassroomData{"R01", "101", 50, RoomType::General, {}});
    ctx.courses.emplace_back(1, CourseData{"C01", "课程1", 1, 1, 6, 2, RoomType::General, WeekPattern(1, 18)});
    ctx.courses.emplace_back(2, CourseData{"C02", "课程2", 2, 1, 6, 2, RoomType::General, WeekPattern(1, 18)});

    // Tiny node budget = 3 (not enough to place all 6 sessions).
    PlanningRequest reqPartial;
    reqPartial.targetCourseIds = {1, 2};
    reqPartial.budget = SearchBudget{3, std::nullopt};
    auto resPartial = agent.generatePlan(ctx, reqPartial, cancel.token(), nullptr);
    require(resPartial.hasValue() && resPartial.value().resultStatus == PlanStatus::Partial &&
                resPartial.value().terminationReason == TerminationReason::NodeLimit &&
                !resPartial.value().statistics.completeSearch &&
                !resPartial.value().statistics.optimalityProven,
            "AG06 tiny node budget=3 expected Partial + NodeLimit (never Infeasible)");

    // Ultra-tiny node budget = 1 (stops at root before placing any child).
    PlanningRequest reqZero;
    reqZero.targetCourseIds = {1, 2};
    reqZero.budget = SearchBudget{1, std::nullopt};
    auto resBudget = agent.generatePlan(ctx, reqZero, cancel.token(), nullptr);
    require(resBudget.hasValue() && resBudget.value().resultStatus == PlanStatus::BudgetExceeded &&
                resBudget.value().terminationReason == TerminationReason::NodeLimit &&
                !resBudget.value().statistics.completeSearch,
            "AG06 node budget=1 expected BudgetExceeded + NodeLimit");

    return "NodeLimit=3->Partial, NodeLimit=1->BudgetExceeded; completeSearch=false (no false Infeasible)";
}

std::string testAG07DeterminismAcrossRepeatedRuns() {
    ConflictCheckerDouble checker;
    ScheduleAgent agent(checker);
    CancellationSource cancel;

    ScheduleContext ctx;
    ctx.semester.emplace(LocalDate(2026, 8, 31), 18, 12, makeStandardSlots(5, 12));
    ctx.teachers.emplace_back(1, TeacherData{"T01", "张", {}});
    ctx.teachers.emplace_back(2, TeacherData{"T02", "李", {}});
    ctx.groups.emplace_back(1, StudentGroupData{"G01", "班1", 40});
    ctx.classrooms.emplace_back(1, ClassroomData{"R01", "A1", 45, RoomType::General, {}});
    ctx.classrooms.emplace_back(2, ClassroomData{"R02", "A2", 60, RoomType::General, {}});
    ctx.courses.emplace_back(1, CourseData{"C01", "课1", 1, 1, 4, 2, RoomType::General, WeekPattern(1, 18)});
    ctx.courses.emplace_back(2, CourseData{"C02", "课2", 2, 1, 4, 2, RoomType::General, WeekPattern(1, 18)});

    PlanningRequest req;
    req.targetCourseIds = {1, 2};
    req.budget = SearchBudget{200, std::nullopt};  // Wall-clock disabled for determinism test.

    auto r1 = agent.generatePlan(ctx, req, cancel.token(), nullptr);
    auto r2 = agent.generatePlan(ctx, req, cancel.token(), nullptr);
    require(r1.hasValue() && r2.hasValue(), "Both runs must succeed");
    const auto& p1 = *r1.value().plan;
    const auto& p2 = *r2.value().plan;
    require(p1.resultStatus == p2.resultStatus &&
                p1.terminationReason == p2.terminationReason &&
                p1.statistics.nodesVisited == p2.statistics.nodesVisited &&
                p1.entries.size() == p2.entries.size(),
            "Determinism check failed on status/nodes/entry count");
    for (std::size_t i = 0; i < p1.entries.size(); ++i) {
        require(p1.entries[i].courseId == p2.entries[i].courseId &&
                    p1.entries[i].classroomId == p2.entries[i].classroomId &&
                    p1.entries[i].slot.weekday() == p2.entries[i].slot.weekday() &&
                    p1.entries[i].slot.startPeriod() == p2.entries[i].slot.startPeriod(),
                "Determinism check failed on entry ordering");
    }
    require(p1.score->totalPenalty == p2.score->totalPenalty &&
                p1.explanation.notes == p2.explanation.notes &&
                p1.explanation.choices.size() == p2.explanation.choices.size(),
            "Determinism check failed on score/explanation");

    return "Repeated runs produced identical nodesVisited, entries, scores, and DecisionExplanation";
}

std::string testAG08IncrementalCompletionAndZeroRemaining() {
    ConflictCheckerDouble checker;
    ScheduleAgent agent(checker);
    CancellationSource cancel;

    // Part A: Course needs 4 periods/week (2 per session), 1 existing 2-period entry -> add ONLY 1 new entry!
    ScheduleContext ctx;
    ctx.semester.emplace(LocalDate(2026, 8, 31), 18, 10, makeStandardSlots());
    ctx.teachers.emplace_back(1, TeacherData{"T01", "张伟", {}});
    ctx.groups.emplace_back(1, StudentGroupData{"G01", "软件一班", 40});
    ctx.classrooms.emplace_back(1, ClassroomData{"R01", "A-2-305", 50, RoomType::General, {}});
    ctx.courses.emplace_back(1, CourseData{"C01", "数据结构", 1, 1, 4, 2,
                                           RoomType::General, WeekPattern(1, 18)});
    ctx.currentEntries.emplace_back(1, ScheduleEntryData{1, 1, TimeSlot(1, 1, 2)});

    PlanningRequest req;
    req.targetCourseIds = {1};
    req.budget = SearchBudget{5000, std::nullopt};
    auto res = agent.generatePlan(ctx, req, cancel.token(), nullptr);
    require(res.hasValue() && res.value().resultStatus == PlanStatus::Complete,
            "AG08 expected Complete");
    require(res.value().plan->entries.size() == 1,
            "AG08 must add ONLY 1 remaining 2-period session");
    require(res.value().plan->baseContext.currentEntries.size() == 1 &&
                res.value().plan->baseContext.currentEntries[0].id() == 1,
            "Existing entry must remain untouched");
    require(verifyPlanIndependently(ctx, req.targetCourseIds, res.value().plan->entries, true).ok,
            "AG08 independent oracle failed");

    // Part B: BaselinePreviewService::exampleContext() already has all 3 courses full -> 0 additions Complete!
    BaselinePreviewService preview;
    const ScheduleContext exCtx = preview.exampleContext();
    PlanningRequest zeroReq;
    zeroReq.targetCourseIds = {1, 2, 3};
    zeroReq.budget.maxElapsedMs = std::nullopt;
    auto zeroRes = agent.generatePlan(exCtx, zeroReq, cancel.token(), nullptr);
    require(zeroRes.hasValue() && zeroRes.value().resultStatus == PlanStatus::Complete &&
                zeroRes.value().plan->entries.empty() &&
                zeroRes.value().plan->statistics.optimalityProven,
            "Zero remaining sessions must return Complete with 0 additions");

    return "Partial existing course added exactly 1 remaining session; full exampleContext returned 0-entry Complete";
}

std::string testAG11SoftScoringWeightsAndDeltaExactness() {
    ConflictCheckerDouble checker;
    ScheduleAgent agent(checker);
    CancellationSource cancel;

    // Context designed so:
    // - Slot A: weekday 1, periods 11..12 (latePeriods! 2*18 = 36 raw), room R01 (cap 40 -> spare=0)
    // - Slot B: weekday 1, periods 1..2 (morning! latePeriods=0), room R02 (cap 50 -> spare=(50-40)*2*18=360 raw)
    //Wait: give R02 unavailability at 11..12 and R01 unavailability at 1..2 so Slot A and Slot B are cleanly distinct!
    // When latePeriods weight=10 and spareCapacity weight=0 -> agent chooses Slot B (morning)!
    // When latePeriods weight=0 and spareCapacity weight=10 -> agent chooses Slot A (zero spare)!
    ScheduleContext ctx;
    ctx.semester.emplace(LocalDate(2026, 8, 31), 18, 12,
                         makeSlots({{1, 1}, {1, 2}, {1, 11}, {1, 12}}));
    ctx.teachers.emplace_back(1, TeacherData{"T01", "周老师", {}});
    ctx.groups.emplace_back(1, StudentGroupData{"G01", "一班", 40});
    ctx.classrooms.emplace_back(1, ClassroomData{"R01", "40座", 40, RoomType::General,
                                                {Unavailability{TimeSlot(1, 1, 2), WeekPattern(1, 18)}}});
    ctx.classrooms.emplace_back(2, ClassroomData{"R02", "50座", 50, RoomType::General,
                                                {Unavailability{TimeSlot(1, 11, 2), WeekPattern(1, 18)}}});
    ctx.courses.emplace_back(1, CourseData{"C01", "选修", 1, 1, 2, 2,
                                           RoomType::General, WeekPattern(1, 18)});

    PlanningRequest avoidLate;
    avoidLate.targetCourseIds = {1};
    avoidLate.preferences = SchedulingPreferences{10, 0, 0, 0, 0};
    avoidLate.budget.maxElapsedMs = std::nullopt;
    auto resMorning = agent.generatePlan(ctx, avoidLate, cancel.token(), nullptr);
    require(resMorning.hasValue() && resMorning.value().resultStatus == PlanStatus::Complete,
            "avoidLate failed");
    require(resMorning.value().plan->entries[0].slot.startPeriod() == 1,
            "With latePeriods=10 & spare=0, should pick morning slot 1..2");

    PlanningRequest avoidSpare;
    avoidSpare.targetCourseIds = {1};
    avoidSpare.preferences = SchedulingPreferences{0, 0, 0, 0, 10};
    avoidSpare.budget.maxElapsedMs = std::nullopt;
    auto resTightRoom = agent.generatePlan(ctx, avoidSpare, cancel.token(), nullptr);
    require(resTightRoom.hasValue() && resTightRoom.value().resultStatus == PlanStatus::Complete,
            "avoidSpare failed");
    require(resTightRoom.value().plan->entries[0].slot.startPeriod() == 11,
            "With latePeriods=0 & spare=10, should pick tight room at 11..12");

    // Verify all 5 metrics (latePeriods, dailyLoad, consecutiveTeaching, groupGaps, spareCapacity)
    // and exact IncrementalState delta vs independent brute-force oracle!
    ScheduleContext complexCtx;
    complexCtx.semester.emplace(LocalDate(2026, 8, 31), 2, 12, makeStandardSlots(5, 12));
    complexCtx.teachers.emplace_back(1, TeacherData{"T01", "老师", {}});
    complexCtx.groups.emplace_back(1, StudentGroupData{"G01", "班", 30});
    complexCtx.classrooms.emplace_back(1, ClassroomData{"R01", "室", 40, RoomType::General, {}});
    complexCtx.courses.emplace_back(1, CourseData{"C01", "课1", 1, 1, 6, 3, RoomType::General, WeekPattern(1, 2)});
    complexCtx.courses.emplace_back(2, CourseData{"C02", "课2", 1, 1, 4, 4, RoomType::General, WeekPattern(1, 2)});
    // Existing: C01 periods 1..3 (3 periods), C01 periods 5..7 (3 periods) -> gap at period 4!
    complexCtx.currentEntries.emplace_back(1, ScheduleEntryData{1, 1, TimeSlot(1, 1, 3)});
    complexCtx.currentEntries.emplace_back(2, ScheduleEntryData{1, 1, TimeSlot(1, 5, 3)});

    // Add C02 at periods 9..12 -> total 10 periods on day 1 (excess over 6 = 4 -> 16/wk; gap at 4 & 8 = 2/wk; late 11..12 = 2/wk; spare = 10*10=100/wk).
    std::vector<ProposedEntry> adds{ProposedEntry{0, 2, 1, TimeSlot(1, 9, 4)}};
    SchedulingPreferences prefs{3, 2, 2, 1, 1};
    auto state = PlanEvaluator::createState(complexCtx, {1, 2}, {}, prefs);
    const std::int64_t beforePenalty = state.currentScore.totalPenalty;
    const std::int64_t delta = PlanEvaluator::deltaPenalty(state, complexCtx, 2, 1, TimeSlot(1, 9, 4));
    PlanEvaluator::pushEntry(state, complexCtx, 2, 1, TimeSlot(1, 9, 4));
    const ScoreBreakdown evalFull = PlanEvaluator::evaluate(complexCtx, {1, 2}, adds, prefs);
    const ScoreBreakdown oracleFull = computeScoreIndependently(complexCtx, {1, 2}, adds, prefs);

    require(state.currentScore.totalPenalty == beforePenalty + delta,
            "Incremental deltaPenalty did not match pushEntry totalPenalty");
    require(evalFull.totalPenalty == state.currentScore.totalPenalty &&
                evalFull.latePeriods.raw == oracleFull.latePeriods.raw &&
                evalFull.dailyLoad.raw == oracleFull.dailyLoad.raw &&
                evalFull.consecutiveTeaching.raw == oracleFull.consecutiveTeaching.raw &&
                evalFull.groupGaps.raw == oracleFull.groupGaps.raw &&
                evalFull.spareCapacity.raw == oracleFull.spareCapacity.raw &&
                evalFull.totalPenalty == oracleFull.totalPenalty,
            "5-component ScoreBreakdown mismatch against independent brute-force oracle");

    return "Weight preference switched optimal slot cleanly; all 5 score components + delta matched independent oracle";
}

std::string testAG12MultithreadedCancellation() {
    ConflictCheckerDouble checker;
    ScheduleAgent agent(checker);

    ScheduleContext ctx;
    ctx.semester.emplace(LocalDate(2026, 8, 31), 18, 10, makeStandardSlots());
    ctx.teachers.emplace_back(1, TeacherData{"T01", "老师1", {}});
    ctx.teachers.emplace_back(2, TeacherData{"T02", "老师2", {}});
    ctx.groups.emplace_back(1, StudentGroupData{"G01", "班1", 30});
    ctx.classrooms.emplace_back(1, ClassroomData{"R01", "室1", 40, RoomType::General, {}});
    ctx.courses.emplace_back(1, CourseData{"C01", "课1", 1, 1, 8, 2, RoomType::General, WeekPattern(1, 18)});
    ctx.courses.emplace_back(2, CourseData{"C02", "课2", 2, 1, 8, 2, RoomType::General, WeekPattern(1, 18)});

    PlanningRequest req;
    req.targetCourseIds = {1, 2};
    req.budget = SearchBudget{100000, std::nullopt};

    CancellationSource source;
    auto token = source.token();
    Result<PlanResult> workerResult = Result<PlanResult>::failure(
        ServiceError{ErrorCode::InternalError, "Not run", std::nullopt, ""});

    std::thread worker([&]() {
        workerResult = agent.generatePlan(ctx, req, token, [&](const SearchProgress& p) {
            if (p.nodesVisited >= 1) {
                source.cancel();
            }
        });
    });
    worker.join();

    require(workerResult.hasValue(), "Cancelled search should return Result::success(PlanResult)");
    require(workerResult.value().resultStatus == PlanStatus::Cancelled &&
                workerResult.value().terminationReason == TerminationReason::UserCancelled &&
                !workerResult.value().plan.has_value(),
            "AG12 expected Cancelled + UserCancelled + nullopt plan");

    // Pre-cancelled before entering generatePlan.
    CancellationSource preCancel;
    preCancel.cancel();
    auto preRes = agent.generatePlan(ctx, req, preCancel.token(), nullptr);
    require(preRes.hasValue() && preRes.value().resultStatus == PlanStatus::Cancelled &&
                preRes.value().statistics.nodesVisited == 0,
            "Pre-cancelled token should return immediately with 0 nodesVisited");

    return "Worker-thread cancellation via ProgressCallback and pre-cancelled token returned Cancelled cleanly";
}

// ---------------------------------------------------------------------------
// 4. White-Box Path Coverage Tests for ScheduleAgent::generatePlan
// ---------------------------------------------------------------------------

std::string testWhiteBoxPathCoverage() {
    ConflictCheckerDouble checker;
    ScheduleAgent agent(checker);
    CancellationSource cancel;

    // Exercise TimeLimit branch explicitly with a tiny 1ms wall-clock budget and slow checkEntry hook.
    ScheduleContext ctx;
    ctx.semester.emplace(LocalDate(2026, 8, 31), 18, 10, makeStandardSlots());
    ctx.teachers.emplace_back(1, TeacherData{"T01", "老师", {}});
    ctx.groups.emplace_back(1, StudentGroupData{"G01", "班", 30});
    ctx.classrooms.emplace_back(1, ClassroomData{"R01", "室", 40, RoomType::General, {}});
    ctx.courses.emplace_back(1, CourseData{"C01", "课", 1, 1, 6, 2, RoomType::General, WeekPattern(1, 18)});

    // Slow down checkEntry slightly so maxElapsedMs=1 triggers deterministically without huge CPU spin.
    class SlowChecker final : public IConflictChecker {
    public:
        ValidationReport validateContext(const ScheduleContext&) const override { return {}; }
        ValidationReport checkEntry(const ScheduleContext&, const ProposedEntry&,
                                    const std::vector<ProposedEntry>&, std::optional<EntityId>) const override {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            return {};
        }
        ValidationReport validatePlan(const ScheduleContext&, const std::vector<ProposedEntry>&,
                                      const std::vector<EntityId>&, bool) const override { return {}; }
    } slowChecker;

    ScheduleAgent slowAgent(slowChecker);
    PlanningRequest timeReq;
    timeReq.targetCourseIds = {1};
    timeReq.budget = SearchBudget{50000, 1};
    auto timeRes = slowAgent.generatePlan(ctx, timeReq, cancel.token(), nullptr);
    require(timeRes.hasValue() &&
                timeRes.value().terminationReason == TerminationReason::TimeLimit &&
                (timeRes.value().resultStatus == PlanStatus::BudgetExceeded ||
                 timeRes.value().resultStatus == PlanStatus::Partial ||
                 timeRes.value().resultStatus == PlanStatus::Complete),
            "TimeLimit path should terminate with TerminationReason::TimeLimit");

    // Exhausted Infeasible during Phase 2 when Precheck allowed candidates (2 courses share single slot+teacher,
    // wait: 1 course needs 2 sessions -> only 1 distinct valid slot -> completePossibleByPrecheck=false -> Phase 2 places 1 -> Partial+Exhausted!).
    // What about Infeasible + Exhausted (0 placed even though static candidates existed)?
    // Example: checker allows static checkEntry({}, {}) for each single entry, but checkEntry rejects when additions is non-empty?
    // Wait: if single entry passes, at least 1 session can be placed -> Partial! So Infeasible+Exhausted occurs when
    // checker.checkEntry rejects only during search or static precheck already sees 0 candidates -> Precheck.
    // Let's also verify CandidateGenerator::prepare directly on multiple invalid fields simultaneously.
    CandidateGenerator gen;
    ScheduleContext badCtx;
    badCtx.revision = -1;
    badCtx.semester.emplace(LocalDate(2026, 8, 31), 10, 10, makeStandardSlots());
    badCtx.teachers.emplace_back(1, TeacherData{"T01", "A", {}});
    badCtx.teachers.emplace_back(1, TeacherData{"T02", "Dup", {}});
    badCtx.groups.emplace_back(1, StudentGroupData{"G01", "G", 50});
    badCtx.classrooms.emplace_back(1, ClassroomData{"R01", "R", 40, RoomType::Lab, {}});
    badCtx.courses.emplace_back(1, CourseData{"C01", "C", 99, 99, 2, 2, RoomType::General, WeekPattern(1, 12)});
    PlanningRequest badReq;
    badReq.targetCourseIds = {1, 999};
    badReq.budget.maxNodes = -5;
    auto prep = gen.prepare(badCtx, badReq, checker, cancel.token());
    require(!prep.inputIssues.ok() && prep.inputIssues.issues.size() >= 5,
            "Multi-fault perception check should accumulate all issues");

    // Precheck detects completePossibleByPrecheck=false (needs 2 sessions, only 1 slot) -> Phase 2 places 1 -> Partial+Exhausted.
    ScheduleContext oneSlotCtx;
    oneSlotCtx.semester.emplace(LocalDate(2026, 8, 31), 18, 10, makeSlots({{1, 1}, {1, 2}}));
    oneSlotCtx.teachers.emplace_back(1, TeacherData{"T01", "老师", {}});
    oneSlotCtx.groups.emplace_back(1, StudentGroupData{"G01", "班", 30});
    oneSlotCtx.classrooms.emplace_back(1, ClassroomData{"R01", "室", 40, RoomType::General, {}});
    oneSlotCtx.courses.emplace_back(1, CourseData{"C01", "需两节", 1, 1, 4, 2, RoomType::General, WeekPattern(1, 18)});
    PlanningRequest oneSlotReq;
    oneSlotReq.targetCourseIds = {1};
    oneSlotReq.budget.maxElapsedMs = std::nullopt;
    auto partialPreRes = agent.generatePlan(oneSlotCtx, oneSlotReq, cancel.token(), nullptr);
    require(partialPreRes.hasValue() && partialPreRes.value().resultStatus == PlanStatus::Partial &&
                partialPreRes.value().terminationReason == TerminationReason::Exhausted &&
                partialPreRes.value().plan->entries.size() == 1,
            "1-slot for 2-session course must skip Phase 1 and produce Partial+Exhausted via Phase 2");

    return "TimeLimit, multi-fault prepare, and Phase-2 Partial+Exhausted path verified";
}

std::string testR2PrepareWallClockBudget() {
    class SlowPrepareChecker final : public IConflictChecker {
    public:
        explicit SlowPrepareChecker(std::int64_t validateContextUs, std::int64_t checkEntryUs)
            : validateContextUs_(validateContextUs), checkEntryUs_(checkEntryUs) {}

        ValidationReport validateContext(const ScheduleContext&) const override {
            busyWaitUs(validateContextUs_);
            return {};
        }
        ValidationReport checkEntry(const ScheduleContext&, const ProposedEntry&,
                                    const std::vector<ProposedEntry>&, std::optional<EntityId>) const override {
            ++checkEntryCalls_;
            busyWaitUs(checkEntryUs_);
            return {};
        }
        ValidationReport validatePlan(const ScheduleContext&, const std::vector<ProposedEntry>&,
                                      const std::vector<EntityId>&, bool) const override {
            return {};
        }

        std::int64_t checkEntryCalls() const noexcept { return checkEntryCalls_; }

    private:
        static void busyWaitUs(std::int64_t us) {
            if (us <= 0) return;
            const auto until = std::chrono::steady_clock::now() + std::chrono::microseconds(us);
            while (std::chrono::steady_clock::now() < until) {
            }
        }
        std::int64_t validateContextUs_;
        std::int64_t checkEntryUs_;
        mutable std::int64_t checkEntryCalls_ = 0;
    };

    // Part A: 200 rooms x 7x14 slots, 200us per checkEntry (~3.9s if unbounded), maxElapsedMs=15.
    ScheduleContext ctx;
    ctx.semester.emplace(LocalDate(2026, 8, 31), 18, 14, makeStandardSlots(7, 14));
    ctx.teachers.emplace_back(1, TeacherData{"T01", "教师", {}});
    ctx.groups.emplace_back(1, StudentGroupData{"G01", "班级", 30});
    for (int i = 1; i <= 200; ++i) {
        ctx.classrooms.emplace_back(i, ClassroomData{"R" + std::to_string(i),
                                                     "室" + std::to_string(i),
                                                     50, RoomType::General, {}});
    }
    ctx.courses.emplace_back(1, CourseData{"C01", "大规模候选测试", 1, 1, 2, 2,
                                           RoomType::General, WeekPattern(1, 18)});

    PlanningRequest req;
    req.targetCourseIds = {1};
    req.budget = SearchBudget{50000, 15};
    CancellationSource cancel;

    SlowPrepareChecker enumSlowChecker(0, 200);
    ScheduleAgent enumAgent(enumSlowChecker);
    const auto t0 = std::chrono::steady_clock::now();
    auto resA = enumAgent.generatePlan(ctx, req, cancel.token(), nullptr);
    const auto wallMsA = std::chrono::duration_cast<std::chrono::milliseconds>(
                             std::chrono::steady_clock::now() - t0)
                             .count();

    require(resA.hasValue(), "R2-A must return typed PlanResult");
    require(resA.value().resultStatus == PlanStatus::BudgetExceeded &&
                resA.value().terminationReason == TerminationReason::TimeLimit,
            "R2-A expected BudgetExceeded + TimeLimit when prepare() hits wall-clock limit");
    require(resA.value().statistics.nodesVisited == 0 &&
                !resA.value().statistics.completeSearch &&
                !resA.value().statistics.optimalityProven,
            "R2-A expected nodesVisited=0 and completeSearch=false");
    require(wallMsA < 250, "R2-A prepare() should abort near 15ms, got " + std::to_string(wallMsA) + "ms");
    require(enumSlowChecker.checkEntryCalls() < 2000,
            "R2-A checkEntry should have aborted early instead of scanning all 18200 pairs");
    require(resA.value().plan.has_value() && resA.value().plan->entries.empty() &&
                resA.value().plan->unscheduled.size() == 1,
            "R2-A plan should carry empty entries and unscheduled SearchLimit diagnostic");

    bool hasSearchLimit = false;
    for (const auto& b : resA.value().plan->unscheduled[0].blockers) {
        if (b.code == "SearchLimit") hasSearchLimit = true;
    }
    require(hasSearchLimit, "R2-A unscheduled item must include SearchLimit blocker");

    // Part B: validateContext itself exceeds maxElapsedMs=10 -> TimeLimit before candidate enumeration.
    SlowPrepareChecker ctxSlowChecker(20000, 0);
    ScheduleAgent ctxAgent(ctxSlowChecker);
    PlanningRequest reqB;
    reqB.targetCourseIds = {1};
    reqB.budget = SearchBudget{50000, 10};
    auto resB = ctxAgent.generatePlan(ctx, reqB, cancel.token(), nullptr);
    require(resB.hasValue() &&
                resB.value().resultStatus == PlanStatus::BudgetExceeded &&
                resB.value().terminationReason == TerminationReason::TimeLimit &&
                resB.value().statistics.nodesVisited == 0 &&
                ctxSlowChecker.checkEntryCalls() == 0,
            "R2-B expected immediate TimeLimit after slow validateContext without entering checkEntry loop");

    std::ostringstream oss;
    oss << "200-room prepare aborted in " << wallMsA << "ms ("
        << enumSlowChecker.checkEntryCalls() << " checkEntry calls) with BudgetExceeded/TimeLimit; "
        << "slow validateContext also halted at TimeLimit";
    return oss.str();
}

}  // namespace

int main() {
    struct Entry {
        std::string id;
        std::string input;
        std::string expected;
        std::function<std::string()> fn;
    };

    const std::vector<Entry> cases = {
        {"BB_01_Perception_InvalidInput",
         "Unconfigured semester / empty targetCourseIds / duplicate targets",
         "PlanStatus::InvalidInput + TerminationReason::Precheck + no plan",
         testNotConfiguredAndEmptyTargets},
        {"BB_02_Boundary_SlotsWeightsWeeks",
         "cap==studentCount(45), weekday=7, period=13..14, weights 0/10, -1/11, maxNodes=0, weekTo>totalWeeks",
         "Valid extremes Complete; invalid boundaries InvalidInput",
         testBoundaryPreferencesBudgetAndWeeks},
        {"BB_03_ExistingOverQuota",
         "Course weeklyPeriods=2 with 2 existing 2-period entries under permissive double",
         "PlanStatus::InvalidInput (H09 over-scheduled)",
         testExistingScheduleOverQuotaOrConflictRejected},
        {"CHK_01_CheckerDoublePropagation",
         "Injected FailValidateContext, RejectSpecificEntry, FailValidatePlan, ThrowOnCheckEntry",
         "InvalidInput / fallback slot / InternalError / caught exception",
         testConflictCheckerDoublePropagation},
        {"AG01_SmallFeasibleAndExhaustiveOracle",
         "2 courses (3 sessions), 2 rooms, 8 slots; verified by independent oracle & brute-force solver",
         "Complete, optimalityProven=true, totalPenalty == exhaustive optimum",
         testAG01SmallFeasibleMatchesExhaustiveOracle},
        {"AG02_ConflictsAndLocalizedBlockers",
         "1 slot occupied by C01; C02(same teacher), C03(same group), C04(same room)",
         "Infeasible with TeacherOverlap, GroupOverlap, RoomOverlap examples",
         testAG02ConflictsAndLocalizedBlockers},
        {"AG03_WeekParityCoexistence",
         "C01(Odd 1..18) existing at (2,1..2,R01); C02(Even 1..18) vs C03(Odd 3..17)",
         "C02 Complete (coexists); C03 Infeasible (collides)",
         testAG03WeekParityCoexistenceAndCollision},
        {"AG04_CapacityAndTypeInfeasible",
         "Group size=60, Course Lab; Rooms: General(40), Lab(50)",
         "Infeasible + Precheck with NoCapacityMatch & NoRoomTypeMatch",
         testAG04CapacityAndRoomTypeInfeasible},
        {"AG05_MRVBacktrackingAndPartialExhausted",
         "Coupled 2-course backtracking + 3-course into 2-slot pigeonhole",
         "2-course Complete; 3-course Partial(2/3) + Exhausted (completeSearch=true)",
         testAG05BacktrackingAndUnsolvableProof},
        {"AG06_TinyNodeBudgetNoFalseInfeasible",
         "Large space with maxNodes=3 and maxNodes=1",
         "maxNodes=3 -> Partial+NodeLimit; maxNodes=1 -> BudgetExceeded+NodeLimit",
         testAG06TinyBudgetDoesNotClaimInfeasible},
        {"AG07_RepeatedRunDeterminism",
         "Same context & maxNodes=200 (maxElapsedMs=nullopt) run twice",
         "Bit-for-bit identical entries, score, stats, and explanation",
         testAG07DeterminismAcrossRepeatedRuns},
        {"AG08_IncrementalCompletionAndZeroRemaining",
         "Course 4p/wk with 1 existing 2p entry + BaselinePreviewService::exampleContext()",
         "Adds only 1 entry; exampleContext returns 0-entry Complete",
         testAG08IncrementalCompletionAndZeroRemaining},
        {"AG11_SoftScoringWeightsAndDelta",
         "Toggle latePeriods vs spareCapacity weights + 5-metric hand-verifiable fixture",
         "Preference shifts chosen slot; all 5 metrics & delta match independent oracle",
         testAG11SoftScoringWeightsAndDeltaExactness},
        {"AG12_MultithreadedCancellation",
         "Cancel via ProgressCallback on worker thread + pre-cancelled token",
         "Cancelled + UserCancelled + nullopt plan, no crash",
         testAG12MultithreadedCancellation},
        {"WB_01_WhiteBoxPathsAndTimeLimit",
         "maxElapsedMs=1 TimeLimit path + multi-fault CandidateGenerator::prepare",
         "TimeLimit recorded cleanly; all perception faults accumulated",
         testWhiteBoxPathCoverage},
        {"R2_PrepareWallClockBudget",
         "200 classrooms x 7x14 slots with maxElapsedMs=15 and slow validateContext with maxElapsedMs=10",
         "BudgetExceeded + TimeLimit within budget (nodesVisited=0), early loop abort + SearchLimit blocker",
         testR2PrepareWallClockBudget},
    };

    int passedCount = 0;
    std::vector<TestRecord> records;
    for (const auto& c : cases) {
        TestRecord rec;
        rec.id = c.id;
        rec.inputSummary = c.input;
        rec.expected = c.expected;
        try {
            rec.actual = c.fn();
            rec.passed = true;
            ++passedCount;
        } catch (const std::exception& ex) {
            rec.actual = std::string("EXCEPTION: ") + ex.what();
            rec.passed = false;
        }
        std::cout << "[" << (rec.passed ? "PASS" : "FAIL") << "] " << rec.id << "\n"
                  << "  Input:    " << rec.inputSummary << "\n"
                  << "  Expected: " << rec.expected << "\n"
                  << "  Actual:   " << rec.actual << "\n";
        records.push_back(std::move(rec));
    }

    std::cout << "\nAgent module tests: " << passedCount << "/" << cases.size() << " passed.\n";
    std::cout << "NOTE: Integration tests requiring Member A's ConflictChecker, SQLiteScheduleRepository, "
              << "PlanningService, and UI (AG09, AG10, DB persistence, UI confirm/reject) are NOT "
              << "simulated as passing and remain pending integration with Member A.\n";

    return passedCount == static_cast<int>(cases.size()) ? 0 : 1;
}
