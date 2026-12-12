#pragma once

#include "app/preview/timetable_view.h"
#include "app/session.h"

#include <filesystem>
#include <string>

namespace smartschedule::desktop {

class MainWindow {
public:
    MainWindow(Session& session, bool smokeTest, std::filesystem::path resultPath);
    int run(HINSTANCE instance, int showCommand);
private:
    static LRESULT CALLBACK windowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT handleMessage(UINT message, WPARAM wParam, LPARAM lParam);
    bool hit(const D2D1_RECT_F& rect, float x, float y) const noexcept;
    void buildMenu();
    void rebuildGroupMenu();
    void refreshWeekData(bool firstLoad);
    void reloadAll();
    void finishSmokeTest();
    void showHelp();

    HWND hwnd_ = nullptr;
    HMENU groupMenu_ = nullptr;
    Session& session_;
    TimetableView view_;
    TimetableViewState state_;
    bool tracking_ = false;
    bool smokeTest_;
    std::filesystem::path resultPath_;
    int exitCode_ = 0;
};

}  // namespace smartschedule::desktop
