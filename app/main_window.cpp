#include "app/main_window.h"

#include "app/text.h"
#include "app/ui/editors.h"
#include "app/ui/planning_dialog.h"
#include <windowsx.h>

#include <algorithm>
#include <fstream>
#include <stdexcept>
#include <utility>

namespace smartschedule::desktop {
namespace {

enum : UINT {
    kMenuSemester = 1001,
    kMenuTeachers,
    kMenuGroups,
    kMenuClassrooms,
    kMenuCourses,
    kMenuAddEntry,
    kMenuManageEntries,
    kMenuExport,
    kMenuHelp,
    kMenuPlan,
    kMenuSavedPlan,
    kMenuGroupBase = 3000
};

const wchar_t* const kWindowTitle = L"SmartSchedule 智能课表";

}  // namespace

MainWindow::MainWindow(Session& session, bool smokeTest, std::filesystem::path resultPath)
    : session_(session), smokeTest_(smokeTest), resultPath_(std::move(resultPath)) {
    refreshWeekData(true);
}

bool MainWindow::hit(const D2D1_RECT_F& rect, float x, float y) const noexcept {
    return x >= rect.left && x <= rect.right && y >= rect.top && y <= rect.bottom;
}

void MainWindow::refreshWeekData(bool firstLoad) {
    SYSTEMTIME now{};
    GetLocalTime(&now);
    const LocalDate today(now.wYear, now.wMonth, now.wDay);

    TimetableViewData data;
    int currentWeek = 1;
    if (session_.configured()) {
        const SemesterSettings& semester = *session_.context().semester;
        data.totalWeeks = semester.totalWeeks();
        currentWeek = semester.weekFor(today);
    }
    if (session_.configured() && session_.groupId() != 0) {
        try {
            data = makeViewData(session_.context(), session_.groupId(), today);
        } catch (const std::exception&) {
            data = TimetableViewData{};
        }
    }
    state_.tt = data;
    state_.tt.currentWeek = currentWeek;
    if (!session_.configured()) {
        state_.tt.startYear = 0;
        state_.tt.totalWeeks = 0;
        state_.emptyHint = L"尚未配置学期：请使用“资料 → 学期设置”创建学期与允许排课的时段。";
    } else if (session_.context().groups.empty()) {
        state_.emptyHint = L"还没有班级：请使用“资料 → 班级管理”添加班级。";
    } else {
        state_.emptyHint.clear();
    }
    if (firstLoad) state_.viewWeek = currentWeek;
    state_.viewWeek = std::clamp(state_.viewWeek, 1, std::max(1, state_.tt.totalWeeks));
    state_.scroll = 0;
    state_.maxScroll = 0;
    state_.hoverItem = -1;
}

void MainWindow::rebuildGroupMenu() {
    if (groupMenu_ == nullptr) return;
    while (GetMenuItemCount(groupMenu_) > 0) DeleteMenu(groupMenu_, 0, MF_BYPOSITION);
    const auto& groups = session_.context().groups;
    if (groups.empty()) {
        AppendMenuW(groupMenu_, MF_STRING | MF_GRAYED, kMenuGroupBase, L"（暂无班级）");
        return;
    }
    for (std::size_t index = 0; index < groups.size(); ++index) {
        const std::wstring label = toWide(groups[index].data().code) + L" " + toWide(groups[index].data().name);
        const UINT flags = MF_STRING | (groups[index].id() == session_.groupId() ? MF_CHECKED : 0);
        AppendMenuW(groupMenu_, flags, kMenuGroupBase + index, label.c_str());
    }
}

void MainWindow::reloadAll() {
    if (!session_.reload()) showSessionError(hwnd_, session_);
    rebuildGroupMenu();
    refreshWeekData(false);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::showHelp() {
    const std::wstring text =
        L"课表窗口：箭头切换周次，滚轮滚动，点空白格子新增安排，点课程卡片管理安排。\n\n"
        L"资料菜单：学期设置、教师、班级、教室、课程管理。所有数据保存在 SQLite 数据库中。\n\n"
        L"排课菜单：新增安排、安排管理、智能补排、查看已存方案、导出本周 CSV。\n\n"
        L"智能补排保留已有安排，后台生成候选并显示评分和解释；仅完整且未过期的方案可以确认保存。"
        L"取消搜索或关闭预览会放弃未确认的方案；已经确认保存的结果会保留。\n\n"
        L"冲突会以 H03（教师）、H04（班级）、H05（教室）、H07（容量/类型）、H08（不可用时间）、"
        L"H09（周课时）等编号提示，被拒绝的修改不会写入数据库。";
    MessageBoxW(hwnd_, text.c_str(), L"使用说明", MB_OK | MB_ICONINFORMATION);
}

void MainWindow::buildMenu() {
    HMENU bar = CreateMenu();

    HMENU catalog = CreatePopupMenu();
    AppendMenuW(catalog, MF_STRING, kMenuSemester, L"学期设置(&T)…");
    AppendMenuW(catalog, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(catalog, MF_STRING, kMenuTeachers, L"教师管理(&E)…");
    AppendMenuW(catalog, MF_STRING, kMenuGroups, L"班级管理(&G)…");
    AppendMenuW(catalog, MF_STRING, kMenuClassrooms, L"教室管理(&R)…");
    AppendMenuW(catalog, MF_STRING, kMenuCourses, L"课程管理(&C)…");
    AppendMenuW(bar, MF_POPUP, reinterpret_cast<UINT_PTR>(catalog), L"资料(&D)");

    groupMenu_ = CreatePopupMenu();
    AppendMenuW(bar, MF_POPUP, reinterpret_cast<UINT_PTR>(groupMenu_), L"班级(&G)");
    rebuildGroupMenu();

    HMENU schedule = CreatePopupMenu();
    AppendMenuW(schedule, MF_STRING, kMenuAddEntry, L"新增安排(&A)…");
    AppendMenuW(schedule, MF_STRING, kMenuManageEntries, L"安排管理(&M)…");
    AppendMenuW(schedule, MF_STRING, kMenuPlan, L"智能补排(&P)…");
    AppendMenuW(schedule, MF_STRING, kMenuSavedPlan, L"查看已存方案(&V)…");
    AppendMenuW(schedule, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(schedule, MF_STRING, kMenuExport, L"导出本周课表(&E)…");
    AppendMenuW(bar, MF_POPUP, reinterpret_cast<UINT_PTR>(schedule), L"排课(&S)");

    HMENU help = CreatePopupMenu();
    AppendMenuW(help, MF_STRING, kMenuHelp, L"使用说明(&H)");
    AppendMenuW(bar, MF_POPUP, reinterpret_cast<UINT_PTR>(help), L"帮助(&P)");

    SetMenu(hwnd_, bar);
}

int MainWindow::run(HINSTANCE instance, int showCommand) {
    constexpr auto className = L"SmartScheduleWindow";
    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.lpfnWndProc = windowProc;
    windowClass.hInstance = instance;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.lpszClassName = className;
    windowClass.style = CS_HREDRAW | CS_VREDRAW;
    if (!RegisterClassExW(&windowClass) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        throw std::runtime_error("Window registration failed");
    const UINT dpi = GetDpiForSystem();
    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    const int width = std::min(MulDiv(1080, dpi, 96), static_cast<int>(work.right - work.left - 24));
    const int height = std::min(MulDiv(860, dpi, 96), static_cast<int>(work.bottom - work.top - 24));
    hwnd_ = CreateWindowExW(0, className, kWindowTitle, WS_OVERLAPPEDWINDOW, work.left + 12, work.top + 12,
                            width, height, nullptr, nullptr, instance, this);
    if (!hwnd_) throw std::runtime_error("Window creation or Direct2D initialization failed");
    buildMenu();
    ShowWindow(hwnd_, showCommand);
    UpdateWindow(hwnd_);
    if (smokeTest_) SetTimer(hwnd_, 1, 800, nullptr);
    MSG message{};
    int status;
    while ((status = GetMessageW(&message, nullptr, 0, 0)) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return status == -1 ? 1 : static_cast<int>(message.wParam);
}

LRESULT CALLBACK MainWindow::windowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    MainWindow* self = reinterpret_cast<MainWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<MainWindow*>(create->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    if (!self) return DefWindowProcW(hwnd, message, wParam, lParam);
    // No C++ exception may unwind through the Win32 callback boundary.
    try {
        return self->handleMessage(message, wParam, lParam);
    } catch (...) {
        self->exitCode_ = 1;
        PostMessageW(hwnd, WM_CLOSE, 0, 0);
        return message == WM_CREATE ? -1 : 0;
    }
}

void MainWindow::finishSmokeTest() {
    view_.Paint(state_);
    const auto click = [this](const D2D1_RECT_F& rect) {
        const float scale = static_cast<float>(GetDpiForWindow(hwnd_)) / 96.0f;
        const auto x = static_cast<short>((rect.left + rect.right) * 0.5f * scale);
        const auto y = static_cast<short>((rect.top + rect.bottom) * 0.5f * scale);
        handleMessage(WM_LBUTTONUP, 0, MAKELPARAM(x, y));
    };
    const int homeWeek = state_.tt.currentWeek;
    state_.viewWeek = 1;
    click(state_.layout.nextArrow);
    const bool nextWorked = state_.viewWeek == 2;
    click(state_.layout.prevArrow);
    const bool previousWorked = state_.viewWeek == 1;
    click(state_.layout.todayChip);
    const bool weekNavigationPassed =
        nextWorked && previousWorked &&
        state_.viewWeek == std::clamp(homeWeek, 1, std::max(1, state_.tt.totalWeeks));
    state_.scroll = 0;
    handleMessage(WM_MOUSEWHEEL, MAKEWPARAM(0, static_cast<WORD>(-WHEEL_DELTA)), 0);
    const bool downWorked = state_.scroll == std::min(56, state_.maxScroll);
    handleMessage(WM_MOUSEWHEEL, MAKEWPARAM(0, static_cast<WORD>(WHEEL_DELTA)), 0);
    const bool scrollPassed = downWorked && state_.scroll == 0;
    view_.Paint(state_);

    const auto loadedEntries = state_.tt.items.size();
    const auto activeEntries = std::count_if(state_.tt.items.begin(), state_.tt.items.end(),
                                             [this](const CourseViewItem& item) {
                                                 return item.ActiveOn(state_.viewWeek);
                                             });
    bool exportPassed = false;
    if (!resultPath_.empty()) {
        const std::filesystem::path csvPath = resultPath_.parent_path() / "smoke-export.csv";
        if (session_.exportWeek(state_.viewWeek, csvPath)) {
            std::error_code error;
            exportPassed = std::filesystem::exists(csvPath, error) &&
                           std::filesystem::file_size(csvPath, error) > 0;
        }
    }
    bool groupSwitchPassed = true;
    if (session_.context().groups.size() > 1) {
        const EntityId original = session_.groupId();
        session_.selectGroup(session_.context().groups[1].id());
        refreshWeekData(false);
        groupSwitchPassed = session_.groupId() != original && state_.tt.groupName.size() > 0;
        session_.selectGroup(original);
        refreshWeekData(false);
    }

    const auto planning = testPlanningUi(hwnd_, session_);
    reloadAll();
    const bool success = view_.frameRendered() && view_.backgroundLoaded() && weekNavigationPassed &&
                         scrollPassed && groupSwitchPassed && !session_.context().groups.empty() && exportPassed &&
                         planning.previewPopulated && planning.generationPreservedSchedule && planning.confirmationSaved;
    exitCode_ = success ? 0 : 1;
    if (!resultPath_.empty()) {
        std::ofstream output(resultPath_);
        output << "{\"smokeFormatVersion\":3,\"schemaVersion\":" << session_.repository().database().schemaVersion()
               << ",\"planningPreviewPopulated\":" << (planning.previewPopulated ? "true" : "false")
               << ",\"generationPreservedSchedule\":" << (planning.generationPreservedSchedule ? "true" : "false")
               << ",\"confirmationSaved\":" << (planning.confirmationSaved ? "true" : "false")
               << ",\"frameRendered\":" << (view_.frameRendered() ? "true" : "false")
               << ",\"backgroundLoaded\":" << (view_.backgroundLoaded() ? "true" : "false")
               << ",\"loadedEntries\":" << loadedEntries << ",\"activeWeekEntries\":" << activeEntries
               << ",\"weekNavigationPassed\":" << (weekNavigationPassed ? "true" : "false")
               << ",\"scrollPassed\":" << (scrollPassed ? "true" : "false")
               << ",\"exportPassed\":" << (exportPassed ? "true" : "false")
               << ",\"groupSwitchPassed\":" << (groupSwitchPassed ? "true" : "false")
               << ",\"groups\":" << session_.context().groups.size()
               << ",\"revision\":" << session_.revision() << "}\n";
        if (!output) exitCode_ = 1;
    }
    DestroyWindow(hwnd_);
}

LRESULT MainWindow::handleMessage(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_CREATE:
        return view_.Init(hwnd_) ? 0 : -1;
    case WM_SIZE:
        view_.Resize();
        InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    case WM_GETMINMAXINFO: {
        auto* info = reinterpret_cast<MINMAXINFO*>(lParam);
        info->ptMinTrackSize = {900, 620};
        return 0;
    }
    case WM_DPICHANGED: {
        const auto* rect = reinterpret_cast<const RECT*>(lParam);
        SetWindowPos(hwnd_, nullptr, rect->left, rect->top, rect->right - rect->left,
                     rect->bottom - rect->top, SWP_NOZORDER | SWP_NOACTIVATE);
        view_.Resize();
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        BeginPaint(hwnd_, &ps);
        view_.Paint(state_);
        EndPaint(hwnd_, &ps);
        return 0;
    }
    case WM_MOUSEWHEEL:
        state_.scroll = std::clamp(state_.scroll - GET_WHEEL_DELTA_WPARAM(wParam) / WHEEL_DELTA * 56, 0,
                                   state_.maxScroll);
        InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    case WM_MOUSEMOVE: {
        const float x = view_.PxToDip(GET_X_LPARAM(lParam));
        const float y = view_.PxToDip(GET_Y_LPARAM(lParam));
        if (!tracking_) {
            TRACKMOUSEEVENT track{sizeof(TRACKMOUSEEVENT), TME_LEAVE, hwnd_, 0};
            TrackMouseEvent(&track);
            tracking_ = true;
        }
        state_.hoverPrev = hit(state_.layout.prevArrow, x, y);
        state_.hoverNext = hit(state_.layout.nextArrow, x, y);
        state_.hoverToday = hit(state_.layout.todayChip, x, y);
        state_.hoverItem = view_.ItemAt(state_, x, y);
        state_.hoverButton = hit(state_.buttons[1].rect, x, y) ? 1 : -1;
        const bool clickable =
            state_.hoverPrev || state_.hoverNext || state_.hoverToday || state_.hoverButton == 1 ||
            state_.hoverItem >= 0;
        SetCursor(LoadCursorW(nullptr, clickable ? IDC_HAND : IDC_ARROW));
        InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    }
    case WM_MOUSELEAVE:
        tracking_ = false;
        state_.hoverPrev = state_.hoverNext = state_.hoverToday = false;
        state_.hoverItem = state_.hoverButton = -1;
        InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    case WM_COMMAND: {
        const UINT id = LOWORD(wParam);
        if (id >= kMenuGroupBase) {
            const std::size_t index = id - kMenuGroupBase;
            if (index < session_.context().groups.size()) {
                session_.selectGroup(session_.context().groups[index].id());
                rebuildGroupMenu();
                refreshWeekData(false);
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }
        switch (id) {
        case kMenuSemester: editSemester(hwnd_, session_); reloadAll(); return 0;
        case kMenuTeachers: manageTeachers(hwnd_, session_); reloadAll(); return 0;
        case kMenuGroups: manageGroups(hwnd_, session_); reloadAll(); return 0;
        case kMenuClassrooms: manageClassrooms(hwnd_, session_); reloadAll(); return 0;
        case kMenuCourses: manageCourses(hwnd_, session_); reloadAll(); return 0;
        case kMenuAddEntry: addEntry(hwnd_, session_, 1, 1); reloadAll(); return 0;
        case kMenuManageEntries: manageEntries(hwnd_, session_); reloadAll(); return 0;
        case kMenuExport: exportWeekCsv(hwnd_, session_, state_.viewWeek); return 0;
        case kMenuHelp: showHelp(); return 0;
        case kMenuPlan: showPlanning(hwnd_, session_); reloadAll(); return 0;
        case kMenuSavedPlan: showSavedPlanning(hwnd_, session_); reloadAll(); return 0;
        default: return 0;
        }
    }
    case WM_LBUTTONUP: {
        const float x = view_.PxToDip(GET_X_LPARAM(lParam));
        const float y = view_.PxToDip(GET_Y_LPARAM(lParam));
        if (hit(state_.layout.prevArrow, x, y)) {
            state_.viewWeek = std::max(1, state_.viewWeek - 1);
        } else if (hit(state_.layout.nextArrow, x, y)) {
            state_.viewWeek = std::min(std::max(1, state_.tt.totalWeeks), state_.viewWeek + 1);
        } else if (hit(state_.layout.todayChip, x, y)) {
            state_.viewWeek = state_.tt.currentWeek;
        } else if (hit(state_.buttons[1].rect, x, y)) {
            showHelp();
        } else if (view_.ItemAt(state_, x, y) >= 0) {
            manageEntries(hwnd_, session_);
            reloadAll();
        } else {
            int weekday = 0, period = 0;
            if (view_.CellAt(state_, x, y, weekday, period)) {
                if (addEntry(hwnd_, session_, weekday, period)) reloadAll();
            }
        }
        InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    }
    case WM_TIMER:
        if (smokeTest_ && wParam == 1) {
            KillTimer(hwnd_, 1);
            finishSmokeTest();
        }
        return 0;
    case WM_CLOSE:
        DestroyWindow(hwnd_);
        return 0;
    case WM_DESTROY:
        view_.Shutdown();
        PostQuitMessage(exitCode_);
        return 0;
    default: return DefWindowProcW(hwnd_, message, wParam, lParam);
    }
}

}  // namespace smartschedule::desktop
