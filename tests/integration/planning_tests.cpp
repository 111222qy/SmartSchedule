#include "application/services.h"
#include "app/planning_task.h"
#include "infrastructure/sqlite/sqlite_schedule_repository.h"
#include "sqlite3.h"
#include <chrono>
#include <future>
#include <iostream>
#include <limits>

using namespace smartschedule;
using namespace smartschedule::desktop;
namespace fs = std::filesystem;
namespace {
void check(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
template<class T> T must(Result<T> result) {
    if (!result.hasValue()) throw std::runtime_error(result.error().userMessage);
    return std::move(result.value());
}
template<class T> void fails(const Result<T>& result, ErrorCode code) {
    check(!result.hasValue(), "Expected refusal"); check(result.error().code == code, "Unexpected error code");
}
struct Fixture {
    fs::path dir, path;
    ConflictChecker checker;
    ScheduleAgent agent{checker};
    std::unique_ptr<SQLiteScheduleRepository> repo;
    Revision revision = 0;
    EntityId teacher, group, room, course, existing;
    Fixture(bool constrained = false) {
        static int sequence = 0;
        dir = fs::current_path() / ("ss-planning-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
            "-" + std::to_string(++sequence));
        fs::create_directory(dir); path = dir / fs::u8path("集成课表.db");
        repo = std::make_unique<SQLiteScheduleRepository>(path);
        SemesterSettings::AllowedSlots slots;
        for (int d=1; d <= (constrained ? 1 : 2); ++d)
            for (int p=1; p <= (constrained ? 2 : 6); ++p) slots.emplace(d,p);
        mutate(ConfigureSemester{SemesterSettings(LocalDate(2026,8,31),18,6,slots)});
        teacher = mutate(Create<TeacherData>{{"T1","Teacher",{}}});
        group = mutate(Create<StudentGroupData>{{"G1","Group",40}});
        room = mutate(Create<ClassroomData>{{"R1","Room",50,RoomType::General,{}}});
        course = mutate(Create<CourseData>{{"C1","Course",teacher,group,6,2,RoomType::General,WeekPattern(1,18)}});
        ScheduleService scheduler(*repo,checker);
        auto receipt = must(scheduler.execute(ManualScheduleMutation{Create<ScheduleEntryData>{{course,room,TimeSlot(1,1,2)}}},revision));
        existing = receipt.affectedIds.front(); revision = receipt.newRevision;
    }
    ~Fixture() { repo.reset(); std::error_code ec; fs::remove_all(dir,ec); }
    EntityId mutate(CatalogMutation command) {
        CatalogService catalog(*repo,checker);
        auto receipt = must(catalog.execute(command,revision)); revision = receipt.newRevision;
        return receipt.affectedIds.empty() ? 0 : receipt.affectedIds.front();
    }
    PlanningRequest request() const {
        PlanningRequest r; r.targetCourseIds = {course}; r.budget.maxNodes = 2000; return r;
    }
    PlanPreview generate() {
        PlanningService service(*repo,agent,checker);
        return must(service.generate(request(),CancellationToken{},{}));
    }
    void sql(const std::string& command) {
        char* message = nullptr;
        int status = sqlite3_exec(repo->database().nativeHandle(),command.c_str(),nullptr,nullptr,&message);
        const std::string error = message ? message : ""; sqlite3_free(message);
        if (status != SQLITE_OK) throw std::runtime_error(error);
    }
    int count(const char* query) {
        sqlite3_stmt* stmt = nullptr;
        check(sqlite3_prepare_v2(repo->database().nativeHandle(),query,-1,&stmt,nullptr)==SQLITE_OK,"query prepare");
        check(sqlite3_step(stmt)==SQLITE_ROW,"query step"); const int n = sqlite3_column_int(stmt,0); sqlite3_finalize(stmt); return n;
    }
    void unchanged() {
        const auto c = must(repo->loadContext());
        check(c.revision == revision && c.currentEntries.size()==1,"Formal schedule changed");
        check(c.currentEntries.front().id()==existing && c.currentEntries.front().data().slot.startPeriod()==1,"Existing entry moved");
    }
};
void roundTrip() {
    Fixture f;
    auto preview = f.generate();
    check(preview.result.resultStatus==PlanStatus::Complete && preview.planId.has_value(),"No complete preview");
    check(preview.result.plan->entries.size()==2,"Must supplement only missing sessions");
    f.unchanged();
    f.repo.reset(); f.repo = std::make_unique<SQLiteScheduleRepository>(f.path);
    PlanningService service(*f.repo,f.agent,f.checker);
    auto loaded = must(service.loadPreview(*preview.planId));
    check(loaded.lifecycle==PlanLifecycle::Draft && !loaded.stale,"Draft did not survive reopen");
    check(loaded.result.plan->algorithmVersion==ScheduleAgent::kAlgorithmVersion,"Algorithm version lost");
    auto receipt = must(service.confirm(*preview.planId,f.revision));
    check(receipt.insertedEntryIds.size()==2 && receipt.appliedRevision==f.revision+1,"Wrong commit receipt");
    const auto c = must(f.repo->loadContext());
    check(c.currentEntries.size()==3 && c.currentEntries.front().id()==f.existing,"Existing entry replaced");
    check(c.currentEntries.front().data().slot.weekday()==1 && c.currentEntries.front().data().slot.startPeriod()==1,"Existing entry moved");
    check(f.checker.validateContext(c).ok(),"Committed schedule invalid");
    f.repo.reset(); f.repo = std::make_unique<SQLiteScheduleRepository>(f.path);
    PlanningService reopened(*f.repo,f.agent,f.checker);
    auto again = must(reopened.confirm(*preview.planId,-1));
    check(again.alreadyApplied && again.insertedEntryIds==receipt.insertedEntryIds && again.appliedRevision==receipt.appliedRevision &&
        again.appliedAt==receipt.appliedAt,"Repeat confirm lost original receipt");
    check(must(reopened.loadPreview(*preview.planId)).lifecycle==PlanLifecycle::Applied,"Lifecycle lost on reopen");
    check(must(f.repo->loadContext()).revision==receipt.appliedRevision,"Repeat confirm bumped revision");
}
void stale() {
    Fixture f; const auto p = f.generate();
    f.mutate(Update<StudentGroupData>{f.group,{"G1","Group",45}});
    PlanningService service(*f.repo,f.agent,f.checker);
    check(must(service.loadPreview(*p.planId)).stale,"Stale preview not detected");
    fails(service.confirm(*p.planId,p.result.plan->baseContext.revision),ErrorCode::StaleContext);
    check(must(service.loadPreview(*p.planId)).lifecycle==PlanLifecycle::Stale,"Stale lifecycle not saved");
    f.unchanged();
}
void rollback() {
    Fixture f; auto p = f.generate();
    f.sql("CREATE TRIGGER fail_second BEFORE INSERT ON schedule_entries WHEN (SELECT count(*) FROM schedule_entries)>=2 "
          "BEGIN SELECT RAISE(ABORT,'integration injected failure'); END");
    PlanningService service(*f.repo,f.agent,f.checker);
    check(!service.confirm(*p.planId,f.revision).hasValue(),"Injected insert failure accepted");
    f.unchanged();
    check(must(service.loadPreview(*p.planId)).lifecycle==PlanLifecycle::Draft,"Failed transaction consumed draft");
    f.sql("DROP TRIGGER fail_second");
    check(must(service.confirm(*p.planId,f.revision)).insertedEntryIds.size()==2,"Retry after rollback failed");
}
void partialAndReject() {
    Fixture f(true); const auto p = f.generate();
    check(p.planId.has_value() && p.result.resultStatus!=PlanStatus::Complete,"Constrained input incorrectly complete");
    check(!p.result.plan->unscheduled.empty(),"Missing unscheduled explanation");
    PlanningService service(*f.repo,f.agent,f.checker);
    fails(service.confirm(*p.planId,f.revision),ErrorCode::NotExecutable);
    must(service.reject(*p.planId)); must(service.reject(*p.planId));
    check(must(service.loadPreview(*p.planId)).lifecycle==PlanLifecycle::Rejected,"Reject lifecycle missing");
    f.unchanged();
}
void invalidCancelled() {
    Fixture f; PlanningService service(*f.repo,f.agent,f.checker);
    CancellationSource source; source.cancel();
    auto cancelled = must(service.generate(f.request(),source.token(),{}));
    check(cancelled.result.resultStatus==PlanStatus::Cancelled && !cancelled.planId,"Cancelled plan stored");
    auto request = f.request(); request.targetCourseIds.push_back(f.course);
    fails(service.generate(request,{},{}),ErrorCode::InvalidInput);
    request = f.request(); request.budget.maxElapsedMs = std::numeric_limits<std::int64_t>::max();
    fails(service.generate(request,{},{}),ErrorCode::InvalidInput);
    request = f.request(); request.budget.maxElapsedMs.reset();
    auto p = must(service.generate(request,{},{}));
    check(!must(service.loadPreview(*p.planId)).result.plan->request.budget.maxElapsedMs,"Null time budget changed during persistence");
    must(service.reject(*p.planId));
    check(f.count("SELECT count(*) FROM schedule_plans WHERE lifecycle='draft'")==0,"Invalid/cancelled executable draft");
    f.unchanged();
}
class AlteredAgent final : public IScheduleAgent {
public:
    AlteredAgent(const IScheduleAgent& real, int mode) : real_(real), mode_(mode) {}
    Result<PlanResult> generatePlan(const ScheduleContext& context,const PlanningRequest& request,
        const CancellationToken& cancellation,ProgressCallback progress) const override {
        auto r = real_.generatePlan(context,request,cancellation,std::move(progress));
        if (r.hasValue() && r.value().plan) {
            auto& p = *r.value().plan;
            if (mode_==0) p.baseContext.groups[0]=StudentGroup(context.groups[0].id(),{"G1","Altered",40});
            if (mode_==1) p.score->totalPenalty++;
            if (mode_==2) p.entries[1].slot=p.entries[0].slot;
            if (mode_==3) p.request.preferences.latePeriods++;
        }
        return r;
    }
private: const IScheduleAgent& real_; int mode_;
};
void untrustedOutput() {
    Fixture f;
    for (int mode=0; mode<4; ++mode) {
        AlteredAgent altered(f.agent,mode); PlanningService service(*f.repo,altered,f.checker);
        fails(service.generate(f.request(),{},{}),ErrorCode::ValidationFailed);
    }
    check(f.count("SELECT count(*) FROM schedule_plans")==0,"Invalid agent output stored"); f.unchanged();
}
void tamperedPersistedPlan() {
    Fixture f; const auto p = f.generate();
    f.sql("UPDATE schedule_plan_entries SET start_period=1, weekday=1 WHERE plan_id=" + std::to_string(*p.planId) +
        " AND entry_index=(SELECT min(entry_index) FROM schedule_plan_entries WHERE plan_id=" + std::to_string(*p.planId) + ")");
    PlanningService service(*f.repo,f.agent,f.checker);
    fails(service.confirm(*p.planId,f.revision),ErrorCode::StorageError); f.unchanged();
    // Store a structurally consistent document that lies about its input. This
    // passes repository decoding and must reach the in-transaction validator.
    auto altered = *p.result.plan;
    altered.planId.reset();
    altered.baseContext.groups[0] = StudentGroup(f.group,{"G1","Different snapshot",40});
    const auto id = must(f.repo->storeDraft(altered));
    fails(service.confirm(id,f.revision),ErrorCode::ValidationFailed); f.unchanged();
}
PlanningOutcome wait(PlanningTask& task) {
    const auto deadline = std::chrono::steady_clock::now()+std::chrono::seconds(10);
    while (std::chrono::steady_clock::now()<deadline) {
        if (auto result=task.take()) return std::move(*result);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    throw std::runtime_error("Worker timeout");
}
void workerLifecycle() {
    Fixture f; const auto caller = std::this_thread::get_id(); std::atomic_bool separate{false};
    PlanId planId;
    {
        PlanningTask task([&] { separate = std::this_thread::get_id()!=caller; return std::make_unique<SQLiteScheduleRepository>(f.path); });
        check(task.generate(f.request()),"Worker start failed");
        check(!task.generate(f.request()),"Overlapping task accepted");
        auto generated = wait(task);
        check(separate,"Repository was created on UI thread");
        auto& p = std::get<PlanPreview>(generated.value); planId = *p.planId; f.unchanged();
        check(task.confirm(planId,f.revision),"Worker confirm start failed");
        auto confirmed = wait(task);
        check(confirmed.taskId>generated.taskId && std::holds_alternative<CommitReceipt>(confirmed.value),"Wrong worker completion");
        check(task.load(planId),"Worker load start failed");
        auto loaded = wait(task);
        check(std::get<PlanPreview>(loaded.value).lifecycle==PlanLifecycle::Applied,"Worker lost applied plan");
    }
    check(must(f.repo->loadPlan(planId)).lifecycle==PlanLifecycle::Applied,"Close rejected applied plan");
}
void workerUnclaimedAndCancel() {
    Fixture f;
    {
        PlanningTask task([path=f.path] { return std::make_unique<SQLiteScheduleRepository>(path); });
        check(task.generate(f.request()),"Worker start failed");
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
        while (task.busy() && std::chrono::steady_clock::now()<deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        check(!task.busy(),"Worker did not finish");
        // Cancel after publication, before the UI consumes the result.
        task.cancel();
        const auto cancelled = wait(task);
        const auto& preview = std::get<PlanPreview>(cancelled.value);
        check(preview.result.resultStatus==PlanStatus::Cancelled && !preview.planId,"Published completion ignored cancel");
    }
    check(f.count("SELECT count(*) FROM schedule_plans WHERE lifecycle='draft'")==0,"Unclaimed draft was not rejected");
    {
        PlanningTask task([path=f.path] { return std::make_unique<SQLiteScheduleRepository>(path); });
        task.generate(f.request());
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
        while (task.busy() && std::chrono::steady_clock::now()<deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        check(!task.busy(),"Worker did not finish");
        // Leave a published result unconsumed; the destructor owns cleanup.
    }
    check(f.count("SELECT count(*) FROM schedule_plans WHERE lifecycle='draft'")==0,"Unconsumed draft survived close");
    std::promise<void> entered, release;
    auto gate = release.get_future().share();
    {
        PlanningTask task([&] { entered.set_value(); gate.wait(); return std::make_unique<SQLiteScheduleRepository>(f.path); });
        task.generate(f.request());
        check(entered.get_future().wait_for(std::chrono::seconds(5))==std::future_status::ready,"Factory not entered");
        task.cancel(); release.set_value();
        auto result=wait(task);
        check(std::get<PlanPreview>(result.value).result.resultStatus==PlanStatus::Cancelled,"Cancel lost");
    }
    f.unchanged();
}
void workerFactoryFailure() {
    PlanningTask task([]()->std::unique_ptr<IScheduleRepository> { throw std::runtime_error("test open failure"); });
    task.generate({}); const auto result=wait(task);
    check(std::holds_alternative<ServiceError>(result.value),"Worker exception escaped");
    task.close(); task.close(); check(!task.generate({}),"Closed worker restarted");
}
void closeDuringWork() {
    Fixture f;
    {
        PlanningTask task([path=f.path] { return std::make_unique<SQLiteScheduleRepository>(path); });
        task.generate(f.request()); task.close();
    }
    f.unchanged();
    check(f.count("SELECT count(*) FROM schedule_plans WHERE lifecycle='draft'")==0,"Active generation close left a draft");
    PlanningTask task([path=f.path] { return std::make_unique<SQLiteScheduleRepository>(path); });
    task.generate(f.request());
    const auto generated = wait(task);
    const auto id = *std::get<PlanPreview>(generated.value).planId;
    check(task.confirm(id,f.revision),"Confirm start failed");
    task.close(); // Confirmation must finish even though close cancels generation.
    const auto result = wait(task);
    check(std::holds_alternative<CommitReceipt>(result.value),"Close interrupted an authorized confirmation");
    check(must(f.repo->loadPlan(id)).lifecycle==PlanLifecycle::Applied,"Close lost the committed result");
}
} // namespace
int main() {
    const std::pair<const char*,void(*)()> cases[] = {
        {"generate_preview_confirm_reopen_idempotence",roundTrip},
        {"stale_context_no_formal_writes",stale},
        {"second_insert_failure_rolls_back_and_retries",rollback},
        {"incomplete_rejected_and_not_executable",partialAndReject},
        {"invalid_cancelled_and_null_budget",invalidCancelled},
        {"untrusted_agent_context_score_entries_request",untrustedOutput},
        {"persisted_plan_revalidated_inside_transaction",tamperedPersistedPlan},
        {"worker_connection_task_ids_and_confirm",workerLifecycle},
        {"worker_unclaimed_draft_and_cancellation",workerUnclaimedAndCancel},
        {"worker_exception_and_repeated_close",workerFactoryFailure},
        {"close_during_generation_and_confirmation",closeDuringWork}
    };
    int failed=0;
    for (const auto& [name,test] : cases) {
        try { test(); std::cout << "PASS " << name << '\n'; }
        catch (const std::exception& e) { ++failed; std::cerr << "FAIL " << name << ": " << e.what() << '\n'; }
    }
    std::cout << (std::size(cases)-failed) << '/' << std::size(cases) << " integration checks passed\n";
    return failed ? 1 : 0;
}
