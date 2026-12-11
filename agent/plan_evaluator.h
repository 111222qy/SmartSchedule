#pragma once

#include "domain/planning.h"

#include <cstdint>
#include <map>
#include <set>
#include <vector>

namespace smartschedule {

/**
 * @brief Evaluates soft scheduling penalties (integer, smaller is better) and incremental deltas.
 *
 * Scope covers the complete timetable (existing entries plus proposed additions) of all student
 * groups and teachers associated with targetCourseIds across those courses' active weeks.
 */
class PlanEvaluator {
public:
    /**
     * @brief Mutable incremental evaluation state used during search to compute exact O(weeks) deltas.
     */
    struct IncrementalState {
        int totalWeeks = 0;
        int periodsPerDay = 0;
        SchedulingPreferences preferences;

        std::map<EntityId, std::size_t> groupIdxById;
        std::map<EntityId, std::size_t> teacherIdxById;
        std::map<EntityId, std::size_t> classroomIdxById;
        std::map<EntityId, std::size_t> courseIdxById;

        // Per-group / per-teacher active week masks within evaluation scope.
        std::vector<std::uint64_t> groupEvalWeekMask;
        std::vector<std::uint64_t> teacherEvalWeekMask;
        // Allowed slot bitmask per weekday (1..7); bit (period - 1) set if allowed.
        std::uint16_t allowedDayMask[8]{};

        // Indexed by [entityIdx * (31 * 8) + week * 8 + weekday].
        std::vector<std::uint16_t> groupDayMask;
        std::vector<std::uint16_t> teacherDayMask;

        ScoreBreakdown currentScore;
    };

    static ScoreBreakdown evaluate(const ScheduleContext& context,
                                   const std::vector<EntityId>& targetCourseIds,
                                   const std::vector<ProposedEntry>& additions,
                                   const SchedulingPreferences& preferences);

    static IncrementalState createState(const ScheduleContext& context,
                                        const std::vector<EntityId>& targetCourseIds,
                                        const std::vector<ProposedEntry>& initialAdditions,
                                        const SchedulingPreferences& preferences);

    static std::int64_t deltaPenalty(const IncrementalState& state,
                                     const ScheduleContext& context,
                                     EntityId courseId,
                                     EntityId classroomId,
                                     const TimeSlot& slot);

    static void pushEntry(IncrementalState& state,
                          const ScheduleContext& context,
                          EntityId courseId,
                          EntityId classroomId,
                          const TimeSlot& slot);

    static void popEntry(IncrementalState& state,
                         const ScheduleContext& context,
                         EntityId courseId,
                         EntityId classroomId,
                         const TimeSlot& slot);
};

}  // namespace smartschedule
