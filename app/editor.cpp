#include "editor.h"

#include <gdiplus.h>
#include <windowsx.h>

#include <string>
#include <vector>

#pragma comment(lib, "gdiplus.lib")

using namespace Gdiplus;

namespace {

const int kIdOk = 1;
const int kIdCancel = 2;
const int kIdDelete = 3;
const int kIdColorBase = 200;

const int kCtrlName = 101;
const int kCtrlTeacher = 102;
const int kCtrlRoom = 103;

const wchar_t* kClassName = L"SmartScheduleEditor";
const wchar_t* kPopupClass = L"SmartScheduleSelect";

const int kClientW = 452;
const int kClientH = 410;
const float kFieldH = 28.0f;
const float kItemH = 26.0f;

// 与课表卡片一致的配色。
const COLORREF kSwatches[6] = {
    RGB(0x9B, 0xA3, 0xC7), RGB(0x8F, 0xA9, 0xBE), RGB(0x93, 0xB3, 0xA4),
    RGB(0xBF, 0xA8, 0x8E), RGB(0xC2, 0x9A, 0xA6), RGB(0x97, 0xA1, 0xAE)};

HFONT g_font = nullptr;
ULONG_PTR g_gdiplus = 0;

CourseItem g_item;
bool g_isNew = true;
bool g_accepted = false;
bool g_deleted = false;
bool g_done = false;

HWND g_name = nullptr;
HWND g_teacher = nullptr;
HWND g_room = nullptr;

// 自绘下拉框的数据
struct SelectBox {
    int id;
    float x;
    float y;
    float w;
    int* index;
    const std::vector<std::wstring>* options;
};

std::vector<std::wstring> g_dayOptions;
std::vector<std::wstring> g_periodOptions;
std::vector<std::wstring> g_spanOptions;
std::vector<std::wstring> g_ruleOptions;
std::vector<std::wstring> g_weekOptions;

int g_dayIndex = 0;
int g_periodIndex = 0;
int g_spanIndex = 0;
int g_ruleIndex = 0;
int g_fromIndex = 0;
int g_toIndex = 0;

std::vector<SelectBox> g_boxes;

HWND g_popup = nullptr;
int g_popupField = -1;
int g_popupHover = -1;
int g_popupCount = 0;
int g_popupScroll = 0;

// 浮层最多显示几行，超出则滚动。
const int kPopupMaxRows = 7;

int VisibleRows() {
    return g_popupCount < kPopupMaxRows ? g_popupCount : kPopupMaxRows;
}

std::wstring ToWide(const std::string& text) {
    if (text.empty()) {
        return std::wstring();
    }
    const int need = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()),
                                         nullptr, 0);
    std::wstring out(static_cast<std::size_t>(need), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), &out[0], need);
    return out;
}

std::string ToUtf8(const std::wstring& text) {
    if (text.empty()) {
        return std::string();
    }
    const int need = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()),
                                         nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<std::size_t>(need), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), &out[0], need,
                        nullptr, nullptr);
    return out;
}

HWND MakeLabel(HWND parent, const wchar_t* text, int x, int y, int w) {
    HWND h = CreateWindowExW(0, L"STATIC", text, WS_CHILD | WS_VISIBLE, x, y, w, 18, parent,
                             nullptr, nullptr, nullptr);
    SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), TRUE);
    return h;
}

HWND MakeEdit(HWND parent, int id, int x, int y, int w) {
    HWND h = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, x, y, w, 28,
                             parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr,
                             nullptr);
    SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), TRUE);
    SendMessageW(h, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(6, 6));
    return h;
}

HWND MakeButton(HWND parent, int id, const wchar_t* text, int x, int y, int w, int h) {
    return CreateWindowExW(0, L"BUTTON", text, WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, x, y, w, h,
                           parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr,
                           nullptr);
}

