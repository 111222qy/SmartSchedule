#include "agent/schedule_agent.h"

#include "agent/candidate_generator.h"
#include "agent/plan_evaluator.h"

#include <algorithm>
#include <chrono>
#include <functional>
#include <map>
#include <sstream>
#include <tuple>
#include <vector>

namespace smartschedule {
namespace {

struct PlacedRecord {
    CandidateOption option;
    std::size_t targetIdx = 0;
    std::int64_t deltaPenalty = 0;
    std::vector<std::string> reasons;
    std::vector<ConstraintIssue> examinedAlternatives;
};

struct BestSnapshot {
    std::vector<PlacedRecord> records;
    ScoreBreakdown score;
    int placedPeriods = 0;
};

std::vector<int> weeksFromMask(std::uint64_t mask, int totalWeeks) {
    std::vector<int> weeks;
    for (int w = 1; w <= totalWeeks; ++w) {
        if ((mask & (1ULL << w)) != 0ULL) {
            weeks.push_back(w);
        }
    }
    return weeks;
}

std::string terminationToString(TerminationReason reason) {
    switch (reason) {
        case TerminationReason::Exhausted: return "Exhausted";
        case TerminationReason::NodeLimit: return "NodeLimit";
        case TerminationReason::TimeLimit: return "TimeLimit";
        case TerminationReason::UserCancelled: return "UserCancelled";
        case TerminationReason::Precheck: return "Precheck";
    }
    return "Unknown";
}

std::string statusToString(PlanStatus status) {
    switch (status) {
        case PlanStatus::Complete: return "Complete";
        case PlanStatus::Partial: return "Partial";
        case PlanStatus::Infeasible: return "Infeasible";
        case PlanStatus::BudgetExceeded: return "BudgetExceeded";
        case PlanStatus::Cancelled: return "Cancelled";
        case PlanStatus::InvalidInput: return "InvalidInput";
    }
    return "Unknown";
}

std::string roomTypeToString(RoomType type) {
    switch (type) {
        case RoomType::General: return "general";
        case RoomType::Lab: return "lab";
        case RoomType::Sports: return "sports";
    }
    return "unknown";
}

void addDynamicBlocker(std::map<std::string, BlockingReason>& map,
                       const std::string& code,
                       const ConstraintIssue& example) {
    auto& entry = map[code];
    if (entry.code.empty()) {
        entry.code = code;
    }
    ++entry.candidateCount;
    if (entry.examples.size() < CandidateGenerator::kMaxExamplesPerBlocker) {
        entry.examples.push_back(example);
    }
}

bool checkFastOverlapWithPlaced(const CandidateOption& cand,
                                const TargetCoursePrep& candTarget,
                                const std::vector<PlacedRecord>& placed,
                                const std::vector<TargetCoursePrep>& targets,
                                int totalWeeks,
                                std::string& outCode,
                                ConstraintIssue& outIssue) {
    for (std::size_t i = 0; i < placed.size(); ++i) {
        const auto& rec = placed[i];
        const TargetCoursePrep& otherTarget = targets[rec.targetIdx];
        const std::uint64_t commonMask = cand.weekMask & rec.option.weekMask;
        if (commonMask == 0ULL || !cand.slot.overlaps(rec.option.slot)) {
            continue;
        }
        const TimeSlot overlapSlot(
            cand.slot.weekday(),
            std::max(cand.slot.startPeriod(), rec.option.slot.startPeriod()),
            std::min(cand.slot.endPeriod(), rec.option.slot.endPeriod()) -
                std::max(cand.slot.startPeriod(), rec.option.slot.startPeriod()) + 1);
        auto weeks = weeksFromMask(commonMask, totalWeeks);

        if (candTarget.teacherId == otherTarget.teacherId) {
            outCode = "TeacherOverlap";
            outIssue = ConstraintIssue{"H03", "TeacherOverlap",
                                       "Conflicts on teacher with another placed candidate.",
                                       {cand.courseId, rec.option.courseId}, {},
                                       {candTarget.teacherId}, {static_cast<std::int64_t>(i)},
                                       std::move(weeks), overlapSlot};
            return true;
        }
        if (candTarget.groupId == otherTarget.groupId) {
            outCode = "GroupOverlap";
            outIssue = ConstraintIssue{"H04", "GroupOverlap",
                                       "Conflicts on student group with another placed candidate.",
                                       {cand.courseId, rec.option.courseId}, {},
                                       {candTarget.groupId}, {static_cast<std::int64_t>(i)},
                                       std::move(weeks), overlapSlot};
            return true;
        }
        if (cand.classroomId == rec.option.classroomId) {
            outCode = "RoomOverlap";
            outIssue = ConstraintIssue{"H05", "RoomOverlap",
                                       "Conflicts on classroom with another placed candidate.",
                                       {cand.courseId, rec.option.courseId}, {},
                                       {cand.classroomId}, {static_cast<std::int64_t>(i)},
                                       std::move(weeks), overlapSlot};
            return true;
        }
        if (cand.courseId == rec.option.courseId) {
            outCode = "CourseOverlap";
            outIssue = ConstraintIssue{"H06", "CourseOverlap",
                                       "Conflicts with another session of the same course.",
                                       {cand.courseId}, {}, {}, {static_cast<std::int64_t>(i)},
                                       std::move(weeks), overlapSlot};
            return true;
        }
    }
    return false;
}

int compareCanonicalRecords(const std::vector<PlacedRecord>& a,
                            const std::vector<PlacedRecord>& b) {
    auto makeKeys = [](const std::vector<PlacedRecord>& recs) {
        std::vector<std::tuple<EntityId, int, int, int, EntityId>> keys;
        keys.reserve(recs.size());
        for (const auto& r : recs) {
            keys.emplace_back(r.option.courseId,
                              r.option.slot.weekday(),
                              r.option.slot.startPeriod(),
                              r.option.slot.duration(),
                              r.option.classroomId);
        }
        std::sort(keys.begin(), keys.end());
        return keys;
    };
    const auto ka = makeKeys(a);
    const auto kb = makeKeys(b);
    if (ka < kb) return -1;
    if (kb < ka) return 1;
    return 0;
}

std::vector<ProposedEntry> toProposedEntries(const std::vector<PlacedRecord>& records) {
    std::vector<ProposedEntry> result;
    result.reserve(records.size());
    for (std::size_t i = 0; i < records.size(); ++i) {
        result.push_back(ProposedEntry{
            static_cast<std::int64_t>(i),
            records[i].option.courseId,
            records[i].option.classroomId,
            records[i].option.slot
        });
    }
    return result;
}

std::string formatScoreNotes(const ScoreBreakdown& score) {
    std::ostringstream out;
    out << "ScoreBreakdown totalPenalty=" << score.totalPenalty
        << " [latePeriods: raw=" << score.latePeriods.raw << "*w=" << score.latePeriods.weight
        << "=" << score.latePeriods.weighted
        << ", dailyLoad: raw=" << score.dailyLoad.raw << "*w=" << score.dailyLoad.weight
        << "=" << score.dailyLoad.weighted
        << ", consecutiveTeaching: raw=" << score.consecutiveTeaching.raw << "*w=" << score.consecutiveTeaching.weight
        << "=" << score.consecutiveTeaching.weighted
        << ", groupGaps: raw=" << score.groupGaps.raw << "*w=" << score.groupGaps.weight
        << "=" << score.groupGaps.weighted
        << ", spareCapacity: raw=" << score.spareCapacity.raw << "*w=" << score.spareCapacity.weight
        << "=" << score.spareCapacity.weighted << "].";
    return out.str();
}

}  // namespace

ScheduleAgent::ScheduleAgent(const IConflictChecker& checker) : checker_(checker) {}

Result<PlanResult> ScheduleAgent::generatePlan(const ScheduleContext& context,
                                               const PlanningRequest& request,
                                               const CancellationToken& cancellation,
                                               ProgressCallback progress) const {
    try {
        const auto startTime = std::chrono::steady_clock::now();
        const auto elapsedMsNow = [&startTime]() -> std::int64_t {
            return std::chrono::duration_cast<std::chrono::milliseconds>(
                       std::chrono::steady_clock::now() - startTime)
                .count();
        };
        std::optional<std::chrono::steady_clock::time_point> deadline;
        if (request.budget.maxElapsedMs.has_value() && *request.budget.maxElapsedMs > 0) {
            deadline = startTime + std::chrono::milliseconds(*request.budget.maxElapsedMs);
        }

        CandidateGenerator generator;
        PreparedProblem problem = generator.prepare(
            context, request, checker_, cancellation, deadline);

        if (problem.cancelled) {
            PlanResult cancelled;
            cancelled.resultStatus = PlanStatus::Cancelled;
            cancelled.terminationReason = TerminationReason::UserCancelled;
            cancelled.statistics = SearchStatistics{0, elapsedMsNow(), false, false};
            return Result<PlanResult>::success(std::move(cancelled));
        }

        if (!problem.inputIssues.ok()) {
            PlanResult invalid;
            invalid.resultStatus = PlanStatus::InvalidInput;
            invalid.terminationReason = TerminationReason::Precheck;
            invalid.inputIssues = std::move(problem.inputIssues);
            invalid.statistics = SearchStatistics{0, elapsedMsNow(), false, false};
            return Result<PlanResult>::success(std::move(invalid));
        }

        if (problem.timedOut) {
            const std::int64_t elapsed = elapsedMsNow();
            SchedulePlan plan;
            plan.baseContext = context;
            plan.request = request;
            plan.resultStatus = PlanStatus::BudgetExceeded;
            plan.terminationReason = TerminationReason::TimeLimit;
            plan.statistics = SearchStatistics{0, elapsed, false, false};
            plan.algorithmVersion = kAlgorithmVersion;
            plan.contractVersion = 1;

            std::map<EntityId, std::size_t> preparedById;
            for (std::size_t i = 0; i < problem.targets.size(); ++i) {
                preparedById[problem.targets[i].courseId] = i;
            }
            std::map<EntityId, int> existingSessions;
            for (const auto& entry : context.currentEntries) {
                ++existingSessions[entry.data().courseId];
            }
            int remainingTotalPeriods = 0;
            for (EntityId courseId : request.targetCourseIds) {
                int remainingPeriodsForCourse = 0;
                std::vector<BlockingReason> blockers;
                const auto pIt = preparedById.find(courseId);
                if (pIt != preparedById.end()) {
                    const auto& t = problem.targets[pIt->second];
                    remainingPeriodsForCourse = std::max(0, t.remainingSessions) * t.sessionPeriods;
                    blockers = t.staticBlockers;
                } else {
                    for (const auto& c : context.courses) {
                        if (c.id() == courseId) {
                            const int remSessions = std::max(0, c.sessionsPerWeek() - existingSessions[courseId]);
                            remainingPeriodsForCourse = remSessions * c.data().sessionPeriods;
                            break;
                        }
                    }
                }
                if (remainingPeriodsForCourse <= 0) continue;
                remainingTotalPeriods += remainingPeriodsForCourse;

                UnscheduledItem item;
                item.courseId = courseId;
                item.remainingWeeklyPeriods = remainingPeriodsForCourse;
                item.blockers = std::move(blockers);
                BlockingReason limitBlocker;
                limitBlocker.code = "SearchLimit";
                limitBlocker.candidateCount = 1;
                ConstraintIssue issue;
                issue.constraintCode = "BUDGET";
                issue.type = "SearchLimit";
                issue.message = "Candidate preparation reached maxElapsedMs wall-clock limit before completing enumeration.";
                issue.courseIds = {courseId};
                limitBlocker.examples.push_back(std::move(issue));
                item.blockers.push_back(std::move(limitBlocker));
                plan.unscheduled.push_back(std::move(item));
            }
            plan.explanation.notes.push_back(
                "Status=BudgetExceeded, Termination=TimeLimit, NodesVisited=0, CompleteSearch=false, OptimalityProven=false.");
            plan.explanation.notes.push_back(
                "Candidate preparation exceeded maxElapsedMs wall-clock budget; search did not complete and infeasibility is NOT proven.");

            if (progress) {
                progress(SearchProgress{0, 0, remainingTotalPeriods});
            }

            PlanResult timedOutResult;
            timedOutResult.resultStatus = PlanStatus::BudgetExceeded;
            timedOutResult.terminationReason = TerminationReason::TimeLimit;
            timedOutResult.statistics = plan.statistics;
            timedOutResult.plan = std::move(plan);
            return Result<PlanResult>::success(std::move(timedOutResult));
        }

        // Fast path: all target courses already satisfy their weekly periods.
        if (problem.totalRemainingSessions == 0) {
            ValidationReport verifyReport = checker_.validatePlan(context, {}, request.targetCourseIds, true);
            if (!verifyReport.ok()) {
                return Result<PlanResult>::failure(ServiceError{
                    ErrorCode::InternalError,
                    "ScheduleAgent secondary validation rejected zero-addition complete plan.",
                    std::move(verifyReport),
                    "agent_secondary_validation"});
            }

            if (progress) {
                progress(SearchProgress{0, 0, 0});
            }

            const ScoreBreakdown zeroScore = PlanEvaluator::evaluate(
                context, request.targetCourseIds, {}, request.preferences);
            const std::int64_t elapsed = elapsedMsNow();

            SchedulePlan plan;
            plan.baseContext = context;
            plan.request = request;
            plan.resultStatus = PlanStatus::Complete;
            plan.terminationReason = TerminationReason::Exhausted;
            plan.statistics = SearchStatistics{0, elapsed, true, true};
            plan.score = zeroScore;
            plan.algorithmVersion = kAlgorithmVersion;
            plan.contractVersion = 1;
            plan.explanation.notes.push_back(
                "All target courses already meet weeklyPeriods; 0 new sessions required and all existing entries preserved.");
            plan.explanation.notes.push_back("Verified hard constraints H01-H10 via IConflictChecker.");
            plan.explanation.notes.push_back(formatScoreNotes(zeroScore));

            PlanResult result;
            result.resultStatus = PlanStatus::Complete;
            result.terminationReason = TerminationReason::Exhausted;
            result.statistics = plan.statistics;
            result.plan = std::move(plan);
            return Result<PlanResult>::success(std::move(result));
        }

        // Static precheck for guaranteed impossibility.
        bool completePossibleByPrecheck = true;
        int maxPlaceableUpperBound = 0;
        for (const auto& t : problem.targets) {
            if (t.remainingSessions <= 0) continue;
            const int bound = static_cast<int>(
                std::min<std::size_t>(t.distinctValidSlotCount, static_cast<std::size_t>(t.remainingSessions)));
            maxPlaceableUpperBound += bound;
            if (t.distinctValidSlotCount < static_cast<std::size_t>(t.remainingSessions)) {
                completePossibleByPrecheck = false;
            }
        }

        if (maxPlaceableUpperBound == 0) {
            const std::int64_t elapsed = elapsedMsNow();
            SchedulePlan plan;
            plan.baseContext = context;
            plan.request = request;
            plan.resultStatus = PlanStatus::Infeasible;
            plan.terminationReason = TerminationReason::Precheck;
            plan.statistics = SearchStatistics{0, elapsed, true, false};
            plan.algorithmVersion = kAlgorithmVersion;
            plan.contractVersion = 1;

            for (const auto& t : problem.targets) {
                if (t.remainingSessions <= 0) continue;
                UnscheduledItem item;
                item.courseId = t.courseId;
                item.remainingWeeklyPeriods = t.remainingSessions * t.sessionPeriods;
                item.blockers = t.staticBlockers;
                plan.unscheduled.push_back(std::move(item));
            }
            plan.explanation.notes.push_back(
                "Precheck proved infeasibility: no target course with remaining sessions has any statically valid slot/classroom candidate.");
            plan.explanation.notes.push_back(
                "Preserved all " + std::to_string(context.currentEntries.size()) + " existing entries.");

            PlanResult result;
            result.resultStatus = PlanStatus::Infeasible;
            result.terminationReason = TerminationReason::Precheck;
            result.statistics = plan.statistics;
            result.plan = std::move(plan);
            return Result<PlanResult>::success(std::move(result));
        }

        // Prepare search state.
        const std::size_t numTargets = problem.targets.size();
        std::vector<int> remaining(numTargets, 0);
        std::vector<std::int64_t> lastStaticIdx(numTargets, -1);
        for (std::size_t i = 0; i < numTargets; ++i) {
            remaining[i] = std::max(0, problem.targets[i].remainingSessions);
        }

        std::vector<PlacedRecord> placed;
        placed.reserve(static_cast<std::size_t>(problem.totalRemainingSessions));
        std::vector<std::map<std::string, BlockingReason>> dynamicBlockers(numTargets);
        PlanEvaluator::IncrementalState evalState = PlanEvaluator::createState(
            context, request.targetCourseIds, {}, request.preferences);

        std::int64_t nodesVisited = 0;
        int placedSessions = 0;
        int placedPeriods = 0;
        bool stopped = false;
        TerminationReason stopReason = TerminationReason::Exhausted;
        std::optional<BestSnapshot> bestComplete;
        std::optional<BestSnapshot> bestPartial;

        auto checkBudgetAndCancel = [&]() -> bool {
            if (stopped) return false;
            if (cancellation.isCancellationRequested()) {
                stopped = true;
                stopReason = TerminationReason::UserCancelled;
                return false;
            }
            if (nodesVisited >= request.budget.maxNodes) {
                stopped = true;
                stopReason = TerminationReason::NodeLimit;
                return false;
            }
            if (deadline.has_value() && std::chrono::steady_clock::now() >= *deadline) {
                stopped = true;
                stopReason = TerminationReason::TimeLimit;
                return false;
            }
            return true;
        };

        auto emitProgress = [&](bool force) {
            if (!progress) return;
            if (force || nodesVisited == 1 || (nodesVisited % 64) == 0) {
                progress(SearchProgress{
                    nodesVisited,
                    placedPeriods,
                    std::max(0, problem.totalRemainingPeriods - placedPeriods)});
            }
        };

        auto maybeRecordBest = [&]() {
            if (placedSessions == problem.totalRemainingSessions) {
                if (!bestComplete.has_value() ||
                    evalState.currentScore.totalPenalty < bestComplete->score.totalPenalty ||
                    (evalState.currentScore.totalPenalty == bestComplete->score.totalPenalty &&
                     compareCanonicalRecords(placed, bestComplete->records) < 0)) {
                    bestComplete = BestSnapshot{placed, evalState.currentScore, placedPeriods};
                }
            } else if (placedSessions > 0) {
                if (!bestPartial.has_value() ||
                    placedPeriods > bestPartial->placedPeriods ||
                    (placedPeriods == bestPartial->placedPeriods &&
                     (evalState.currentScore.totalPenalty < bestPartial->score.totalPenalty ||
                      (evalState.currentScore.totalPenalty == bestPartial->score.totalPenalty &&
                       compareCanonicalRecords(placed, bestPartial->records) < 0)))) {
                    bestPartial = BestSnapshot{placed, evalState.currentScore, placedPeriods};
                }
            }
        };

        struct FeasibleCandidate {
            std::size_t optionIdx = 0;
            std::int64_t deltaPenalty = 0;
        };

        auto collectFeasibleForTarget = [&](std::size_t tIdx,
                                            std::vector<FeasibleCandidate>& outFeasible,
                                            std::vector<ConstraintIssue>& outRejectedExamples) {
            outFeasible.clear();
            const TargetCoursePrep& target = problem.targets[tIdx];
            const std::int64_t minStatic = lastStaticIdx[tIdx];
            std::vector<ProposedEntry> currentAdditions;
            currentAdditions.reserve(placed.size());
            for (std::size_t i = 0; i < placed.size(); ++i) {
                currentAdditions.push_back(ProposedEntry{
                    static_cast<std::int64_t>(i),
                    placed[i].option.courseId,
                    placed[i].option.classroomId,
                    placed[i].option.slot});
            }

            std::size_t checkedCount = 0;
            for (std::size_t cIdx = 0; cIdx < target.candidates.size(); ++cIdx) {
                const CandidateOption& opt = target.candidates[cIdx];
                if (static_cast<std::int64_t>(opt.staticIndex) <= minStatic) {
                    continue;
                }
                if ((deadline.has_value() || (++checkedCount % 16U) == 0U) && !checkBudgetAndCancel()) {
                    return;
                }

                std::string conflictCode;
                ConstraintIssue conflictIssue;
                if (checkFastOverlapWithPlaced(opt, target, placed, problem.targets,
                                               problem.totalWeeks, conflictCode, conflictIssue)) {
                    addDynamicBlocker(dynamicBlockers[tIdx], conflictCode, conflictIssue);
                    if (outRejectedExamples.size() < 5) {
                        outRejectedExamples.push_back(std::move(conflictIssue));
                    }
                    continue;
                }

                ProposedEntry proposed{
                    static_cast<std::int64_t>(placed.size()),
                    opt.courseId,
                    opt.classroomId,
                    opt.slot};
                ValidationReport report = checker_.checkEntry(context, proposed, currentAdditions, std::nullopt);
                if (!checkBudgetAndCancel()) {
                    return;
                }
                if (!report.ok()) {
                    for (const auto& issue : report.issues) {
                        const std::string code = issue.type.empty()
                            ? (issue.constraintCode.empty() ? "ConflictCheckerRejected" : issue.constraintCode)
                            : issue.type;
                        addDynamicBlocker(dynamicBlockers[tIdx], code, issue);
                        if (outRejectedExamples.size() < 5) {
                            outRejectedExamples.push_back(issue);
                        }
                    }
                    continue;
                }

                const std::int64_t delta = PlanEvaluator::deltaPenalty(
                    evalState, context, opt.courseId, opt.classroomId, opt.slot);
                outFeasible.push_back(FeasibleCandidate{cIdx, delta});
            }

            std::sort(outFeasible.begin(), outFeasible.end(),
                      [&](const FeasibleCandidate& a, const FeasibleCandidate& b) {
                          if (a.deltaPenalty != b.deltaPenalty) {
                              return a.deltaPenalty < b.deltaPenalty;
                          }
                          const auto& oa = target.candidates[a.optionIdx];
                          const auto& ob = target.candidates[b.optionIdx];
                          if (oa.slot.weekday() != ob.slot.weekday()) {
                              return oa.slot.weekday() < ob.slot.weekday();
                          }
                          if (oa.slot.startPeriod() != ob.slot.startPeriod()) {
                              return oa.slot.startPeriod() < ob.slot.startPeriod();
                          }
                          if (oa.classroomCode != ob.classroomCode) {
                              return oa.classroomCode < ob.classroomCode;
                          }
                          return oa.classroomId < ob.classroomId;
                      });
        };

        auto pushPlacement = [&](std::size_t tIdx,
                                 const CandidateOption& opt,
                                 std::int64_t deltaPenalty,
                                 std::size_t rankIdx,
                                 std::size_t totalFeasible,
                                 const std::vector<ConstraintIssue>& dynamicRejects) -> std::int64_t {
            const TargetCoursePrep& target = problem.targets[tIdx];
            const Classroom& room = context.classrooms[problem.classroomIndexById.at(opt.classroomId)];

            PlacedRecord record;
            record.option = opt;
            record.targetIdx = tIdx;
            record.deltaPenalty = deltaPenalty;

            std::ostringstream reason1;
            reason1 << "Selected course " << target.courseCode << " (" << target.courseName
                    << ") at weekday=" << opt.slot.weekday()
                    << ", periods=" << opt.slot.startPeriod() << ".." << opt.slot.endPeriod()
                    << " in room " << room.data().code << " (" << roomTypeToString(room.data().roomType)
                    << ", cap=" << room.data().capacity << " >= group=" << target.studentCount << ").";
            record.reasons.push_back(reason1.str());

            std::ostringstream reason2;
            reason2 << "Incremental soft penalty=" << deltaPenalty
                    << "; ranked #" << (rankIdx + 1) << " among " << totalFeasible
                    << " feasible candidates at this node; passed H01-H08.";
            record.reasons.push_back(reason2.str());

            for (const auto& issue : dynamicRejects) {
                if (record.examinedAlternatives.size() >= 5) break;
                record.examinedAlternatives.push_back(issue);
            }
            for (const auto& blocker : target.staticBlockers) {
                for (const auto& issue : blocker.examples) {
                    if (record.examinedAlternatives.size() >= 5) break;
                    record.examinedAlternatives.push_back(issue);
                }
                if (record.examinedAlternatives.size() >= 5) break;
            }

            const std::int64_t prevLast = lastStaticIdx[tIdx];
            lastStaticIdx[tIdx] = static_cast<std::int64_t>(opt.staticIndex);
            --remaining[tIdx];
            ++placedSessions;
            placedPeriods += target.sessionPeriods;
            PlanEvaluator::pushEntry(evalState, context, opt.courseId, opt.classroomId, opt.slot);
            placed.push_back(std::move(record));
            return prevLast;
        };

        auto popPlacement = [&](std::size_t tIdx, std::int64_t prevLast) {
            const PlacedRecord& back = placed.back();
            PlanEvaluator::popEntry(evalState, context, back.option.courseId,
                                    back.option.classroomId, back.option.slot);
            placed.pop_back();
            placedPeriods -= problem.targets[tIdx].sessionPeriods;
            --placedSessions;
            ++remaining[tIdx];
            lastStaticIdx[tIdx] = prevLast;
        };

        // Phase 1: Bounded MRV backtracking for Complete solutions.
        std::function<void()> searchComplete = [&]() {
            if (!checkBudgetAndCancel()) return;
            ++nodesVisited;
            emitProgress(false);

            if (placedSessions == problem.totalRemainingSessions) {
                maybeRecordBest();
                return;
            }
            maybeRecordBest();

            std::size_t chosenTarget = numTargets;
            std::vector<FeasibleCandidate> chosenFeasible;
            std::vector<ConstraintIssue> chosenRejects;

            for (std::size_t t = 0; t < numTargets; ++t) {
                if (remaining[t] <= 0) continue;
                std::vector<FeasibleCandidate> candList;
                std::vector<ConstraintIssue> rejectList;
                collectFeasibleForTarget(t, candList, rejectList);
                if (stopped) return;

                if (static_cast<int>(candList.size()) < remaining[t]) {
                    return;
                }
                if (chosenTarget == numTargets || candList.size() < chosenFeasible.size()) {
                    chosenTarget = t;
                    chosenFeasible = std::move(candList);
                    chosenRejects = std::move(rejectList);
                    if (chosenFeasible.size() == static_cast<std::size_t>(remaining[t])) {
                        // Tight MRV bound: cannot have fewer valid options without pruning.
                    }
                }
            }

            if (chosenTarget == numTargets) return;

            for (std::size_t rank = 0; rank < chosenFeasible.size(); ++rank) {
                if (stopped) return;
                const auto& fc = chosenFeasible[rank];
                const CandidateOption& opt = problem.targets[chosenTarget].candidates[fc.optionIdx];
                const std::int64_t prevLast = pushPlacement(
                    chosenTarget, opt, fc.deltaPenalty, rank, chosenFeasible.size(), chosenRejects);
                searchComplete();
                popPlacement(chosenTarget, prevLast);
            }
        };

        if (completePossibleByPrecheck) {
            searchComplete();
        }

        // Phase 2: Partial maximization search if no Complete solution was found and budget remains.
        if (!stopped && !bestComplete.has_value()) {
            std::vector<bool> skipped(numTargets, false);

            std::function<void()> searchPartial = [&]() {
                if (!checkBudgetAndCancel()) return;
                ++nodesVisited;
                emitProgress(false);

                maybeRecordBest();

                int remainingPossiblePeriods = 0;
                for (std::size_t t = 0; t < numTargets; ++t) {
                    if (!skipped[t] && remaining[t] > 0) {
                        remainingPossiblePeriods += remaining[t] * problem.targets[t].sessionPeriods;
                    }
                }
                if (bestPartial.has_value() &&
                    placedPeriods + remainingPossiblePeriods < bestPartial->placedPeriods) {
                    return;
                }

                std::size_t chosenTarget = numTargets;
                std::vector<FeasibleCandidate> chosenFeasible;
                std::vector<ConstraintIssue> chosenRejects;
                std::vector<std::size_t> autoSkipped;

                for (std::size_t t = 0; t < numTargets; ++t) {
                    if (skipped[t] || remaining[t] <= 0) continue;
                    std::vector<FeasibleCandidate> candList;
                    std::vector<ConstraintIssue> rejectList;
                    collectFeasibleForTarget(t, candList, rejectList);
                    if (stopped) {
                        for (std::size_t s : autoSkipped) skipped[s] = false;
                        return;
                    }
                    if (candList.empty()) {
                        skipped[t] = true;
                        autoSkipped.push_back(t);
                        remainingPossiblePeriods -= remaining[t] * problem.targets[t].sessionPeriods;
                        continue;
                    }
                    if (chosenTarget == numTargets || candList.size() < chosenFeasible.size()) {
                        chosenTarget = t;
                        chosenFeasible = std::move(candList);
                        chosenRejects = std::move(rejectList);
                    }
                }

                if (chosenTarget != numTargets &&
                    (!bestPartial.has_value() ||
                     placedPeriods + remainingPossiblePeriods >= bestPartial->placedPeriods)) {
                    for (std::size_t rank = 0; rank < chosenFeasible.size(); ++rank) {
                        if (stopped) break;
                        const auto& fc = chosenFeasible[rank];
                        const CandidateOption& opt = problem.targets[chosenTarget].candidates[fc.optionIdx];
                        const std::int64_t prevLast = pushPlacement(
                            chosenTarget, opt, fc.deltaPenalty, rank, chosenFeasible.size(), chosenRejects);
                        searchPartial();
                        popPlacement(chosenTarget, prevLast);
                    }

                    // Also explore leaving remaining sessions of chosenTarget unscheduled to maximize other courses.
                    if (!stopped) {
                        const int lostPeriods = remaining[chosenTarget] * problem.targets[chosenTarget].sessionPeriods;
                        if (!bestPartial.has_value() ||
                            placedPeriods + remainingPossiblePeriods - lostPeriods >= bestPartial->placedPeriods) {
                            skipped[chosenTarget] = true;
                            searchPartial();
                            skipped[chosenTarget] = false;
                        }
                    }
                }

                for (std::size_t s : autoSkipped) {
                    skipped[s] = false;
                }
            };

            searchPartial();
        }

        // Check cancellation right after search concludes.
        if (stopped && stopReason == TerminationReason::UserCancelled) {
            PlanResult cancelled;
            cancelled.resultStatus = PlanStatus::Cancelled;
            cancelled.terminationReason = TerminationReason::UserCancelled;
            cancelled.statistics = SearchStatistics{nodesVisited, elapsedMsNow(), false, false};
            return Result<PlanResult>::success(std::move(cancelled));
        }

        // Select final snapshot and status.
        PlanStatus finalStatus = PlanStatus::Infeasible;
        TerminationReason finalTermination = stopped ? stopReason : TerminationReason::Exhausted;
        SearchStatistics finalStats{nodesVisited, elapsedMsNow(), !stopped, false};
        std::vector<PlacedRecord> chosenRecords;

        if (bestComplete.has_value()) {
            finalStatus = PlanStatus::Complete;
            finalStats.optimalityProven = !stopped;
            chosenRecords = bestComplete->records;
        } else if (bestPartial.has_value() && !bestPartial->records.empty()) {
            finalStatus = PlanStatus::Partial;
            chosenRecords = bestPartial->records;
        } else if (stopped) {
            finalStatus = PlanStatus::BudgetExceeded;
        } else {
            finalStatus = PlanStatus::Infeasible;
        }

        // Sort chosen records canonically for clean, deterministic output & entryIndex assignment.
        std::sort(chosenRecords.begin(), chosenRecords.end(),
                  [&](const PlacedRecord& a, const PlacedRecord& b) {
                      const auto& ta = problem.targets[a.targetIdx];
                      const auto& tb = problem.targets[b.targetIdx];
                      if (ta.courseCode != tb.courseCode) return ta.courseCode < tb.courseCode;
                      if (ta.courseId != tb.courseId) return ta.courseId < tb.courseId;
                      if (a.option.slot.weekday() != b.option.slot.weekday()) {
                          return a.option.slot.weekday() < b.option.slot.weekday();
                      }
                      if (a.option.slot.startPeriod() != b.option.slot.startPeriod()) {
                          return a.option.slot.startPeriod() < b.option.slot.startPeriod();
                      }
                      if (a.option.classroomCode != b.option.classroomCode) {
                          return a.option.classroomCode < b.option.classroomCode;
                      }
                      return a.option.classroomId < b.option.classroomId;
                  });

        std::vector<ProposedEntry> finalEntries = toProposedEntries(chosenRecords);

        // Secondary verification via shared IConflictChecker.
        if (finalStatus == PlanStatus::Complete || finalStatus == PlanStatus::Partial) {
            ValidationReport verifyReport = checker_.validatePlan(
                context, finalEntries, request.targetCourseIds, finalStatus == PlanStatus::Complete);
            if (!verifyReport.ok()) {
                return Result<PlanResult>::failure(ServiceError{
                    ErrorCode::InternalError,
                    "ScheduleAgent internal error: generated plan failed secondary conflict verification.",
                    std::move(verifyReport),
                    "agent_secondary_validation"});
            }
        }

        // Build UnscheduledItem list.
        std::vector<int> placedCountByTarget(numTargets, 0);
        int finalPlacedPeriods = 0;
        for (const auto& rec : chosenRecords) {
            ++placedCountByTarget[rec.targetIdx];
            finalPlacedPeriods += problem.targets[rec.targetIdx].sessionPeriods;
        }

        std::vector<UnscheduledItem> unscheduledItems;
        for (std::size_t t = 0; t < numTargets; ++t) {
            const TargetCoursePrep& target = problem.targets[t];
            const int missingSessions = target.remainingSessions - placedCountByTarget[t];
            if (missingSessions <= 0) continue;

            UnscheduledItem item;
            item.courseId = target.courseId;
            item.remainingWeeklyPeriods = missingSessions * target.sessionPeriods;

            std::map<std::string, BlockingReason> merged;
            for (const auto& b : target.staticBlockers) {
                auto& dst = merged[b.code];
                if (dst.code.empty()) dst.code = b.code;
                dst.candidateCount += b.candidateCount;
                for (const auto& ex : b.examples) {
                    if (dst.examples.size() < CandidateGenerator::kMaxExamplesPerBlocker) {
                        dst.examples.push_back(ex);
                    }
                }
            }
            for (const auto& [code, b] : dynamicBlockers[t]) {
                auto& dst = merged[code];
                if (dst.code.empty()) dst.code = b.code;
                dst.candidateCount += b.candidateCount;
                for (const auto& ex : b.examples) {
                    if (dst.examples.size() < CandidateGenerator::kMaxExamplesPerBlocker) {
                        dst.examples.push_back(ex);
                    }
                }
            }
            if (stopped && (stopReason == TerminationReason::NodeLimit ||
                            stopReason == TerminationReason::TimeLimit)) {
                auto& limitBlocker = merged["SearchLimit"];
                limitBlocker.code = "SearchLimit";
                ++limitBlocker.candidateCount;
                ConstraintIssue issue;
                issue.constraintCode = "BUDGET";
                issue.type = "SearchLimit";
                issue.message = stopReason == TerminationReason::NodeLimit
                    ? "Search reached maxNodes budget before exhausting all combinations."
                    : "Search reached maxElapsedMs limit before exhausting all combinations.";
                issue.courseIds = {target.courseId};
                limitBlocker.examples.push_back(std::move(issue));
            }

            for (auto& [code, b] : merged) {
                item.blockers.push_back(std::move(b));
            }
            std::sort(item.blockers.begin(), item.blockers.end(),
                      [](const BlockingReason& a, const BlockingReason& b) {
                          if (a.candidateCount != b.candidateCount) {
                              return a.candidateCount > b.candidateCount;
                          }
                          return a.code < b.code;
                      });
            unscheduledItems.push_back(std::move(item));
        }

        // Build ScoreBreakdown & DecisionExplanation.
        std::optional<ScoreBreakdown> finalScore;
        if (finalStatus == PlanStatus::Complete || finalStatus == PlanStatus::Partial) {
            finalScore = PlanEvaluator::evaluate(
                context, request.targetCourseIds, finalEntries, request.preferences);
        }

        DecisionExplanation explanation;
        explanation.choices.reserve(chosenRecords.size());
        for (std::size_t i = 0; i < chosenRecords.size(); ++i) {
            ChoiceExplanation choice;
            choice.entryIndex = static_cast<std::int64_t>(i);
            choice.reasons = chosenRecords[i].reasons;
            choice.examinedAlternatives = chosenRecords[i].examinedAlternatives;
            explanation.choices.push_back(std::move(choice));
        }

        explanation.notes.push_back(
            "Status=" + statusToString(finalStatus) +
            ", Termination=" + terminationToString(finalTermination) +
            ", NodesVisited=" + std::to_string(finalStats.nodesVisited) +
            ", CompleteSearch=" + (finalStats.completeSearch ? "true" : "false") +
            ", OptimalityProven=" + (finalStats.optimalityProven ? "true" : "false") + ".");
        explanation.notes.push_back(
            "Preserved all " + std::to_string(context.currentEntries.size()) +
            " existing entries; placed " + std::to_string(finalEntries.size()) +
            " new sessions (" + std::to_string(finalPlacedPeriods) + "/" +
            std::to_string(problem.totalRemainingPeriods) + " remaining weekly periods).");
        explanation.notes.push_back(
            "Checked hard constraints H01-H10 (references, semester slots, teacher/group/room/course overlaps, capacity, room type, unavailability, weekly quota).");
        if (finalScore.has_value()) {
            explanation.notes.push_back(formatScoreNotes(*finalScore));
        }
        if (finalStatus == PlanStatus::Complete && !finalStats.optimalityProven) {
            explanation.notes.push_back(
                "Valid complete plan found, but search stopped on budget/time limit; global optimality is NOT proven.");
        } else if ((finalStatus == PlanStatus::Partial || finalStatus == PlanStatus::Infeasible) &&
                   finalStats.completeSearch) {
            explanation.notes.push_back(
                "Complete search space exhausted (or statically proven by precheck): no complete schedule exists within v1 constraints.");
        } else if (stopped) {
            explanation.notes.push_back(
                "Search stopped due to node/time budget before exploring the full space; infeasibility is NOT proven.");
        }

        emitProgress(true);

        SchedulePlan plan;
        plan.baseContext = context;
        plan.request = request;
        plan.entries = std::move(finalEntries);
        plan.resultStatus = finalStatus;
        plan.terminationReason = finalTermination;
        plan.statistics = finalStats;
        plan.score = std::move(finalScore);
        plan.unscheduled = std::move(unscheduledItems);
        plan.explanation = std::move(explanation);
        plan.algorithmVersion = kAlgorithmVersion;
        plan.contractVersion = 1;

        PlanResult result;
        result.resultStatus = finalStatus;
        result.terminationReason = finalTermination;
        result.statistics = finalStats;
        result.plan = std::move(plan);
        return Result<PlanResult>::success(std::move(result));
    } catch (const std::exception& ex) {
        return Result<PlanResult>::failure(ServiceError{
            ErrorCode::InternalError,
            std::string("ScheduleAgent failed with exception: ") + ex.what(),
            std::nullopt,
            "agent_unexpected_exception"});
    }
}

}  // namespace smartschedule
