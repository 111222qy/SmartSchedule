#include "app/ui/planning_dialog.h"
#include "app/planning_task.h"
#include "app/text.h"
#include <sstream>

namespace smartschedule::desktop {
namespace {
constexpr int kConfirm = 101, kReject = 102, kCancel = 103, kClose = 104;
const wchar_t* statusName(PlanStatus status) {
    switch (status) {
    case PlanStatus::Complete: return L"完整方案";
    case PlanStatus::Partial: return L"部分方案（不能确认）";
    case PlanStatus::Infeasible: return L"无法完成（不能确认）";
    case PlanStatus::BudgetExceeded: return L"达到搜索预算（不能确认）";
    case PlanStatus::Cancelled: return L"已取消";
    default: return L"输入无效";
    }
}
std::wstring summary(const PlanPreview& preview) {
    std::wostringstream out;
    out << L"状态：" << statusName(preview.result.resultStatus) << L"\r\n";
    if (preview.stale) out << L"资料已变化，方案已过期，请关闭并重新生成。\r\n";
    if (preview.lifecycle == PlanLifecycle::Applied) out << L"此方案已保存，不能再次修改。\r\n";
    if (preview.lifecycle == PlanLifecycle::Rejected) out << L"此方案已放弃。\r\n";
    if (preview.receipt) out << L"已保存版本：" << preview.receipt->appliedRevision << L"；时间："
        << toWide(preview.receipt->appliedAt) << L"\r\n";
    if (preview.planId) out << L"方案编号：" << *preview.planId << L"（可通过“查看已存方案”重新打开）\r\n";
    if (!preview.result.plan) return out.str();
    const auto& plan = *preview.result.plan;
    const auto courseName = [&plan](EntityId id) {
        for (const auto& c : plan.baseContext.courses) if (c.id() == id) return toWide(c.data().name);
        return std::to_wstring(id);
    };
    const auto roomName = [&plan](EntityId id) {
        for (const auto& r : plan.baseContext.classrooms) if (r.id() == id) return toWide(r.data().name);
        return std::to_wstring(id);
    };
    const auto entry = [&](EntityId course, EntityId room, const TimeSlot& slot) {
        out << courseName(course) << L" / " << roomName(room) << L" / 星期" << slot.weekday()
            << L" 第" << slot.startPeriod() << L"—" << slot.endPeriod() << L"节";
        for (const auto& c : plan.baseContext.courses) if (c.id() == course) {
            const auto& weeks = c.data().weeks;
            out << L" / 第" << weeks.weekFrom() << L"—" << weeks.weekTo() << L"周"
                << (weeks.rule() == WeekRule::Odd ? L"（单周）" : weeks.rule() == WeekRule::Even ? L"（双周）" : L"（每周）");
        }
        out << L"\r\n";
    };
    out << L"基于资料版本：" << plan.baseContext.revision << L"；算法：" << toWide(plan.algorithmVersion)
        << L"\r\n搜索节点：" << plan.statistics.nodesVisited << L"；用时：" << plan.statistics.elapsedMs
        << L"ms；最优性已证明：" << (plan.statistics.optimalityProven ? L"是" : L"否") << L"\r\n";
    if (plan.score) {
        const auto& s = *plan.score;
        out << L"\r\n软目标罚分（越小越好）：" << s.totalPenalty << L"\r\n";
        const wchar_t* labels[] = {L"晚课", L"日负荷", L"连续教学", L"班级空档", L"教室空余"};
        int i = 0;
        for (const auto& c : {s.latePeriods, s.dailyLoad, s.consecutiveTeaching, s.groupGaps, s.spareCapacity})
            out << labels[i++] << L"：" << c.raw << L" × " << c.weight << L" = " << c.weighted << L"\r\n";
    }
    out << L"\r\n已有安排（保留不动）：\r\n";
    for (const auto& e : plan.baseContext.currentEntries) entry(e.data().courseId, e.data().classroomId, e.data().slot);
    out << L"\r\n建议新增：\r\n";
    for (const auto& e : plan.entries) { out << L"#" << e.entryIndex << L" "; entry(e.courseId, e.classroomId, e.slot); }
    out << L"\r\n未排课时及阻塞原因：\r\n";
    for (const auto& item : plan.unscheduled) {
        out << courseName(item.courseId) << L"：剩余" << item.remainingWeeklyPeriods << L"课时\r\n";
        for (const auto& blocker : item.blockers) {
            out << L"  " << toWide(blocker.code) << L"（候选 " << blocker.candidateCount << L"）\r\n";
            for (const auto& example : blocker.examples) out << L"    " << toWide(example.constraintCode + ": " + example.message) << L"\r\n";
        }
    }
    out << L"\r\n决策解释：\r\n";
    for (const auto& choice : plan.explanation.choices) {
        out << L"#" << choice.entryIndex << L"\r\n";
        for (const auto& reason : choice.reasons) out << L"  " << toWide(reason) << L"\r\n";
    }
    for (const auto& note : plan.explanation.notes) out << toWide(note) << L"\r\n";
    return out.str();
}

class PlanningWindow {
public:
    PlanningWindow(Session& session, bool smoke) : session_(session), smoke_(smoke),
        task_([path = session.databasePath()] { return std::make_unique<SQLiteScheduleRepository>(path); }) {}
    PlanningSmokeResult run(HWND owner, PlanningRequest request, std::optional<PlanId> saved = {}) {
        before_ = session_.repository().loadContext().value();
        owner_ = owner;
        WNDCLASSW wc{};
        wc.lpfnWndProc = windowProc; wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW); wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
        wc.lpszClassName = L"SmartSchedulePlanning";
        RegisterClassW(&wc);
        const int dpi = static_cast<int>(GetDpiForWindow(owner));
        hwnd_ = CreateWindowExW(WS_EX_DLGMODALFRAME, wc.lpszClassName, L"智能排课 — 生成、预览与确认",
            WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, MulDiv(880, dpi, 96), MulDiv(690, dpi, 96),
            owner, nullptr, wc.hInstance, this);
        if (!hwnd_) throw std::runtime_error("无法创建方案预览窗口");
        EnableWindow(owner, FALSE);
        if (!smoke_) ShowWindow(hwnd_, SW_SHOW);
        generating_ = !saved.has_value();
        if (saved) {
            SetWindowTextW(label_, L"正在读取已存方案…");
            task_.load(*saved);
        } else task_.generate(std::move(request));
        buttons();
        started_ = GetTickCount64();
        SetTimer(hwnd_, 1, 80, nullptr);
        MSG msg{};
        while (IsWindow(hwnd_)) {
            const int status = GetMessageW(&msg, nullptr, 0, 0);
            if (status <= 0) { if (status == 0) PostQuitMessage(static_cast<int>(msg.wParam)); break; }
            if (!IsDialogMessageW(hwnd_, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
        }
        task_.close();
        EnableWindow(owner, TRUE);
        if (!smoke_) SetActiveWindow(owner);
        session_.reload();
        return smokeResult_;
    }
private:
    static LRESULT CALLBACK windowProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        auto* self = reinterpret_cast<PlanningWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (msg == WM_NCCREATE) {
            self = static_cast<PlanningWindow*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
            self->hwnd_ = hwnd; SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        if (!self) return DefWindowProcW(hwnd, msg, wp, lp);
        try { return self->handle(msg, wp, lp); }
        catch (...) { self->task_.close(); DestroyWindow(hwnd); return msg == WM_CREATE ? -1 : 0; }
    }
    void layout() {
        RECT r{}; GetClientRect(hwnd_, &r);
        const int scale = static_cast<int>(GetDpiForWindow(hwnd_));
        const int pad = MulDiv(12, scale, 96), height = MulDiv(28, scale, 96), width = MulDiv(160, scale, 96);
        MoveWindow(label_, pad, pad, std::max(1L, r.right - 2 * pad), height, TRUE);
        MoveWindow(text_, pad, 2 * pad + height, std::max(1L, r.right - 2 * pad),
            std::max(1L, r.bottom - 5 * pad - 3 * height), TRUE);
        int x = pad;
        for (int id : {kConfirm, kReject, kCancel, kClose}) {
            MoveWindow(GetDlgItem(hwnd_, id), x, r.bottom - height - pad, width, height, TRUE); x += width + pad;
        }
    }
    bool executable() const {
        return preview_ && preview_->planId && preview_->result.plan && !preview_->stale &&
            preview_->lifecycle == PlanLifecycle::Draft && preview_->result.resultStatus == PlanStatus::Complete;
    }
    void buttons() {
        EnableWindow(GetDlgItem(hwnd_, kConfirm), !task_.busy() && executable());
        EnableWindow(GetDlgItem(hwnd_, kReject), !task_.busy() && preview_ && preview_->planId &&
            preview_->lifecycle != PlanLifecycle::Applied && preview_->lifecycle != PlanLifecycle::Rejected);
        EnableWindow(GetDlgItem(hwnd_, kCancel), task_.busy() && generating_);
    }
    void command(int id) {
        if (id == kClose || id == IDCANCEL) { SendMessageW(hwnd_, WM_CLOSE, 0, 0); return; }
        if (id == kCancel && generating_) { task_.cancel(); SetWindowTextW(label_, L"正在取消，请稍候…"); return; }
        if (task_.busy() || !preview_ || !preview_->planId) return;
        if (id == kConfirm && executable()) {
            generating_ = false;
            task_.confirm(*preview_->planId, preview_->result.plan->baseContext.revision);
            SetWindowTextW(label_, L"正在校验并保存…");
        } else if (id == kReject) {
            generating_ = false; task_.reject(*preview_->planId); SetWindowTextW(label_, L"正在放弃方案…");
        }
        buttons();
    }
    void poll() {
        if (smoke_ && GetTickCount64() - started_ > 12000) { SendMessageW(hwnd_, WM_CLOSE, 0, 0); return; }
        if (auto result = task_.take()) {
            if (auto* error = std::get_if<ServiceError>(&result->value)) {
                SetWindowTextW(label_, L"操作失败；正式课表未接受该操作。");
                if (!smoke_) MessageBoxW(hwnd_, describe(*error).c_str(), L"智能排课", MB_OK | MB_ICONWARNING);
                if (preview_ && error->code == ErrorCode::StaleContext) preview_->stale = true;
                if (preview_) SetWindowTextW(text_, summary(*preview_).c_str());
                if (smoke_) { SendMessageW(hwnd_, WM_CLOSE, 0, 0); return; }
            } else if (auto* p = std::get_if<PlanPreview>(&result->value)) {
                preview_ = std::move(*p);
                SetWindowTextW(text_, summary(*preview_).c_str());
                SetWindowTextW(label_, L"请检查新增安排、罚分和解释。关闭窗口将放弃未确认的候选方案。");
                buttons();
                if (smoke_) {
                    const auto current = session_.repository().loadContext();
                    smokeResult_.previewPopulated = GetWindowTextLengthW(text_) > 100;
                    smokeResult_.generationPreservedSchedule = current.hasValue() && current.value().revision == before_.revision &&
                        current.value().currentEntries.size() == before_.currentEntries.size();
                    if (executable()) command(kConfirm); else SendMessageW(hwnd_, WM_CLOSE, 0, 0);
                }
            } else if (auto* receipt = std::get_if<CommitReceipt>(&result->value)) {
                preview_->lifecycle = PlanLifecycle::Applied; preview_->receipt = *receipt;
                SetWindowTextW(text_, summary(*preview_).c_str());
                SetWindowTextW(label_, L"方案已保存。正式课表已更新。");
                if (smoke_) {
                    const auto current = session_.repository().loadContext();
                    smokeResult_.confirmationSaved = current.hasValue() && current.value().revision == before_.revision + 1 &&
                        current.value().currentEntries.size() == before_.currentEntries.size() + receipt->insertedEntryIds.size() &&
                        !receipt->insertedEntryIds.empty();
                    SendMessageW(hwnd_, WM_CLOSE, 0, 0); return;
                }
            } else {
                if (preview_) preview_->lifecycle = PlanLifecycle::Rejected;
                if (preview_) SetWindowTextW(text_, summary(*preview_).c_str());
                SetWindowTextW(label_, L"已放弃候选方案，正式课表未改变。");
            }
            generating_ = false; buttons();
        } else if (task_.busy() && generating_) {
            const auto progress = task_.progress();
            const auto text = L"正在搜索… 节点 " + std::to_wstring(progress.nodesVisited) + L"，已排课时 " +
                std::to_wstring(progress.placedWeeklyPeriods) + L"，剩余 " + std::to_wstring(progress.remainingWeeklyPeriods);
            SetWindowTextW(label_, text.c_str()); buttons();
        }
    }
    LRESULT handle(UINT msg, WPARAM wp, LPARAM lp) {
        switch (msg) {
        case WM_CREATE: {
            label_ = CreateWindowW(L"STATIC", L"正在读取排课资料…", WS_CHILD | WS_VISIBLE, 0,0,0,0,hwnd_,nullptr,nullptr,nullptr);
            text_ = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
                0,0,0,0,hwnd_,nullptr,nullptr,nullptr);
            SendMessageW(text_, EM_SETLIMITTEXT, 0x7ffffffe, 0);
            const wchar_t* labels[] = {L"确认并保存", L"放弃方案", L"取消搜索", L"关闭"};
            int i = 0;
            for (int id : {kConfirm,kReject,kCancel,kClose})
                CreateWindowW(L"BUTTON", labels[i++], WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                    0,0,0,0,hwnd_,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),nullptr,nullptr);
            for (HWND child = GetWindow(hwnd_, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT))
                SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
            layout(); buttons(); return 0;
        }
        case WM_SIZE: layout(); return 0;
        case WM_GETMINMAXINFO: reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize = {760,480}; return 0;
        case WM_COMMAND: command(LOWORD(wp)); return 0;
        case WM_TIMER: poll(); return 0;
        case WM_CLOSE:
            KillTimer(hwnd_, 1); task_.close(); DestroyWindow(hwnd_); return 0;
        default: return DefWindowProcW(hwnd_, msg, wp, lp);
        }
    }
    Session& session_;
    bool smoke_, generating_ = true;
    PlanningTask task_;
    HWND hwnd_ = nullptr, owner_ = nullptr, label_ = nullptr, text_ = nullptr;
    std::optional<PlanPreview> preview_;
    ScheduleContext before_;
    ULONGLONG started_ = 0;
    PlanningSmokeResult smokeResult_;
};
PlanningRequest allCourses(const Session& session) {
    PlanningRequest request;
    for (const auto& course : session.context().courses) request.targetCourseIds.push_back(course.id());
    return request;
}
} // namespace