void DrawRoundRect(Graphics& g, const RectF& rect, float radius, const Color& fill,
                   const Color& border, float borderWidth) {
    GraphicsPath path;
    const float d = radius * 2.0f;
    path.AddArc(rect.X, rect.Y, d, d, 180.0f, 90.0f);
    path.AddArc(rect.GetRight() - d, rect.Y, d, d, 270.0f, 90.0f);
    path.AddArc(rect.GetRight() - d, rect.GetBottom() - d, d, d, 0.0f, 90.0f);
    path.AddArc(rect.X, rect.GetBottom() - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();

    SolidBrush brush(fill);
    g.FillPath(&brush, &path);
    if (borderWidth > 0.0f) {
        Pen pen(border, borderWidth);
        g.DrawPath(&pen, &path);
    }
}

void DrawTextAt(Graphics& g, const std::wstring& text, const RectF& rect, const Color& color,
                float size, bool bold, StringAlignment align = StringAlignmentNear) {
    FontFamily family(L"Microsoft YaHei");
    Gdiplus::Font font(&family, size, bold ? FontStyleBold : FontStyleRegular, UnitPixel);
    SolidBrush brush(color);
    StringFormat format;
    format.SetAlignment(align);
    format.SetLineAlignment(StringAlignmentCenter);
    format.SetTrimming(StringTrimmingEllipsisCharacter);
    format.SetFormatFlags(StringFormatFlagsNoWrap);
    g.DrawString(text.c_str(), -1, &font, rect, &format, &brush);
}

void DrawChevron(Graphics& g, float centerX, float centerY) {
    Pen pen(Color(255, 0x8A, 0x8A, 0x92), 1.6f);
    pen.SetStartCap(LineCapRound);
    pen.SetEndCap(LineCapRound);
    g.DrawLine(&pen, PointF(centerX - 4.0f, centerY - 2.0f), PointF(centerX, centerY + 2.0f));
    g.DrawLine(&pen, PointF(centerX, centerY + 2.0f), PointF(centerX + 4.0f, centerY - 2.0f));
}

void DrawField(Graphics& g, const SelectBox& box, bool open) {
    const RectF rect(box.x, box.y, box.w, kFieldH);
    const bool enabled = box.id < 108 || g_ruleIndex == 3;
    const Color border = open ? Color(255, 0x6C, 0x7B, 0xA8) : Color(255, 0xD8, 0xD9, 0xE2);
    DrawRoundRect(g, rect, 7.0f,
                  enabled ? Color(255, 255, 255, 255) : Color(255, 0xF7, 0xF7, 0xFA),
                  enabled ? border : Color(255, 0xE9, 0xE9, 0xF0), open ? 1.4f : 1.0f);

    const int index = *box.index;
    const std::wstring& text =
        (index >= 0 && index < static_cast<int>(box.options->size())) ? (*box.options)[index]
                                                                    : std::wstring();
    DrawTextAt(g, text, RectF(rect.X + 10.0f, rect.Y, rect.Width - 32.0f, rect.Height),
               enabled ? Color(255, 0x3C, 0x3C, 0x43) : Color(255, 0xAE, 0xAE, 0xB8), 13.0f,
               false);
    if (enabled) {
        DrawChevron(g, rect.GetRight() - 14.0f, rect.Y + rect.Height / 2.0f);
    }
}

// ---------------------------------------------------------------- 下拉浮层

int PopupItemAt(int y) {
    const int index = static_cast<int>((static_cast<float>(y) - 4.0f) / kItemH) + g_popupScroll;
    if (index < g_popupScroll || index >= g_popupCount) {
        return -1;
    }
    return index;
}

void ClosePopup() {
    if (g_popup != nullptr) {
        HWND popup = g_popup;
        g_popup = nullptr;
        ReleaseCapture();
        DestroyWindow(popup);
    }
    g_popupField = -1;
    g_popupHover = -1;
    g_popupScroll = 0;
}

LRESULT CALLBACK PopupProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case WM_PAINT: {
            PAINTSTRUCT ps = {};
            HDC dc = BeginPaint(hwnd, &ps);
            RECT rc = {};
            GetClientRect(hwnd, &rc);

            Graphics g(dc);
            g.SetSmoothingMode(SmoothingModeAntiAlias);
            g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);

            const RectF all(0.0f, 0.0f, static_cast<REAL>(rc.right), static_cast<REAL>(rc.bottom));
            DrawRoundRect(g, all, 8.0f, Color(255, 255, 255, 255), Color(255, 0xE2, 0xE2, 0xEA),
                          1.0f);

            const SelectBox* box = nullptr;
            for (const SelectBox& candidate : g_boxes) {
                if (candidate.id == g_popupField) {
                    box = &candidate;
                    break;
                }
            }
            if (box != nullptr) {
                const int visible = VisibleRows();
                for (int row = 0; row < visible; ++row) {
                    const int i = g_popupScroll + row;
                    if (i >= g_popupCount) {
                        break;
                    }
                    const float top = 4.0f + row * kItemH;
                    const RectF item(4.0f, top, all.Width - 8.0f, kItemH - 2.0f);
                    if (i == g_popupHover) {
                        DrawRoundRect(g, item, 6.0f, Color(255, 0xF1, 0xF2, 0xF7),
                                      Color(255, 0xF1, 0xF2, 0xF7), 0.0f);
                    }
                    const bool selected = (*box->index == i);
                    DrawTextAt(g, (*box->options)[i],
                               RectF(item.X + 8.0f, item.Y, item.Width - 16.0f, item.Height),
                               selected ? Color(255, 0x4A, 0x5A, 0x8C)
                                        : Color(255, 0x4A, 0x4A, 0x52),
                               13.0f, false);
                }

                if (g_popupCount > visible) {
                    const float trackTop = 6.0f;
                    const float trackH = all.Height - 12.0f;
                    const float thumbH =
                        trackH * static_cast<float>(visible) / g_popupCount;
                    const float clampedThumbH = thumbH < 18.0f ? 18.0f : thumbH;
                    const float span = static_cast<float>(g_popupCount - visible);
                    const float ratio = span > 0.0f ? g_popupScroll / span : 0.0f;
                    const RectF thumb(all.Width - 6.0f,
                                      trackTop + (trackH - clampedThumbH) * ratio, 3.0f,
                                      clampedThumbH);
                    SolidBrush thumbBrush(Color(255, 0xD4, 0xD5, 0xDE));
                    GraphicsPath thumbPath;
                    thumbPath.AddArc(thumb.X, thumb.Y, 3.0f, 3.0f, 180.0f, 180.0f);
                    thumbPath.AddArc(thumb.X, thumb.GetBottom() - 3.0f, 3.0f, 3.0f, 0.0f, 180.0f);
                    thumbPath.CloseFigure();
                    g.FillPath(&thumbBrush, &thumbPath);
                }
            }
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_MOUSEMOVE: {
            const int hover = PopupItemAt(GET_Y_LPARAM(lParam));
            if (hover != g_popupHover) {
                g_popupHover = hover;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }

        case WM_LBUTTONDOWN: {
            const POINT pt = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            RECT rc = {};
            GetClientRect(hwnd, &rc);
            if (pt.x < 0 || pt.y < 0 || pt.x >= rc.right || pt.y >= rc.bottom) {
                ClosePopup();
                InvalidateRect(GetParent(hwnd), nullptr, FALSE);
                return 0;
            }
            const int index = PopupItemAt(pt.y);
            if (index >= 0) {
                for (const SelectBox& box : g_boxes) {
                    if (box.id == g_popupField) {
                        *box.index = index;
                        break;
                    }
                }
            }
            HWND owner = GetParent(hwnd);
            ClosePopup();
            InvalidateRect(owner, nullptr, FALSE);
            return 0;
        }

        case WM_MOUSEWHEEL: {
            const int delta = GET_WHEEL_DELTA_WPARAM(wParam);
            const int maxScroll = g_popupCount - VisibleRows();
            int next = g_popupScroll - delta / WHEEL_DELTA;
            if (next < 0) {
                next = 0;
            }
            if (next > maxScroll) {
                next = maxScroll;
            }
            if (next != g_popupScroll) {
                g_popupScroll = next;
                g_popupHover = -1;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }

        case WM_KEYDOWN:
        case WM_CHAR: {
            if (wParam == VK_ESCAPE) {
                HWND owner = GetParent(hwnd);
                ClosePopup();
                InvalidateRect(owner, nullptr, FALSE);
            }
            return 0;
        }

        default:
            break;
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

void OpenPopup(HWND parent, const SelectBox& box) {
    ClosePopup();

    g_popupField = box.id;
    g_popupCount = static_cast<int>(box.options->size());
    g_popupHover = -1;

    const int visible = VisibleRows();
    const int maxScroll = g_popupCount - visible;
    // 让当前选中项落在可视范围内。
    g_popupScroll = *box.index - visible / 2;
    if (g_popupScroll < 0) {
        g_popupScroll = 0;
    }
    if (g_popupScroll > maxScroll) {
        g_popupScroll = maxScroll;
    }

    const int width = static_cast<int>(box.w);
    const int height = static_cast<int>(visible * kItemH) + 8;

    POINT origin = {static_cast<LONG>(box.x), static_cast<LONG>(box.y + kFieldH + 2.0f)};
    ClientToScreen(parent, &origin);

    RECT workArea = {};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);

    int top = origin.y;
    if (top + height > workArea.bottom) {
        // 空间不够就往上翻
        POINT above = {static_cast<LONG>(box.x), static_cast<LONG>(box.y - 2.0f)};
        ClientToScreen(parent, &above);
        top = above.y - height;
        if (top < workArea.top) {
            top = workArea.top;
        }
    }

    g_popup = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kPopupClass, L"",
                              WS_POPUP, origin.x, top, width, height, parent, nullptr,
                              GetModuleHandleW(nullptr), nullptr);
    if (g_popup == nullptr) {
        return;
    }
    ShowWindow(g_popup, SW_SHOWNA);
    SetCapture(g_popup);
    InvalidateRect(parent, nullptr, FALSE);
}

// ---------------------------------------------------------------- 对话框

void BuildSelectBoxes() {
    g_dayOptions = {L"周一", L"周二", L"周三", L"周四", L"周五", L"周六", L"周日"};

    g_periodOptions.clear();
    for (int i = 1; i <= kPeriodCount; ++i) {
        g_periodOptions.push_back(L"第 " + std::to_wstring(i) + L" 节");
    }

    g_spanOptions = {L"1 节", L"2 节", L"3 节", L"4 节"};
    g_ruleOptions = {L"每周", L"单周", L"双周", L"指定周次"};

    g_weekOptions.clear();
    for (int i = 1; i <= 20; ++i) {
        g_weekOptions.push_back(L"第 " + std::to_wstring(i) + L" 周");
    }

    g_boxes.clear();
    g_boxes.push_back({104, 24.0f, 196.0f, 128.0f, &g_dayIndex, &g_dayOptions});
    g_boxes.push_back({105, 162.0f, 196.0f, 128.0f, &g_periodIndex, &g_periodOptions});
    g_boxes.push_back({106, 300.0f, 196.0f, 128.0f, &g_spanIndex, &g_spanOptions});
    g_boxes.push_back({107, 24.0f, 258.0f, 128.0f, &g_ruleIndex, &g_ruleOptions});
    g_boxes.push_back({108, 162.0f, 258.0f, 126.0f, &g_fromIndex, &g_weekOptions});
    g_boxes.push_back({109, 300.0f, 258.0f, 128.0f, &g_toIndex, &g_weekOptions});
}

void CreateControls(HWND hwnd) {
    if (g_font == nullptr) {
        g_font = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                             OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                             DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei");
    }

    MakeLabel(hwnd, L"课程名称", 24, 34, 120);
    g_name = MakeEdit(hwnd, kCtrlName, 24, 54, 404);

    MakeLabel(hwnd, L"任课教师", 24, 92, 120);
    g_teacher = MakeEdit(hwnd, kCtrlTeacher, 24, 112, 196);

    MakeLabel(hwnd, L"上课教室", 232, 92, 120);
    g_room = MakeEdit(hwnd, kCtrlRoom, 232, 112, 196);

    MakeLabel(hwnd, L"星期", 24, 176, 60);
    MakeLabel(hwnd, L"起始节次", 162, 176, 80);
    MakeLabel(hwnd, L"连续节数", 300, 176, 80);

    MakeLabel(hwnd, L"上课周次", 24, 238, 80);
    MakeLabel(hwnd, L"从", 162, 238, 30);
    MakeLabel(hwnd, L"到", 300, 238, 30);

    for (int i = 0; i < 6; ++i) {
        CreateWindowExW(0, L"BUTTON", L"", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 24 + i * 42, 316,
                        32, 32, hwnd,
                        reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdColorBase + i)), nullptr,
                        nullptr);
    }

    MakeButton(hwnd, kIdDelete, L"删除这节课", 24, 360, 130, 34);
    MakeButton(hwnd, kIdCancel, L"取消", 258, 360, 82, 34);
    MakeButton(hwnd, kIdOk, L"确定", 348, 360, 80, 34);

    SetWindowTextW(g_name, ToWide(g_item.name).c_str());
    SetWindowTextW(g_teacher, ToWide(g_item.teacher).c_str());
    SetWindowTextW(g_room, ToWide(g_item.room).c_str());
}

