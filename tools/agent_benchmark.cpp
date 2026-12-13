#include "application/services.h"
#include "infrastructure/sqlite/sqlite_schedule_repository.h"

#include <chrono>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <stdexcept>

using namespace smartschedule;
namespace fs = std::filesystem;

namespace {
template<class T> T require(Result<T> result) {
    if (!result.hasValue()) throw std::runtime_error(result.error().userMessage);
    return std::move(result.value());
}

struct Scenario {
    const char* name;
    int groups, coursesPerGroup, days, periods, expectedPlacements;
    bool seedFirstSession;
};

class BenchmarkDatabase {
public:
    explicit BenchmarkDatabase(const fs::path& path) : repository(path) {}

    PlanningRequest seed(const Scenario& scenario) {
        SemesterSettings::AllowedSlots allowed;
        for (int day = 1; day <= scenario.days; ++day)
            for (int period = 1; period <= scenario.periods; ++period) allowed.emplace(day, period);
        add(ConfigureSemester{SemesterSettings(LocalDate(2026, 8, 31), 18, scenario.periods, std::move(allowed))});
        std::vector<EntityId> teachers, groups, rooms;
        for (int i = 0; i < scenario.groups; ++i) {
            const auto suffix = std::to_string(i + 1);
            teachers.push_back(add(Create<TeacherData>{{"T" + suffix, "Teacher " + suffix, {}}}));
            groups.push_back(add(Create<StudentGroupData>{{"G" + suffix, "Group " + suffix, 35}}));
            rooms.push_back(add(Create<ClassroomData>{{"R" + suffix, "Room " + suffix, 40, RoomType::General, {}}}));
        }
        PlanningRequest request;
        for (int g = 0; g < scenario.groups; ++g) {
            for (int c = 0; c < scenario.coursesPerGroup; ++c) {
                const auto suffix = std::to_string(g + 1) + "-" + std::to_string(c + 1);
                const auto teacher = teachers[(g + c) % scenario.groups];
                const auto course = add(Create<CourseData>{{"C" + suffix, "Course " + suffix,
                    teacher, groups[g], 2, 2, RoomType::General, WeekPattern(1, 18)}});
                request.targetCourseIds.push_back(course);
                if (c == 0 && scenario.seedFirstSession) {
                    const auto receipt = require(schedule.execute(ManualScheduleMutation{
                        Create<ScheduleEntryData>{{course, rooms[g], TimeSlot(1, 1, 2)}}}, revision));
                    revision = receipt.newRevision;
                }
            }
        }
        return request;
    }

    const ConflictChecker checker;
    SQLiteScheduleRepository repository;
private:
    ScheduleAgent agent{checker};
public:
    PlanningService planning{repository, agent, checker};

private:
    EntityId add(CatalogMutation mutation) {
        const auto receipt = require(catalog.execute(mutation, revision));
        revision = receipt.newRevision;
        return receipt.affectedIds.empty() ? 0 : receipt.affectedIds.front();
    }

    CatalogService catalog{repository, checker};
    ScheduleService schedule{repository, checker};
    Revision revision = 0;
};

const char* termination(TerminationReason reason) {
    switch (reason) {
    case TerminationReason::Exhausted: return "Exhausted";
    case TerminationReason::NodeLimit: return "NodeLimit";
    case TerminationReason::TimeLimit: return "TimeLimit";
    case TerminationReason::UserCancelled: return "UserCancelled";
    case TerminationReason::Precheck: return "Precheck";
    }
    throw std::logic_error("Unknown termination reason");
}

void run(const Scenario& scenario, const fs::path& directory) {
    BenchmarkDatabase fixture(directory / (std::string(scenario.name) + ".db"));
    const auto request = fixture.seed(scenario);
    const auto before = require(fixture.repository.loadContext());
    const auto missing = before.courses.size() - before.currentEntries.size();
    const auto expectedStatus = scenario.expectedPlacements == static_cast<int>(missing) ?
        PlanStatus::Complete : PlanStatus::Partial;

    for (int trial = 0; trial <= 5; ++trial) {
        const auto begin = std::chrono::steady_clock::now();
        const auto preview = require(fixture.planning.generate(request, CancellationToken{}, {}));
        const double previewMs = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - begin).count();
        if (!preview.planId || !preview.result.plan || preview.result.resultStatus != expectedStatus)
            throw std::runtime_error(std::string(scenario.name) + " returned an unexpected result");
        const auto& plan = *preview.result.plan;
        const auto after = require(fixture.repository.loadContext());
        if (after.revision != before.revision || after.currentEntries.size() != before.currentEntries.size() ||
            plan.entries.size() != static_cast<std::size_t>(scenario.expectedPlacements) || !plan.score ||
            !fixture.checker.validatePlan(after, plan.entries, request.targetCourseIds,
                                         expectedStatus == PlanStatus::Complete).ok())
            throw std::runtime_error(std::string(scenario.name) + " failed result validation");
        require(fixture.planning.reject(*preview.planId));
        if (trial == 0) continue; // One warm-up per data set.

        std::cout << scenario.name << ',' << trial << ',' << scenario.groups << ',' << before.courses.size() << ','
                  << before.currentEntries.size() << ',' << missing << ',' << plan.entries.size() << ','
                  << (expectedStatus == PlanStatus::Complete ? "Complete" : "Partial") << ','
                  << termination(plan.terminationReason) << ',' << plan.statistics.nodesVisited << ','
                  << plan.statistics.elapsedMs << ',' << std::fixed << std::setprecision(3) << previewMs << ','
                  << plan.score->totalPenalty << ',' << (plan.statistics.optimalityProven ? "true" : "false") << '\n';
    }
}
} // namespace

int main(int argc, char** argv) {
    try {
        if (argc != 2 || !fs::create_directory(argv[1]))
            throw std::invalid_argument("Pass one new directory for isolated benchmark databases");
        std::cout << "scenario,trial,groups,courses,existing,missing,placed,status,termination,nodes,agent_ms,preview_ms,penalty,optimality_proven\n";
        for (const auto& scenario : {Scenario{"small", 1, 3, 2, 4, 2, true},
                                    Scenario{"medium", 3, 4, 4, 6, 9, true},
                                    Scenario{"large", 6, 5, 5, 10, 24, true},
                                    Scenario{"shortage", 1, 3, 1, 4, 2, false}}) run(scenario, argv[1]);
    } catch (const std::exception& failure) {
        std::cerr << failure.what() << '\n';
        return 1;
    }
}
