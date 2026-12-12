#include "agent/plan_evaluator.h"
#include "agent/candidate_generator.h"

#include <algorithm>

namespace smartschedule {
namespace {

constexpr std::size_t kStride = 31U * 8U;

std::size_t maskSlot(std::size_t entityIdx, int week, int weekday) noexcept {
    return entityIdx * kStride + static_cast<std::size_t>(week) * 8U + static_cast<std::size_t>(weekday);
}

std::uint16_t slotToBitmask(const TimeSlot& slot) noexcept {
    std::uint16_t mask = 0;
    for (int p = slot.startPeriod(); p <= slot.endPeriod(); ++p) {
        mask |= static_cast<std::uint16_t>(1U << (p - 1));
    }
    return mask;
}

int popcount16(std::uint16_t mask) noexcept {
    int count = 0;
    while (mask != 0U) {
        mask = static_cast<std::uint16_t>(mask & static_cast<std::uint16_t>(mask - 1U));
        ++count;
    }
    return count;
}

std::int64_t computeGroupLate(std::uint16_t mask, int periodsPerDay) noexcept {
    const int maxP = std::min(14, periodsPerDay);
    std::int64_t count = 0;
    for (int p = 11; p <= maxP; ++p) {
        if ((mask & static_cast<std::uint16_t>(1U << (p - 1))) != 0U) {
            ++count;
        }
    }
    return count;
}

std::int64_t computeGroupDailyLoad(std::uint16_t mask) noexcept {
    const int occupied = popcount16(mask);
    if (occupied <= 6) return 0;
    const std::int64_t excess = static_cast<std::int64_t>(occupied - 6);
    return excess * excess;
}

std::int64_t computeGroupGaps(std::uint16_t mask, std::uint16_t allowedMask, int periodsPerDay) noexcept {
    if (mask == 0U) return 0;
    int firstP = 0;
    int lastP = 0;
    for (int p = 1; p <= periodsPerDay; ++p) {
        if ((mask & static_cast<std::uint16_t>(1U << (p - 1))) != 0U) {
            if (firstP == 0) firstP = p;
            lastP = p;
        }
    }
    if (firstP == 0 || lastP <= firstP + 1) return 0;
    std::int64_t gaps = 0;
    for (int p = firstP + 1; p < lastP; ++p) {
        const std::uint16_t bit = static_cast<std::uint16_t>(1U << (p - 1));
        if ((mask & bit) == 0U && (allowedMask & bit) != 0U) {
            ++gaps;
        }
    }
    return gaps;
}

std::int64_t computeTeacherConsecutive(std::uint16_t mask, int periodsPerDay) noexcept {
    std::int64_t penalty = 0;
    int run = 0;
    for (int p = 1; p <= periodsPerDay; ++p) {
        if ((mask & static_cast<std::uint16_t>(1U << (p - 1))) != 0U) {
            ++run;
        } else {
            if (run > 4) {
                const std::int64_t excess = static_cast<std::int64_t>(run - 4);
                penalty += excess * excess;
            }
            run = 0;
        }
    }
    if (run > 4) {
        const std::int64_t excess = static_cast<std::int64_t>(run - 4);
        penalty += excess * excess;
    }
    return penalty;
}

void recomputeTotals(ScoreBreakdown& score) noexcept {
    score.latePeriods.weighted = score.latePeriods.raw * score.latePeriods.weight;
    score.dailyLoad.weighted = score.dailyLoad.raw * score.dailyLoad.weight;
    score.consecutiveTeaching.weighted = score.consecutiveTeaching.raw * score.consecutiveTeaching.weight;
    score.groupGaps.weighted = score.groupGaps.raw * score.groupGaps.weight;
    score.spareCapacity.weighted = score.spareCapacity.raw * score.spareCapacity.weight;
    score.totalPenalty = score.latePeriods.weighted + score.dailyLoad.weighted +
                         score.consecutiveTeaching.weighted + score.groupGaps.weighted +
                         score.spareCapacity.weighted;
}

int countActiveBits(std::uint64_t mask, int totalWeeks) noexcept {
    int count = 0;
    for (int w = 1; w <= totalWeeks; ++w) {
        if ((mask & (1ULL << w)) != 0ULL) ++count;
    }
    return count;
}

void applyEntryToState(PlanEvaluator::IncrementalState& state,
                       const ScheduleContext& context,
                       EntityId courseId,
                       EntityId classroomId,
                       const TimeSlot& slot,
                       int sign) {
    const auto cIt = state.courseIdxById.find(courseId);
    const auto rIt = state.classroomIdxById.find(classroomId);
    if (cIt == state.courseIdxById.end() || rIt == state.classroomIdxById.end()) return;

    const Course& course = context.courses[cIt->second];
    const auto gIt = state.groupIdxById.find(course.data().groupId);
    const auto tIt = state.teacherIdxById.find(course.data().teacherId);
    if (gIt == state.groupIdxById.end() || tIt == state.teacherIdxById.end()) return;

    const std::size_t gIdx = gIt->second;
    const std::size_t tIdx = tIt->second;
    const Classroom& room = context.classrooms[rIt->second];
    const StudentGroup& group = context.groups[gIdx];

    const std::uint64_t courseMask = patternToMask(course.data().weeks, state.totalWeeks);
    const std::uint64_t gMask = courseMask & state.groupEvalWeekMask[gIdx];
    const std::uint64_t tMask = courseMask & state.teacherEvalWeekMask[tIdx];
    const std::uint64_t scopeMask = gMask | tMask;

    const std::uint16_t slotMask = slotToBitmask(slot);
    const int weekday = slot.weekday();
    const std::uint16_t allowedMask = state.allowedDayMask[weekday];

    for (int w = 1; w <= state.totalWeeks; ++w) {
        const std::uint64_t wBit = 1ULL << w;
        if ((gMask & wBit) != 0ULL) {
            const std::size_t idx = maskSlot(gIdx, w, weekday);
            const std::uint16_t before = state.groupDayMask[idx];
            const std::uint16_t after = sign > 0
                ? static_cast<std::uint16_t>(before | slotMask)
                : static_cast<std::uint16_t>(before & static_cast<std::uint16_t>(~slotMask));
            state.groupDayMask[idx] = after;

            state.currentScore.latePeriods.raw +=
                computeGroupLate(after, state.periodsPerDay) -
                computeGroupLate(before, state.periodsPerDay);
            state.currentScore.dailyLoad.raw +=
                computeGroupDailyLoad(after) - computeGroupDailyLoad(before);
            state.currentScore.groupGaps.raw +=
                computeGroupGaps(after, allowedMask, state.periodsPerDay) -
                computeGroupGaps(before, allowedMask, state.periodsPerDay);
        }
        if ((tMask & wBit) != 0ULL) {
            const std::size_t idx = maskSlot(tIdx, w, weekday);
            const std::uint16_t before = state.teacherDayMask[idx];
            const std::uint16_t after = sign > 0
                ? static_cast<std::uint16_t>(before | slotMask)
                : static_cast<std::uint16_t>(before & static_cast<std::uint16_t>(~slotMask));
            state.teacherDayMask[idx] = after;

            state.currentScore.consecutiveTeaching.raw +=
                computeTeacherConsecutive(after, state.periodsPerDay) -
                computeTeacherConsecutive(before, state.periodsPerDay);
        }
    }

    const int scopeWeeks = countActiveBits(scopeMask, state.totalWeeks);
    if (scopeWeeks > 0) {
        const std::int64_t sparePerWeek =
            std::max<std::int64_t>(0, static_cast<std::int64_t>(room.data().capacity) -
                                          static_cast<std::int64_t>(group.data().studentCount)) *
            static_cast<std::int64_t>(slot.duration());
        state.currentScore.spareCapacity.raw +=
            static_cast<std::int64_t>(sign) * static_cast<std::int64_t>(scopeWeeks) * sparePerWeek;
    }

    recomputeTotals(state.currentScore);
}

}  // namespace

PlanEvaluator::IncrementalState PlanEvaluator::createState(
    const ScheduleContext& context,
    const std::vector<EntityId>& targetCourseIds,
    const std::vector<ProposedEntry>& initialAdditions,
    const SchedulingPreferences& preferences) {
    IncrementalState state;
    if (!context.semester.has_value()) {
        return state;
    }

    state.totalWeeks = context.semester->totalWeeks();
    state.periodsPerDay = context.semester->periodsPerDay();
    state.preferences = preferences;

    for (const auto& [day, period] : context.semester->allowedSlots()) {
        if (day >= 1 && day <= 7 && period >= 1 && period <= 14) {
            state.allowedDayMask[day] |= static_cast<std::uint16_t>(1U << (period - 1));
        }
    }

    for (std::size_t i = 0; i < context.groups.size(); ++i) {
        state.groupIdxById[context.groups[i].id()] = i;
    }
    for (std::size_t i = 0; i < context.teachers.size(); ++i) {
        state.teacherIdxById[context.teachers[i].id()] = i;
    }
    for (std::size_t i = 0; i < context.classrooms.size(); ++i) {
        state.classroomIdxById[context.classrooms[i].id()] = i;
    }
    for (std::size_t i = 0; i < context.courses.size(); ++i) {
        state.courseIdxById[context.courses[i].id()] = i;
    }

    state.groupEvalWeekMask.assign(context.groups.size(), 0ULL);
    state.teacherEvalWeekMask.assign(context.teachers.size(), 0ULL);

    for (EntityId courseId : targetCourseIds) {
        const auto cIt = state.courseIdxById.find(courseId);
        if (cIt == state.courseIdxById.end()) continue;
        const Course& course = context.courses[cIt->second];
        const std::uint64_t cMask = patternToMask(course.data().weeks, state.totalWeeks);
        const auto gIt = state.groupIdxById.find(course.data().groupId);
        if (gIt != state.groupIdxById.end()) {
            state.groupEvalWeekMask[gIt->second] |= cMask;
        }
        const auto tIt = state.teacherIdxById.find(course.data().teacherId);
        if (tIt != state.teacherIdxById.end()) {
            state.teacherEvalWeekMask[tIt->second] |= cMask;
        }
    }

    state.groupDayMask.assign(context.groups.size() * kStride, 0U);
    state.teacherDayMask.assign(context.teachers.size() * kStride, 0U);

    state.currentScore.latePeriods.weight = preferences.latePeriods;
    state.currentScore.dailyLoad.weight = preferences.dailyLoad;
    state.currentScore.consecutiveTeaching.weight = preferences.consecutiveTeaching;
    state.currentScore.groupGaps.weight = preferences.groupGaps;
    state.currentScore.spareCapacity.weight = preferences.spareCapacity;

    for (const auto& entry : context.currentEntries) {
        applyEntryToState(state, context, entry.data().courseId,
                          entry.data().classroomId, entry.data().slot, +1);
    }
    for (const auto& entry : initialAdditions) {
        applyEntryToState(state, context, entry.courseId,
                          entry.classroomId, entry.slot, +1);
    }

    return state;
}

ScoreBreakdown PlanEvaluator::evaluate(const ScheduleContext& context,
                                       const std::vector<EntityId>& targetCourseIds,
                                       const std::vector<ProposedEntry>& additions,
                                       const SchedulingPreferences& preferences) {
    return createState(context, targetCourseIds, additions, preferences).currentScore;
}

std::int64_t PlanEvaluator::deltaPenalty(const IncrementalState& state,
                                         const ScheduleContext& context,
                                         EntityId courseId,
                                         EntityId classroomId,
                                         const TimeSlot& slot) {
    const auto cIt = state.courseIdxById.find(courseId);
    const auto rIt = state.classroomIdxById.find(classroomId);
    if (cIt == state.courseIdxById.end() || rIt == state.classroomIdxById.end()) return 0;

    const Course& course = context.courses[cIt->second];
    const auto gIt = state.groupIdxById.find(course.data().groupId);
    const auto tIt = state.teacherIdxById.find(course.data().teacherId);
    if (gIt == state.groupIdxById.end() || tIt == state.teacherIdxById.end()) return 0;

    const std::size_t gIdx = gIt->second;
    const std::size_t tIdx = tIt->second;
    const Classroom& room = context.classrooms[rIt->second];
    const StudentGroup& group = context.groups[gIdx];

    const std::uint64_t courseMask = patternToMask(course.data().weeks, state.totalWeeks);
    const std::uint64_t gMask = courseMask & state.groupEvalWeekMask[gIdx];
    const std::uint64_t tMask = courseMask & state.teacherEvalWeekMask[tIdx];
    const std::uint64_t scopeMask = gMask | tMask;

    const std::uint16_t slotMask = slotToBitmask(slot);
    const int weekday = slot.weekday();
    const std::uint16_t allowedMask = state.allowedDayMask[weekday];

    std::int64_t dLate = 0;
    std::int64_t dLoad = 0;
    std::int64_t dConsec = 0;
    std::int64_t dGaps = 0;

    for (int w = 1; w <= state.totalWeeks; ++w) {
        const std::uint64_t wBit = 1ULL << w;
        if ((gMask & wBit) != 0ULL) {
            const std::uint16_t before = state.groupDayMask[maskSlot(gIdx, w, weekday)];
            const std::uint16_t after = static_cast<std::uint16_t>(before | slotMask);
            dLate += computeGroupLate(after, state.periodsPerDay) -
                     computeGroupLate(before, state.periodsPerDay);
            dLoad += computeGroupDailyLoad(after) - computeGroupDailyLoad(before);
            dGaps += computeGroupGaps(after, allowedMask, state.periodsPerDay) -
                     computeGroupGaps(before, allowedMask, state.periodsPerDay);
        }
        if ((tMask & wBit) != 0ULL) {
            const std::uint16_t before = state.teacherDayMask[maskSlot(tIdx, w, weekday)];
            const std::uint16_t after = static_cast<std::uint16_t>(before | slotMask);
            dConsec += computeTeacherConsecutive(after, state.periodsPerDay) -
                       computeTeacherConsecutive(before, state.periodsPerDay);
        }
    }

    const int scopeWeeks = countActiveBits(scopeMask, state.totalWeeks);
    const std::int64_t sparePerWeek =
        std::max<std::int64_t>(0, static_cast<std::int64_t>(room.data().capacity) -
                                      static_cast<std::int64_t>(group.data().studentCount)) *
        static_cast<std::int64_t>(slot.duration());
    const std::int64_t dSpare = static_cast<std::int64_t>(scopeWeeks) * sparePerWeek;

    return dLate * state.preferences.latePeriods +
           dLoad * state.preferences.dailyLoad +
           dConsec * state.preferences.consecutiveTeaching +
           dGaps * state.preferences.groupGaps +
           dSpare * state.preferences.spareCapacity;
}

void PlanEvaluator::pushEntry(IncrementalState& state,
                              const ScheduleContext& context,
                              EntityId courseId,
                              EntityId classroomId,
                              const TimeSlot& slot) {
    applyEntryToState(state, context, courseId, classroomId, slot, +1);
}

void PlanEvaluator::popEntry(IncrementalState& state,
                             const ScheduleContext& context,
                             EntityId courseId,
                             EntityId classroomId,
                             const TimeSlot& slot) {
    applyEntryToState(state, context, courseId, classroomId, slot, -1);
}

}  // namespace smartschedule