std::wstring GetTextOf(HWND edit) {
    const int length = GetWindowTextLengthW(edit);
    std::wstring text(static_cast<std::size_t>(length), L'\0');
    if (length > 0) {
        GetWindowTextW(edit, &text[0], length + 1);
    }
    return text;
}

void Collect() {
    g_item.name = ToUtf8(GetTextOf(g_name));
    g_item.teacher = ToUtf8(GetTextOf(g_teacher));
    g_item.room = ToUtf8(GetTextOf(g_room));
    g_item.day = g_dayIndex + 1;
    g_item.period = g_periodIndex + 1;
    g_item.span = g_spanIndex + 1;
    g_item.rule = g_ruleIndex;
    g_item.weekFrom = g_fromIndex + 1;
    g_item.weekTo = g_toIndex + 1;
    if (g_item.weekTo < g_item.weekFrom) {
        g_item.weekTo = g_item.weekFrom;
    }
}

void PaintDecorations(HWND hwnd) {
    PAINTSTRUCT ps = {};
    HDC dc = BeginPaint(hwnd, &ps);

    Graphics g(dc);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);

    const Color ink(255, 0x3C, 0x3C, 0x43);
    const Color muted(255, 0x8A, 0x8A, 0x92);
    const Color line(255, 0xEC, 0xEC, 0xF1);
    const Color fieldBorder(255, 0xD8, 0xD9, 0xE2);

    const RectF fields[] = {RectF(23.0f, 53.0f, 406.0f, 30.0f), RectF(23.0f, 111.0f, 198.0f, 30.0f),
                            RectF(231.0f, 111.0f, 198.0f, 30.0f)};
    for (const RectF& field : fields) {
        DrawRoundRect(g, field, 7.0f, Color(255, 255, 255, 255), fieldBorder, 1.0f);
    }

    DrawTextAt(g, L"课程信息", RectF(24.0f, 6.0f, 200.0f, 22.0f), ink, 13.0f, true);

    Pen pen(line, 1.0f);
    g.DrawLine(&pen, PointF(24.0f, 150.0f), PointF(428.0f, 150.0f));
    DrawTextAt(g, L"时间安排", RectF(24.0f, 154.0f, 200.0f, 22.0f), ink, 13.0f, true);

    g.DrawLine(&pen, PointF(24.0f, 296.0f), PointF(428.0f, 296.0f));
    DrawTextAt(g, L"卡片配色", RectF(24.0f, 300.0f, 200.0f, 20.0f), ink, 13.0f, true);
    DrawTextAt(g, L"每门课在课表上的颜色", RectF(116.0f, 300.0f, 240.0f, 20.0f), muted, 11.0f,
               false);

    for (const SelectBox& box : g_boxes) {
        DrawField(g, box, g_popup != nullptr && g_popupField == box.id);
    }

    EndPaint(hwnd, &ps);
}

