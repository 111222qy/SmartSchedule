#include "app/main_window.h"
#include <windowsx.h>
#include <algorithm>
#include <fstream>
#include <stdexcept>

namespace smartschedule::desktop {

MainWindow::MainWindow(ScheduleContext context, bool smokeTest, std::filesystem::path resultPath)
    : smokeTest_(smokeTest), resultPath_(std::move(resultPath)) {
    SYSTEMTIME now{};
    GetLocalTime(&now);
    state_.tt = makeViewData(context, 1, LocalDate(now.wYear, now.wMonth, now.wDay));
    state_.viewWeek = state_.tt.currentWeek;
}
bool MainWindow::hit(const D2D1_RECT_F& r, float x, float y) const noexcept {
    return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom;
}
int MainWindow::run(HINSTANCE instance, int showCommand) {
    constexpr auto className = L"SmartScheduleBaselineWindow";
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = windowProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = className;
    wc.style = CS_HREDRAW | CS_VREDRAW;
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        throw std::runtime_error("Window registration failed");
    const UINT dpi = GetDpiForSystem();
    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    const int width = std::min(MulDiv(980, dpi, 96), static_cast<int>(work.right - work.left - 24));
    const int height = std::min(MulDiv(840, dpi, 96), static_cast<int>(work.bottom - work.top - 24));
    hwnd_ = CreateWindowExW(0, className, L"SmartSchedule 智能课表 · 开发基线",
        WS_OVERLAPPEDWINDOW, work.left + 12, work.top + 12, width, height,
        nullptr, nullptr, instance, this);
    if (!hwnd_) throw std::runtime_error("Window creation or Direct2D initialization failed");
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
    try { return self->handleMessage(message, wParam, lParam); }
    catch (...) {
        self->exitCode_ = 1;
        PostMessageW(hwnd, WM_CLOSE, 0, 0);
        return message == WM_CREATE ? -1 : 0;
    }
}
void MainWindow::finishSmokeTest() {
    view_.Paint(state_);
    // Exercise the app's message handlers; this is not a manual pointer-input test.
    const auto click = [this](const D2D1_RECT_F& rect) {
        const float scale = static_cast<float>(GetDpiForWindow(hwnd_)) / 96.0f;
        const auto x = static_cast<short>((rect.left + rect.right) * 0.5f * scale);
        const auto y = static_cast<short>((rect.top + rect.bottom) * 0.5f * scale);
        handleMessage(WM_LBUTTONUP, 0, MAKELPARAM(x, y));
    };
    state_.viewWeek = 1;
    click(state_.layout.nextArrow);
    const bool nextWorked = state_.viewWeek == 2;
    click(state_.layout.prevArrow);
    const bool previousWorked = state_.viewWeek == 1;
    click(state_.layout.todayChip);
    const bool weekNavigationPassed = nextWorked && previousWorked && state_.viewWeek == state_.tt.currentWeek;
    state_.scroll = 0;
    handleMessage(WM_MOUSEWHEEL, MAKEWPARAM(0, static_cast<WORD>(-WHEEL_DELTA)), 0);
    const bool downWorked = state_.scroll == std::min(56, state_.maxScroll);
    handleMessage(WM_MOUSEWHEEL, MAKEWPARAM(0, WHEEL_DELTA), 0);
    const bool scrollPassed = downWorked && state_.scroll == 0;
    view_.Paint(state_);
    const bool success = view_.frameRendered() && view_.backgroundLoaded() && weekNavigationPassed && scrollPassed;
    exitCode_ = success ? 0 : 1;
    if (!resultPath_.empty()) {
        const auto activeEntries = std::count_if(state_.tt.items.begin(), state_.tt.items.end(),
            [this](const CourseViewItem& item) { return item.ActiveOn(state_.viewWeek); });
        std::ofstream output(resultPath_);
        output << "{\"schemaVersion\":1,\"frameRendered\":"
               << (view_.frameRendered() ? "true" : "false")
               << ",\"backgroundLoaded\":" << (view_.backgroundLoaded() ? "true" : "false")
               << ",\"loadedEntries\":" << state_.tt.items.size()
               << ",\"activeWeekEntries\":" << activeEntries
               << ",\"weekNavigationPassed\":" << (weekNavigationPassed ? "true" : "false")
               << ",\"scrollPassed\":" << (scrollPassed ? "true" : "false") << "}\n";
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
        state_.scroll = std::clamp(state_.scroll - GET_WHEEL_DELTA_WPARAM(wParam) / WHEEL_DELTA * 56,
                                    0, state_.maxScroll);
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
        const bool clickable = state_.hoverPrev || state_.hoverNext || state_.hoverToday || state_.hoverButton == 1;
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
    case WM_LBUTTONUP: {
        const float x = view_.PxToDip(GET_X_LPARAM(lParam));
        const float y = view_.PxToDip(GET_Y_LPARAM(lParam));
        if (hit(state_.layout.prevArrow, x, y)) state_.viewWeek = std::max(1, state_.viewWeek - 1);
        else if (hit(state_.layout.nextArrow, x, y)) state_.viewWeek = std::min(state_.tt.totalWeeks, state_.viewWeek + 1);
        else if (hit(state_.layout.todayChip, x, y)) state_.viewWeek = state_.tt.currentWeek;
        else if (hit(state_.buttons[1].rect, x, y))
            MessageBoxW(hwnd_, L"使用箭头切换周次，滚轮浏览课表。\n当前显示示例课表，课程管理与智能排课接入后开放。",
                        L"使用说明", MB_OK | MB_ICONINFORMATION);
        InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    }
    case WM_TIMER:
        if (smokeTest_ && wParam == 1) { KillTimer(hwnd_, 1); finishSmokeTest(); }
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
