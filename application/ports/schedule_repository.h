#pragma once

#include "domain/planning.h"

namespace smartschedule {

template <class Data> struct Create { Data data; };
template <class Data> struct Update { EntityId id; Data data; };
template <class Entity> struct Delete { EntityId id; };
struct ConfigureSemester { SemesterSettings settings; };
struct ReplaceTeacherUnavailability { EntityId teacherId; std::vector<Unavailability> values; };
struct ReplaceClassroomUnavailability { EntityId classroomId; std::vector<Unavailability> values; };

using CatalogMutation = std::variant<
    ConfigureSemester,
    Create<TeacherData>, Update<TeacherData>, Delete<Teacher>,
    Create<StudentGroupData>, Update<StudentGroupData>, Delete<StudentGroup>,
    Create<ClassroomData>, Update<ClassroomData>, Delete<Classroom>,
    Create<CourseData>, Update<CourseData>, Delete<Course>,
    ReplaceTeacherUnavailability, ReplaceClassroomUnavailability>;
using ManualScheduleMutation = std::variant<
    Create<ScheduleEntryData>, Update<ScheduleEntryData>, Delete<ScheduleEntry>>;
using CatalogOrScheduleMutation = std::variant<CatalogMutation, ManualScheduleMutation>;

struct MutationReceipt {
    std::vector<EntityId> affectedIds;
    Revision newRevision;
};
using MutationValidator = std::function<ValidationReport(
    const ScheduleContext& before, const ScheduleContext& after)>;
using PlanCommitValidator = std::function<ValidationReport(
    const ScheduleContext& current, const SchedulePlan& plan)>;

class IScheduleRepository {
public:
    virtual ~IScheduleRepository() = default;
    virtual Result<ScheduleContext> loadContext() const = 0;
    virtual Result<MutationReceipt> applyMutation(const CatalogOrScheduleMutation& mutation,
        Revision expectedRevision, const MutationValidator& validator) = 0;
    virtual Result<PlanId> storeDraft(const SchedulePlan& plan) = 0;
    virtual Result<StoredPlan> loadPlan(PlanId id) const = 0;
    virtual Result<Unit> rejectDraft(PlanId id) = 0;
    virtual Result<CommitReceipt> commitPlan(PlanId id, Revision expectedBaseRevision,
        const PlanCommitValidator& validator) = 0;
};

}  // namespace smartschedule