void DrawOwnerButton(const DRAWITEMSTRUCT* item) {
    Graphics g(item->hDC);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);

    const RectF rect(static_cast<REAL>(item->rcItem.left), static_cast<REAL>(item->rcItem.top),
                     static_cast<REAL>(item->rcItem.right - item->rcItem.left),
                     static_cast<REAL>(item->rcItem.bottom - item->rcItem.top));
    const bool pressed = (item->itemState & ODS_SELECTED) != 0;
    const bool disabled = (item->itemState & ODS_DISABLED) != 0;

    const int id = static_cast<int>(item->CtlID);

    if (id >= kIdColorBase && id < kIdColorBase + 6) {
        const int index = id - kIdColorBase;
        const bool selected = (g_item.color == index);
        const float diameter = 22.0f;
        const RectF circle(rect.X + (rect.Width - diameter) / 2.0f,
                           rect.Y + (rect.Height - diameter) / 2.0f, diameter, diameter);

        SolidBrush brush(Color(255, GetRValue(kSwatches[index]), GetGValue(kSwatches[index]),
                               GetBValue(kSwatches[index])));
        g.FillEllipse(&brush, circle);

        if (selected) {
            Pen ring(Color(255, 0x4A, 0x4A, 0x55), 2.0f);
            const RectF ringRect(circle.X - 4.0f, circle.Y - 4.0f, circle.Width + 8.0f,
                                 circle.Height + 8.0f);
            g.DrawEllipse(&ring, ringRect);
        }
        return;
    }

    wchar_t label[64] = {};
    GetWindowTextW(item->hwndItem, label, 64);

    Color fill(255, 0xFF, 0xFF, 0xFF);
    Color border(255, 0xDC, 0xDD, 0xE4);
    Color text(255, 0x3C, 0x3C, 0x43);
    float borderWidth = 1.0f;

    if (id == kIdOk) {
        fill = Color(255, 0x6C, 0x7B, 0xA8);
        border = fill;
        text = Color(255, 0xFF, 0xFF, 0xFF);
        borderWidth = 0.0f;
        if (pressed) {
            fill = Color(255, 0x5C, 0x6B, 0x98);
        }
    } else if (pressed) {
        fill = Color(255, 0xF2, 0xF3, 0xF7);
    }

    if (disabled) {
        fill = Color(255, 0xF6, 0xF6, 0xF8);
        text = Color(255, 0xB8, 0xB8, 0xC0);
        border = Color(255, 0xEC, 0xEC, 0xF1);
    }

    DrawRoundRect(g, rect, 9.0f, fill, border, borderWidth);
    DrawTextAt(g, label, rect, text, 13.0f, false, StringAlignmentCenter);
}

