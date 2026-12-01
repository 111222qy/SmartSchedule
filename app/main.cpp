// SmartSchedule 桌面端入口：创建窗口、处理消息、分发交互。

#include <windows.h>
#include <windowsx.h>

#include <string>

#include "editor.h"
#include "ui.h"

namespace {

AppState g_state;
Renderer g_renderer;
HWND g_hwnd = nullptr;
bool g_tracking = false;

std::wstring GetExeDir() {
    wchar_t path[MAX_PATH] = {};
    const DWORD len = GetModuleFileNameW(nullptr, path, MAX_PATH);
    std::wstring dir(path, len);
    const std::size_t pos = dir.find_last_of(L"\\/");
    if (pos != std::wstring::npos) {
        dir.erase(pos);
    }
    return dir;
}

bool HitTest(const D2D1_RECT_F& rect, float x, float y) {
    return x >= rect.left && x <= rect.right && y >= rect.top && y <= rect.bottom;
}

void EditExisting(int index) {
    if (index < 0 || index >= static_cast<int>(g_state.tt.items.size())) {
        return;
    }
    CourseItem edited;
    bool deleted = false;
    if (ShowCourseEditor(g_hwnd, g_state.tt.items[index], false, edited, deleted)) {
        g_state.tt.items[index] = edited;
        SaveTimetable(g_state);
    } else if (deleted) {
        g_state.tt.items.erase(g_state.tt.items.begin() + index);
        SaveTimetable(g_state);
    }
    InvalidateRect(g_hwnd, nullptr, FALSE);
}

void AddCourse(int day, int period) {
    CourseItem item;
    item.day = day;
    item.period = period;
    item.span = 2;
    item.color = static_cast<int>(g_state.tt.items.size()) % 6;

    CourseItem created;
    bool deleted = false;
    if (ShowCourseEditor(g_hwnd, item, true, created, deleted)) {
        g_state.tt.items.push_back(created);
        SaveTimetable(g_state);
    }
    InvalidateRect(g_hwnd, nullptr, FALSE);
}

// 「编辑课表」按钮：优先编辑鼠标所指的课程，否则在所指格子新增。
void OnEditButton(float x, float y) {
    const int index = g_renderer.ItemAt(g_state, x, y);
    if (index >= 0) {
        EditExisting(index);
        return;
    }
    int day = 1;
    int period = 1;
    if (g_renderer.CellAt(g_state, x, y, day, period)) {
        AddCourse(day, period);
    } else {
        AddCourse(1, 1);
    }
}

void OnExport() {
    std::wstring path;
    if (ExportWeekCsv(g_state, path)) {
        const std::wstring message = L"已导出到：\n" + path;
        MessageBoxW(g_hwnd, message.c_str(), L"导出成功", MB_OK | MB_ICONINFORMATION);
    } else {
        MessageBoxW(g_hwnd, L"导出失败，请检查程序目录是否可写。", L"导出失败",
                    MB_OK | MB_ICONERROR);
    }
}

int ButtonAt(float x, float y) {
    for (int i = 0; i < 2; ++i) {
        if (g_state.buttons[i].enabled && HitTest(g_state.buttons[i].rect, x, y)) {
            return i;
        }
    }
    return -1;
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case WM_CREATE: {
            g_hwnd = hwnd;
            if (!g_renderer.Init(hwnd)) {
                MessageBoxW(hwnd, L"Direct2D 初始化失败，程序无法启动。", L"启动失败",
                            MB_OK | MB_ICONERROR);
                return -1;
            }
            InitTimetable(g_state, GetExeDir());
            return 0;
        }

        case WM_SIZE:
            g_renderer.Resize();
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;

        case WM_GETMINMAXINFO: {
            MINMAXINFO* info = reinterpret_cast<MINMAXINFO*>(lParam);
            info->ptMinTrackSize.x = 900;
            info->ptMinTrackSize.y = 620;
            return 0;
        }

        case WM_DPICHANGED: {
            const RECT* suggested = reinterpret_cast<const RECT*>(lParam);
            SetWindowPos(hwnd, nullptr, suggested->left, suggested->top,
                         suggested->right - suggested->left, suggested->bottom - suggested->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            g_renderer.Resize();
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT ps = {};
            BeginPaint(hwnd, &ps);
            g_renderer.Paint(g_state);
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_MOUSEWHEEL: {
            const int delta = GET_WHEEL_DELTA_WPARAM(wParam);
            g_state.scroll -= (delta / WHEEL_DELTA) * 56;
            if (g_state.scroll < 0) {
                g_state.scroll = 0;
            }
            if (g_state.scroll > g_state.maxScroll) {
                g_state.scroll = g_state.maxScroll;
            }
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }

        case WM_MOUSEMOVE: {
            const float x = g_renderer.PxToDip(GET_X_LPARAM(lParam));
            const float y = g_renderer.PxToDip(GET_Y_LPARAM(lParam));

            if (!g_tracking) {
                TRACKMOUSEEVENT track = {};
                track.cbSize = sizeof(track);
                track.dwFlags = TME_LEAVE;
                track.hwndTrack = hwnd;
                TrackMouseEvent(&track);
                g_tracking = true;
            }

            const int button = ButtonAt(x, y);
            const int item = g_renderer.ItemAt(g_state, x, y);
            const bool prev = HitTest(g_state.layout.prevArrow, x, y);
            const bool next = HitTest(g_state.layout.nextArrow, x, y);
            const bool today = HitTest(g_state.layout.todayChip, x, y);

            const bool changed = button != g_state.hoverButton || item != g_state.hoverItem ||
                                 prev != g_state.hoverPrev || next != g_state.hoverNext ||
                                 today != g_state.hoverToday;
            g_state.hoverButton = button;
            g_state.hoverItem = item;
            g_state.hoverPrev = prev;
            g_state.hoverNext = next;
            g_state.hoverToday = today;

            if (changed) {
                InvalidateRect(hwnd, nullptr, FALSE);
            }

            const bool clickable = button >= 0 || item >= 0 || prev || next || today;
            SetCursor(LoadCursorW(nullptr, clickable ? IDC_HAND : IDC_ARROW));
            return 0;
        }

        case WM_MOUSELEAVE: {
            g_tracking = false;
            g_state.hoverButton = -1;
            g_state.hoverItem = -1;
            g_state.hoverPrev = false;
            g_state.hoverNext = false;
            g_state.hoverToday = false;
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }

        case WM_LBUTTONDOWN: {
            const float x = g_renderer.PxToDip(GET_X_LPARAM(lParam));
            const float y = g_renderer.PxToDip(GET_Y_LPARAM(lParam));
            g_state.pressedButton = ButtonAt(x, y);
            return 0;
        }

        case WM_LBUTTONUP: {
            const float x = g_renderer.PxToDip(GET_X_LPARAM(lParam));
            const float y = g_renderer.PxToDip(GET_Y_LPARAM(lParam));

            const int button = ButtonAt(x, y);
            if (button >= 0 && button == g_state.pressedButton) {
                if (button == 0) {
                    OnEditButton(x, y);
                } else {
                    OnExport();
                }
                g_state.pressedButton = -1;
                return 0;
            }
            g_state.pressedButton = -1;

            if (HitTest(g_state.layout.prevArrow, x, y)) {
                if (g_state.viewWeek > 1) {
                    --g_state.viewWeek;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            }
            if (HitTest(g_state.layout.nextArrow, x, y)) {
                if (g_state.viewWeek < g_state.tt.totalWeeks) {
                    ++g_state.viewWeek;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            }
            if (HitTest(g_state.layout.todayChip, x, y)) {
                g_state.viewWeek = g_state.tt.currentWeek;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }

            const int index = g_renderer.ItemAt(g_state, x, y);
            if (index >= 0) {
                EditExisting(index);
                return 0;
            }

            int day = 0;
            int period = 0;
            if (g_renderer.CellAt(g_state, x, y, day, period)) {
                AddCourse(day, period);
            }
            return 0;
        }

        case WM_SETCURSOR:
            if (LOWORD(lParam) == HTCLIENT) {
                return TRUE;
            }
            break;

        case WM_DESTROY:
            g_renderer.Shutdown();
            CoUninitialize();
            PostQuitMessage(0);
            return 0;

        default:
            break;
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int showCommand) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = L"SmartScheduleWindow";
    if (!RegisterClassExW(&wc)) {
        return 0;
    }

    const UINT dpi = GetDpiForSystem();
    int width = MulDiv(940, dpi, 96);
    int height = MulDiv(860, dpi, 96);

    // 不超出桌面工作区，避免被任务栏挡住
    RECT workArea = {};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
    const int maxW = workArea.right - workArea.left - 24;
    const int maxH = workArea.bottom - workArea.top - 24;
    if (width > maxW) {
        width = maxW;
    }
    if (height > maxH) {
        height = maxH;
    }

    RECT rect = {0, 0, width, height};
    AdjustWindowRectExForDpi(&rect, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi);

    // 连标题栏一起限制，保证整个窗口都落在工作区内
    const int frameW = rect.right - rect.left;
    const int frameH = rect.bottom - rect.top;
    if (frameW > maxW) {
        rect.right = rect.left + maxW;
    }
    if (frameH > maxH) {
        rect.bottom = rect.top + maxH;
    }

    const int finalW = rect.right - rect.left;
    const int finalH = rect.bottom - rect.top;
    const int posX = workArea.left + ((workArea.right - workArea.left) - finalW) / 2;
    const int posY = workArea.top + ((workArea.bottom - workArea.top) - finalH) / 2;

    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"SmartSchedule 我的课表",
                                WS_OVERLAPPEDWINDOW, posX, posY, finalW, finalH, nullptr, nullptr,
                                instance, nullptr);

    if (hwnd == nullptr) {
        return 0;
    }

    ShowWindow(hwnd, showCommand);
    UpdateWindow(hwnd);

    MSG msg = {};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return static_cast<int>(msg.wParam);
}
