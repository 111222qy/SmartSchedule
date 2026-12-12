// Adapted from origin/szm 6c21b7e; rendering only.
// 界面层：Win32 + Direct2D 自绘的课表窗口。

#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>

#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>

#include <string>
#include <vector>

#include "app/preview/view_data.h"

namespace smartschedule::desktop {

struct ToolButton {
    D2D1_RECT_F rect;
    const wchar_t* label;
    bool primary;
    bool enabled;
    int id;
};

// 网格与各区域的几何信息，绘制和命中检测共用。
struct LayoutInfo {
    D2D1_RECT_F weekHeader = {};
    D2D1_RECT_F dayHeader = {};
    D2D1_RECT_F gridView = {};
    D2D1_RECT_F prevArrow = {};
    D2D1_RECT_F nextArrow = {};
    D2D1_RECT_F todayChip = {};
    float gridX = 0.0f;
    float rowsTop = 0.0f;
    float timeColW = 58.0f;
    float colW = 84.0f;
    float rowH = 48.0f;
    int visibleRows = 10;
};

struct TimetableViewState {
    TimetableViewData tt;
    std::wstring emptyHint;

    int viewWeek = 1;
    int scroll = 0;
    int maxScroll = 0;

    int hoverItem = -1;
    int pressedItem = -1;
    int hoverButton = -1;
    int pressedButton = -1;
    bool hoverPrev = false;
    bool hoverNext = false;
    bool hoverToday = false;

    ToolButton buttons[2] = {};
    LayoutInfo layout;
};

class TimetableView {
public:
    TimetableView() = default;
    ~TimetableView() { Shutdown(); }
    TimetableView(const TimetableView&) = delete;
    TimetableView& operator=(const TimetableView&) = delete;
    bool Init(HWND hwnd);
    void Shutdown();
    void Resize();
    void Paint(TimetableViewState& state);

    float WidthDip() const { return widthDip_; }
    float HeightDip() const { return heightDip_; }
    float PxToDip(int px) const;
    bool frameRendered() const noexcept { return frameRendered_; }
    bool backgroundLoaded() const noexcept { return background_ != nullptr; }

    // 命中检测：返回课程在 items 中的下标，未命中返回 -1。
    int ItemAt(const TimetableViewState& state, float x, float y) const;

    // 命中检测：命中格子返回 true，并给出星期与节次。
    bool CellAt(const TimetableViewState& state, float x, float y, int& day, int& period) const;

private:
    bool LoadBackground();
    void DrawBackground();
    void DrawToolbar(TimetableViewState& state);
    void DrawSidebar(TimetableViewState& state);
    void DrawWeekHeader(TimetableViewState& state);
    void DrawGrid(TimetableViewState& state);
    void DrawStatusBar(TimetableViewState& state);
    void DrawScrollbar(TimetableViewState& state);

    HWND hwnd_ = nullptr;
    ID2D1Factory* d2d_ = nullptr;
    ID2D1HwndRenderTarget* rt_ = nullptr;
    IDWriteFactory* dwrite_ = nullptr;
    ID2D1Bitmap* background_ = nullptr;

    IDWriteTextFormat* fmtTitle_ = nullptr;
    IDWriteTextFormat* fmtBody_ = nullptr;
    IDWriteTextFormat* fmtSmall_ = nullptr;
    IDWriteTextFormat* fmtTiny_ = nullptr;
    IDWriteTextFormat* fmtCard_ = nullptr;
    IDWriteTextFormat* fmtWeek_ = nullptr;

    float widthDip_ = 0.0f;
    float heightDip_ = 0.0f;
    float dpiX_ = 96.0f;
    float dpiY_ = 96.0f;
    bool frameRendered_ = false;
};

}  // namespace smartschedule::desktop