int FieldAt(int x, int y) {
    for (const SelectBox& box : g_boxes) {
        if ((box.id == 108 || box.id == 109) && g_ruleIndex != 3) {
            continue;  // 非“指定周次”时这两项不可点
        }
        if (x >= box.x && x <= box.x + box.w && y >= box.y && y <= box.y + kFieldH) {
            return box.id;
        }
    }
    return -1;
}

LRESULT CALLBACK EditorProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case WM_CREATE:
            BuildSelectBoxes();
            CreateControls(hwnd);
            return 0;

        case WM_PAINT:
            PaintDecorations(hwnd);
            return 0;

        case WM_CTLCOLORSTATIC: {
            HDC dc = reinterpret_cast<HDC>(wParam);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, RGB(0x5F, 0x5F, 0x68));
            return reinterpret_cast<LRESULT>(GetStockObject(WHITE_BRUSH));
        }

        case WM_DRAWITEM: {
            const DRAWITEMSTRUCT* item = reinterpret_cast<const DRAWITEMSTRUCT*>(lParam);
            DrawOwnerButton(item);
            return TRUE;
        }

        case WM_LBUTTONDOWN: {
            const int field = FieldAt(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            if (field >= 0) {
                if (g_popup != nullptr && g_popupField == field) {
                    ClosePopup();
                    InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                }
                for (const SelectBox& box : g_boxes) {
                    if (box.id == field) {
                        OpenPopup(hwnd, box);
                        break;
                    }
                }
            }
            return 0;
        }

        case WM_MOUSEWHEEL: {
            // 浮层是 NOACTIVATE 的，滚轮消息仍会落到对话框上，这里转发过去。
            if (g_popup != nullptr) {
                const int maxScroll = g_popupCount - VisibleRows();
                if (maxScroll > 0) {
                    int next = g_popupScroll - GET_WHEEL_DELTA_WPARAM(wParam) / WHEEL_DELTA;
                    if (next < 0) {
                        next = 0;
                    }
                    if (next > maxScroll) {
                        next = maxScroll;
                    }
                    if (next != g_popupScroll) {
                        g_popupScroll = next;
                        g_popupHover = -1;
                        InvalidateRect(g_popup, nullptr, FALSE);
                    }
                }
                return 0;
            }
            return 0;
        }

        case WM_COMMAND: {
            const int id = LOWORD(wParam);
            if (id == kIdOk) {
                Collect();
                g_accepted = true;
                g_done = true;
                DestroyWindow(hwnd);
                return 0;
            }
            if (id == kIdCancel) {
                g_done = true;
                DestroyWindow(hwnd);
                return 0;
            }
            if (id == kIdDelete) {
                g_deleted = true;
                g_done = true;
                DestroyWindow(hwnd);
                return 0;
            }
            if (id >= kIdColorBase && id < kIdColorBase + 6) {
                g_item.color = id - kIdColorBase;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            return 0;
        }

        case WM_CLOSE:
            ClosePopup();
            g_done = true;
            DestroyWindow(hwnd);
            return 0;

        case WM_DESTROY:
            ClosePopup();
            return 0;

        default:
            break;
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

}  // namespace

bool ShowCourseEditor(HWND owner, const CourseItem& initial, bool isNew, CourseItem& out,
                      bool& deleted) {
    if (g_gdiplus == 0) {
        GdiplusStartupInput input;
        if (GdiplusStartup(&g_gdiplus, &input, nullptr) != Ok) {
            return false;
        }
    }

    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc = {};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = EditorProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(GetStockObject(WHITE_BRUSH));
        wc.lpszClassName = kClassName;
        RegisterClassExW(&wc);

        wc.lpfnWndProc = PopupProc;
        wc.hbrBackground = nullptr;
        wc.lpszClassName = kPopupClass;
        RegisterClassExW(&wc);
        registered = true;
    }

    g_item = initial;
    g_isNew = isNew;
    g_accepted = false;
    g_deleted = false;
    g_done = false;
    g_popup = nullptr;
    g_popupField = -1;

    g_dayIndex = g_item.day - 1;
    g_periodIndex = g_item.period - 1;
    g_spanIndex = g_item.span - 1;
    g_ruleIndex = g_item.rule;
    g_fromIndex = g_item.weekFrom - 1;
    g_toIndex = g_item.weekTo - 1;
    if (g_dayIndex < 0 || g_dayIndex > 6) {
        g_dayIndex = 0;
    }
    if (g_periodIndex < 0 || g_periodIndex >= kPeriodCount) {
        g_periodIndex = 0;
    }
    if (g_spanIndex < 0 || g_spanIndex > 3) {
        g_spanIndex = 1;
    }
    if (g_ruleIndex < 0 || g_ruleIndex > 3) {
        g_ruleIndex = 0;
    }
    if (g_fromIndex < 0) {
        g_fromIndex = 0;
    }
    if (g_toIndex < 0) {
        g_toIndex = 19;
    }

    RECT ownerRect = {};
    GetWindowRect(owner, &ownerRect);
    RECT frame = {0, 0, kClientW, kClientH};
    AdjustWindowRectEx(&frame, WS_POPUP | WS_CAPTION | WS_SYSMENU, FALSE, WS_EX_DLGMODALFRAME);

    const int width = frame.right - frame.left;
    const int height = frame.bottom - frame.top;
    const int x = ownerRect.left + ((ownerRect.right - ownerRect.left) - width) / 2;
    const int y = ownerRect.top + ((ownerRect.bottom - ownerRect.top) - height) / 2;

    HWND hwnd = CreateWindowExW(WS_EX_DLGMODALFRAME, kClassName,
                                isNew ? L"新增课程" : L"编辑课程",
                                WS_POPUP | WS_CAPTION | WS_SYSMENU, x, y, width, height, owner,
                                nullptr, GetModuleHandleW(nullptr), nullptr);
    if (hwnd == nullptr) {
        return false;
    }

    EnableWindow(owner, FALSE);
    ShowWindow(hwnd, SW_SHOW);
    SetFocus(GetDlgItem(hwnd, kCtrlName));
    SendMessageW(GetDlgItem(hwnd, kCtrlName), EM_SETSEL, 0, -1);

    while (!g_done) {
        MSG msg = {};
        if (GetMessageW(&msg, nullptr, 0, 0) <= 0) {
            break;
        }
        if (g_popup != nullptr && IsWindow(g_popup)) {
            if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
                ClosePopup();
                InvalidateRect(hwnd, nullptr, FALSE);
                continue;
            }
        }
        if (!IsDialogMessageW(hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    ClosePopup();
    EnableWindow(owner, TRUE);
    SetForegroundWindow(owner);

    deleted = g_deleted;
    out = g_item;
    return g_accepted;
}