void showPlanning(HWND owner, Session& session) {
    session.reload();
    if (!session.configured() || session.context().courses.empty()) {
        MessageBoxW(owner, L"请先配置学期并添加教师、班级、教室和课程。", L"智能排课", MB_OK | MB_ICONINFORMATION); return;
    }
    FormField scope{L"排课范围", FieldKind::Choice, L""};
    scope.choices = {L"当前班级全部课程", L"所有班级全部课程"};
    for (const auto& course : session.context().courses) scope.choices.push_back(toWide(course.data().code + " " + course.data().name));
    std::vector<FormField> fields{scope};
    const auto integer = [](const wchar_t* label, int value, int min, int max) {
        return FormField{label, FieldKind::Integer, std::to_wstring(value), {}, 0, min, max};
    };
    fields.push_back(integer(L"节点预算",50000,1,10000000));
    fields.push_back(integer(L"时间预算（毫秒）",3000,1,60000));
    fields.push_back(integer(L"晚课罚分权重",3,0,10));
    fields.push_back(integer(L"日负荷罚分权重",2,0,10));
    fields.push_back(integer(L"连续教学罚分权重",2,0,10));
    fields.push_back(integer(L"班级空档罚分权重",1,0,10));
    fields.push_back(integer(L"教室空余罚分权重",1,0,10));
    if (!showForm(owner,L"智能补排：保留已有安排",fields)) return;
    PlanningRequest request;
    const auto selection = fields[0].selected;
    for (std::size_t i=0; i<session.context().courses.size(); ++i) {
        const auto& course = session.context().courses[i];
        if (selection == 1 || (selection == 0 && course.data().groupId == session.groupId()) || selection == i + 2)
            request.targetCourseIds.push_back(course.id());
    }
    request.budget.maxNodes = std::stoll(fields[1].value); request.budget.maxElapsedMs = std::stoll(fields[2].value);
    request.preferences = {std::stoi(fields[3].value),std::stoi(fields[4].value),std::stoi(fields[5].value),std::stoi(fields[6].value),std::stoi(fields[7].value)};
    PlanningWindow(session,false).run(owner,std::move(request));
}
void showSavedPlanning(HWND owner, Session& session) {
    std::vector<FormField> fields{{L"方案编号",FieldKind::Integer,L"1",{},0,1,2147483647}};
    if (showForm(owner,L"查看已存方案",fields)) PlanningWindow(session,false).run(owner,{},std::stoll(fields[0].value));
}
PlanningSmokeResult testPlanningUi(HWND owner, Session& session) {
    return PlanningWindow(session,true).run(owner,allCourses(session));
}
} // namespace smartschedule::desktop
