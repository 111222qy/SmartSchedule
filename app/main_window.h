#pragma once

#include "app/preview/timetable_view.h"
#include <filesystem>

namespace smartschedule::desktop {

class MainWindow {
public:
    MainWindow(ScheduleContext context, bool smokeTest, std::filesystem::path resultPath);
    int run(HINSTANCE instance, int showCommand);
private:
    static LRESULT CALLBACK windowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT handleMessage(UINT message, WPARAM wParam, LPARAM lParam);
    bool hit(const D2D1_RECT_F& rect, float x, float y) const noexcept;
    void finishSmokeTest();
    HWND hwnd_ = nullptr;
    TimetableView view_;
    TimetableViewState state_;
    bool tracking_ = false;
    bool smokeTest_;
    std::filesystem::path resultPath_;
    int exitCode_ = 0;
};

}  // namespace smartschedule::desktop
