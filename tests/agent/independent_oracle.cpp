#include "tests/agent/independent_oracle.h"

#include <algorithm>
#include <map>
#include <set>
#include <sstream>
#include <tuple>

namespace smartschedule::test {
namespace {

const Course* findCourse(const ScheduleContext& ctx, EntityId id) {
    for (const auto& c : ctx.courses) if (c.id() == id) return &c;
    return nullptr;
}
const Teacher* findTeacher(const ScheduleContext& ctx, EntityId id) {
    for (const auto& t : ctx.teachers) if (t.id() == id) return &t;
    return nullptr;
}
const StudentGroup* findGroup(const ScheduleContext& ctx, EntityId id) {
    for (const auto& g : ctx.groups) if (g.id() == id) return &g;
    return nullptr;
}
const Classroom* findRoom(const ScheduleContext& ctx, EntityId id) {
    for (const auto& r : ctx.classrooms) if (r.id() == id) return &r;
    return nullptr;
}

std::vector<int> expandWeeks(const WeekPattern& pattern, int totalWeeks) {
    std::vector<int> out;
    for (int w = 1; w <= totalWeeks; ++w) {
        if (pattern.activeOn(w)) out.push_back(w);
    }
    return out;
}

}  // namespace

OracleCheckResult verifyPlanIndependently(const ScheduleContext& context,
                                          const std::vector<EntityId>& targetCourseIds,
                                          const std::vector<ProposedEntry>& additions,
                                          bool requireComplete) {
    if (!context.semester.has_value()) {
        return {false, "Context missing semester settings"};
    }
    const SemesterSettings& sem = *context.semester;
    const int totalWeeks = sem.totalWeeks();
    const std::set<EntityId> targetSet(targetCourseIds.begin(), targetCourseIds.end());

    // 3D occupancy keys: (entityId, week, weekday, period).
    using OccKey = std::tuple<EntityId, int, int, int>;
    std::set<OccKey> teacherOcc;
    std::set<OccKey> groupOcc;
    std::set<OccKey> roomOcc;
    std::set<OccKey> courseOcc;
    std::map<EntityId, int> totalSessionsByCourse;

    auto checkAndInsertSession = [&](EntityId courseId, EntityId roomId, const TimeSlot& slot,
                                     const std::string& label) -> OracleCheckResult {
        const Course* course = findCourse(context, courseId);
        const Classroom* room = findRoom(context, roomId);
        if (!course || !room) {
            return {false, label + ": missing course or classroom"};
        }
        const Teacher* teacher = findTeacher(context, course->data().teacherId);
        const StudentGroup* group = findGroup(context, course->data().groupId);
        if (!teacher || !group) {
            return {false, label + ": missing teacher or student group"};
        }
        if (slot.duration() != course->data().sessionPeriods) {
            return {false, label + ": duration != course.sessionPeriods"};
        }
        if (!sem.permits(slot)) {
            return {false, label + ": slot outside semester allowedSlots"};
        }
        if (room->data().capacity < group->data().studentCount) {
            return {false, label + ": classroom capacity < group studentCount"};
        }
        if (room->data().roomType != course->data().requiredRoomType) {
            return {false, label + ": classroom roomType != requiredRoomType"};
        }
        if (course->data().weeks.weekTo() > totalWeeks) {
            return {false, label + ": course weekTo > totalWeeks"};
        }

        const std::vector<int> weeks = course->data().weeks.activeWeeks(totalWeeks);
        if (weeks.empty()) {
            return {false, label + ": empty active weeks"};
        }

        for (int w : weeks) {
            for (int p = slot.startPeriod(); p <= slot.endPeriod(); ++p) {
                for (const auto& u : teacher->data().unavailability) {
                    if (u.weeks.activeOn(w) && u.slot.weekday() == slot.weekday() &&
                        p >= u.slot.startPeriod() && p <= u.slot.endPeriod()) {
                        return {false, label + ": violates teacher unavailability"};
                    }
                }
                for (const auto& u : room->data().unavailability) {
                    if (u.weeks.activeOn(w) && u.slot.weekday() == slot.weekday() &&
                        p >= u.slot.startPeriod() && p <= u.slot.endPeriod()) {
                        return {false, label + ": violates classroom unavailability"};
                    }
                }

                if (!teacherOcc.emplace(teacher->id(), w, slot.weekday(), p).second) {
                    return {false, label + ": H03 teacher overlap"};
                }
                if (!groupOcc.emplace(group->id(), w, slot.weekday(), p).second) {
                    return {false, label + ": H04 student group overlap"};
                }
                if (!roomOcc.emplace(room->id(), w, slot.weekday(), p).second) {
                    return {false, label + ": H05 classroom overlap"};
                }
                if (!courseOcc.emplace(course->id(), w, slot.weekday(), p).second) {
                    return {false, label + ": H06 same-course overlap"};
                }
            }
        }
        ++totalSessionsByCourse[courseId];
        return {true, ""};
    };

    for (const auto& entry : context.currentEntries) {
        auto res = checkAndInsertSession(entry.data().courseId, entry.data().classroomId,
                                         entry.data().slot, "existingEntry");
        if (!res.ok) return res;
    }

    for (const auto& add : additions) {
        if (targetSet.count(add.courseId) == 0) {
            return {false, "addition references non-target course"};
        }
        auto res = checkAndInsertSession(add.courseId, add.classroomId, add.slot, "addition");
        if (!res.ok) return res;
    }

    for (EntityId id : targetCourseIds) {
        const Course* c = findCourse(context, id);
        if (!c) return {false, "missing target course"};
        const int count = totalSessionsByCourse[id];
        if (count > c->sessionsPerWeek()) {
            return {false, "H09: course sessions exceed sessionsPerWeek"};
        }
        if (requireComplete && count != c->sessionsPerWeek()) {
            return {false, "H09: complete plan did not fill all weekly periods"};
        }
    }

    return {true, ""};
}

ScoreBreakdown computeScoreIndependently(const ScheduleContext& context,
                                         const std::vector<EntityId>& targetCourseIds,
                                         const std::vector<ProposedEntry>& additions,
                                         const SchedulingPreferences& preferences) {
    ScoreBreakdown score;
    score.latePeriods.weight = preferences.latePeriods;
    score.dailyLoad.weight = preferences.dailyLoad;
    score.consecutiveTeaching.weight = preferences.consecutiveTeaching;
    score.groupGaps.weight = preferences.groupGaps;
    score.spareCapacity.weight = preferences.spareCapacity;

    if (!context.semester.has_value()) return score;
    const SemesterSettings& sem = *context.semester;
    const int totalWeeks = sem.totalWeeks();
    const int periodsPerDay = sem.periodsPerDay();

    std::map<EntityId, std::set<int>> groupEvalWeeks;
    std::map<EntityId, std::set<int>> teacherEvalWeeks;
    for (EntityId cid : targetCourseIds) {
        const Course* c = findCourse(context, cid);
        if (!c) continue;
        for (int w : expandWeeks(c->data().weeks, totalWeeks)) {
            groupEvalWeeks[c->data().groupId].insert(w);
            teacherEvalWeeks[c->data().teacherId].insert(w);
        }
    }

    struct RawSession {
        EntityId courseId;
        EntityId classroomId;
        TimeSlot slot;
    };
    std::vector<RawSession> all;
    all.reserve(context.currentEntries.size() + additions.size());
    for (const auto& e : context.currentEntries) {
        all.push_back({e.data().courseId, e.data().classroomId, e.data().slot});
    }
    for (const auto& a : additions) {
        all.push_back({a.courseId, a.classroomId, a.slot});
    }

    // Group-based metrics: latePeriods, dailyLoad, groupGaps.
    for (const auto& [groupId, weeks] : groupEvalWeeks) {
        for (int w : weeks) {
            for (int day = 1; day <= 7; ++day) {
                std::set<int> occupied;
                for (const auto& s : all) {
                    const Course* c = findCourse(context, s.courseId);
                    if (!c || c->data().groupId != groupId || s.slot.weekday() != day) continue;
                    if (!c->data().weeks.activeOn(w)) continue;
                    for (int p = s.slot.startPeriod(); p <= s.slot.endPeriod(); ++p) {
                        occupied.insert(p);
                    }
                }
                if (occupied.empty()) continue;

                for (int p : occupied) {
                    if (p >= 11 && p <= 14) {
                        ++score.latePeriods.raw;
                    }
                }
                if (static_cast<int>(occupied.size()) > 6) {
                    const std::int64_t excess = static_cast<std::int64_t>(occupied.size()) - 6;
                    score.dailyLoad.raw += excess * excess;
                }
                const int firstP = *occupied.begin();
                const int lastP = *occupied.rbegin();
                for (int p = firstP + 1; p < lastP; ++p) {
                    if (occupied.count(p) == 0 && sem.allowedSlots().count({day, p}) > 0) {
                        ++score.groupGaps.raw;
                    }
                }
            }
        }
    }

    // Teacher-based metric: consecutiveTeaching.
    for (const auto& [teacherId, weeks] : teacherEvalWeeks) {
        for (int w : weeks) {
            for (int day = 1; day <= 7; ++day) {
                std::set<int> occupied;
                for (const auto& s : all) {
                    const Course* c = findCourse(context, s.courseId);
                    if (!c || c->data().teacherId != teacherId || s.slot.weekday() != day) continue;
                    if (!c->data().weeks.activeOn(w)) continue;
                    for (int p = s.slot.startPeriod(); p <= s.slot.endPeriod(); ++p) {
                        occupied.insert(p);
                    }
                }
                int run = 0;
                for (int p = 1; p <= periodsPerDay; ++p) {
                    if (occupied.count(p) > 0) {
                        ++run;
                    } else {
                        if (run > 4) {
                            const std::int64_t excess = static_cast<std::int64_t>(run - 4);
                            score.consecutiveTeaching.raw += excess * excess;
                        }
                        run = 0;
                    }
                }
                if (run > 4) {
                    const std::int64_t excess = static_cast<std::int64_t>(run - 4);
                    score.consecutiveTeaching.raw += excess * excess;
                }
            }
        }
    }

    // Spare capacity across entries active in target group/teacher weeks.
    for (const auto& s : all) {
        const Course* c = findCourse(context, s.courseId);
        const Classroom* r = findRoom(context, s.classroomId);
        if (!c || !r) continue;
        const StudentGroup* g = findGroup(context, c->data().groupId);
        if (!g) continue;
        const auto& gWeeks = groupEvalWeeks[c->data().groupId];
        const auto& tWeeks = teacherEvalWeeks[c->data().teacherId];
        for (int w : expandWeeks(c->data().weeks, totalWeeks)) {
            if (gWeeks.count(w) > 0 || tWeeks.count(w) > 0) {
                const std::int64_t spare = std::max<std::int64_t>(
                    0, static_cast<std::int64_t>(r->data().capacity) -
                           static_cast<std::int64_t>(g->data().studentCount));
                score.spareCapacity.raw += spare * static_cast<std::int64_t>(s.slot.duration());
            }
        }
    }

    score.latePeriods.weighted = score.latePeriods.raw * score.latePeriods.weight;
    score.dailyLoad.weighted = score.dailyLoad.raw * score.dailyLoad.weight;
    score.consecutiveTeaching.weighted = score.consecutiveTeaching.raw * score.consecutiveTeaching.weight;
    score.groupGaps.weighted = score.groupGaps.raw * score.groupGaps.weight;
    score.spareCapacity.weighted = score.spareCapacity.raw * score.spareCapacity.weight;
    score.totalPenalty = score.latePeriods.weighted + score.dailyLoad.weighted +
                         score.consecutiveTeaching.weighted + score.groupGaps.weighted +
                         score.spareCapacity.weighted;
    return score;
}

ExhaustiveOptimum solveExhaustively(const ScheduleContext& context,
                                    const PlanningRequest& request) {
    ExhaustiveOptimum best;
    if (!context.semester.has_value()) return best;
    const SemesterSettings& sem = *context.semester;
    const int totalWeeks = sem.totalWeeks();

    // Build flat list of remaining sessions to place.
    std::map<EntityId, int> existingCount;
    for (const auto& e : context.currentEntries) {
        ++existingCount[e.data().courseId];
    }

    struct SessionSlot {
        EntityId courseId;
        int sessionPeriods;
        std::vector<ProposedEntry> options;
    };
    std::vector<SessionSlot> tasks;
    int totalTargetPeriods = 0;

    for (EntityId cid : request.targetCourseIds) {
        const Course* c = findCourse(context, cid);
        if (!c) continue;
        const int rem = c->sessionsPerWeek() - existingCount[cid];
        if (rem <= 0) continue;

        std::vector<ProposedEntry> opts;
        for (int day = 1; day <= 7; ++day) {
            for (int start = 1; start <= sem.periodsPerDay() - c->data().sessionPeriods + 1; ++start) {
                const TimeSlot slot(day, start, c->data().sessionPeriods);
                if (!sem.permits(slot)) continue;
                for (const auto& r : context.classrooms) {
                    ProposedEntry cand{0, cid, r.id(), slot};
                    if (verifyPlanIndependently(context, request.targetCourseIds, {cand}, false).ok) {
                        opts.push_back(cand);
                    }
                }
            }
        }
        for (int k = 0; k < rem; ++k) {
            tasks.push_back(SessionSlot{cid, c->data().sessionPeriods, opts});
            totalTargetPeriods += c->data().sessionPeriods;
        }
    }

    if (tasks.empty()) {
        best.hasComplete = true;
        best.bestCompletePenalty = computeScoreIndependently(
            context, request.targetCourseIds, {}, request.preferences).totalPenalty;
        return best;
    }

    std::vector<ProposedEntry> chosen;
    int placedPeriods = 0;

    auto recurse = [&](auto& self, std::size_t idx, std::size_t prevOptIdx, EntityId prevCourseId) -> void {
        if (idx == tasks.size()) {
            const auto check = verifyPlanIndependently(
                context, request.targetCourseIds, chosen, placedPeriods == totalTargetPeriods);
            if (!check.ok) return;
            const auto sc = computeScoreIndependently(
                context, request.targetCourseIds, chosen, request.preferences);
            if (placedPeriods == totalTargetPeriods) {
                if (!best.hasComplete || sc.totalPenalty < best.bestCompletePenalty) {
                    best.hasComplete = true;
                    best.bestCompletePenalty = sc.totalPenalty;
                    best.bestCompleteEntries = chosen;
                }
            } else if (placedPeriods > 0) {
                if (!best.hasPartial || placedPeriods > best.bestPartialPeriods ||
                    (placedPeriods == best.bestPartialPeriods && sc.totalPenalty < best.bestPartialPenalty)) {
                    best.hasPartial = true;
                    best.bestPartialPeriods = placedPeriods;
                    best.bestPartialPenalty = sc.totalPenalty;
                    best.bestPartialEntries = chosen;
                }
            }
            return;
        }

        const auto& task = tasks[idx];
        const std::size_t startOpt = (task.courseId == prevCourseId) ? (prevOptIdx + 1) : 0;

        // Option A: place one of valid options.
        for (std::size_t o = startOpt; o < task.options.size(); ++o) {
            ProposedEntry cand = task.options[o];
            cand.entryIndex = static_cast<std::int64_t>(chosen.size());
            chosen.push_back(cand);
            if (verifyPlanIndependently(context, request.targetCourseIds, chosen, false).ok) {
                placedPeriods += task.sessionPeriods;
                self(self, idx + 1, o, task.courseId);
                placedPeriods -= task.sessionPeriods;
            }
            chosen.pop_back();
        }

        // Option B: skip this session (only needed when exploring partial solutions).
        self(self, idx + 1, prevOptIdx, prevCourseId);
    };

    recurse(recurse, 0, 0, 0);
    (void)totalWeeks;
    return best;
}

}  // namespace smartschedule::test
