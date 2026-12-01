#include "ui.h"

#include <d2d1helper.h>
#include <dwrite.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace {

const float kToolbarH = 56.0f;
const float kSidebarW = 240.0f;
const float kStatusH = 30.0f;
const float kWeekHeaderH = 52.0f;
const float kDayHeaderH = 34.0f;
const float kTimeColW = 58.0f;
const float kColW = 84.0f;
const float kRowH = 56.0f;
const float kPad = 20.0f;

const UINT32 kInk = 0x3C3C43;
const UINT32 kInk2 = 0x6E6E76;
const UINT32 kInk3 = 0x9A9AA2;
const UINT32 kLine = 0xE9E9EE;
const UINT32 kLineSoft = 0xEFEFF3;
const UINT32 kAccent = 0x6C7BA8;
const UINT32 kAccentSoft = 0xEDEFF6;

// 低饱和配色，避免与背景图抢视线。
const UINT32 kCardFills[] = {0x9BA3C7, 0x8FA9BE, 0x93B3A4, 0xBFA88E, 0xC29AA6, 0x97A1AE};
const int kCardFillCount = static_cast<int>(sizeof(kCardFills) / sizeof(kCardFills[0]));

D2D1_COLOR_F Rgb(UINT32 hex, float alpha = 1.0f) {
    const float r = static_cast<float>((hex >> 16) & 0xFF) / 255.0f;
    const float g = static_cast<float>((hex >> 8) & 0xFF) / 255.0f;
    const float b = static_cast<float>(hex & 0xFF) / 255.0f;
    return D2D1::ColorF(r, g, b, alpha);
}

std::wstring U8(const std::string& text) {
    if (text.empty()) {
        return std::wstring();
    }
    const int need = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()),
                                         nullptr, 0);
    std::wstring out(static_cast<std::size_t>(need), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), &out[0], need);
    return out;
}

void FillR(ID2D1RenderTarget* rt, const D2D1_RECT_F& rect, UINT32 hex, float alpha = 1.0f) {
    ID2D1SolidColorBrush* brush = nullptr;
    if (SUCCEEDED(rt->CreateSolidColorBrush(Rgb(hex, alpha), &brush))) {
        rt->FillRectangle(rect, brush);
        brush->Release();
    }
}

void FillRoundR(ID2D1RenderTarget* rt, const D2D1_RECT_F& rect, float radius, UINT32 hex,
                float alpha = 1.0f) {
    ID2D1SolidColorBrush* brush = nullptr;
    if (SUCCEEDED(rt->CreateSolidColorBrush(Rgb(hex, alpha), &brush))) {
        rt->FillRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), brush);
        brush->Release();
    }
}

void StrokeRoundR(ID2D1RenderTarget* rt, const D2D1_RECT_F& rect, float radius, UINT32 hex,
                  float alpha = 1.0f, float strokeWidth = 1.0f) {
    ID2D1SolidColorBrush* brush = nullptr;
    if (SUCCEEDED(rt->CreateSolidColorBrush(Rgb(hex, alpha), &brush))) {
        rt->DrawRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), brush, strokeWidth);
        brush->Release();
    }
}

void LineR(ID2D1RenderTarget* rt, float x1, float y1, float x2, float y2, UINT32 hex,
           float alpha = 1.0f) {
    ID2D1SolidColorBrush* brush = nullptr;
    if (SUCCEEDED(rt->CreateSolidColorBrush(Rgb(hex, alpha), &brush))) {
        rt->DrawLine(D2D1::Point2F(x1, y1), D2D1::Point2F(x2, y2), brush, 1.0f);
        brush->Release();
    }
}

void TextIn(ID2D1RenderTarget* rt, IDWriteTextFormat* fmt, const std::wstring& text,
            const D2D1_RECT_F& rect, UINT32 hex,
            DWRITE_TEXT_ALIGNMENT hAlign = DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT vAlign = DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            float alpha = 1.0f) {
    if (text.empty()) {
        return;
    }
    fmt->SetTextAlignment(hAlign);
    fmt->SetParagraphAlignment(vAlign);
    ID2D1SolidColorBrush* brush = nullptr;
    if (SUCCEEDED(rt->CreateSolidColorBrush(Rgb(hex, alpha), &brush))) {
        rt->DrawTextW(text.c_str(), static_cast<UINT32>(text.size()), fmt, rect, brush,
                      D2D1_DRAW_TEXT_OPTIONS_CLIP);
        brush->Release();
    }
}

bool HitTest(const D2D1_RECT_F& rect, float x, float y) {
    return x >= rect.left && x <= rect.right && y >= rect.top && y <= rect.bottom;
}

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

bool FileExists(const std::wstring& path) {
    const DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

bool IsVisibleOn(const CourseItem& item, int week) {
    return item.ActiveOn(week);
}

const wchar_t* kDayNames[7] = {L"周一", L"周二", L"周三", L"周四", L"周五", L"周六", L"周日"};

// 生成「周X」这样的 UTF-8 文本。
std::string DayText(int day) {
    static const char* kDays[7] = {"周一", "周二", "周三", "周四", "周五", "周六", "周日"};
    if (day < 1 || day > 7) {
        return std::string();
    }
    return kDays[day - 1];
}

// 按估算宽度把文本折成最多 maxLines 行，超出部分用省略号收尾。
std::wstring WrapW(const std::wstring& text, float maxWidth, float fontSize, int maxLines) {
    if (text.empty() || maxLines < 1) {
        return text;
    }
    std::vector<std::wstring> lines;
    std::wstring current;
    float width = 0.0f;
    std::size_t used = 0;

    for (std::size_t i = 0; i < text.size(); ++i) {
        const wchar_t ch = text[i];
        const float chWidth = (ch > 0x2E80) ? fontSize : fontSize * 0.56f;
        if (width + chWidth > maxWidth && !current.empty()) {
            lines.push_back(current);
            current.clear();
            width = 0.0f;
            if (static_cast<int>(lines.size()) >= maxLines) {
                break;
            }
        }
        current.push_back(ch);
        width += chWidth;
        used = i + 1;
    }

    if (static_cast<int>(lines.size()) < maxLines && !current.empty()) {
        lines.push_back(current);
        used = text.size();
    }
    if (lines.empty()) {
        return text.substr(0, 1) + L"\u2026";
    }
    if (used < text.size()) {
        std::wstring& last = lines.back();
        if (!last.empty()) {
            last.pop_back();
        }
        last += L"\u2026";
    }

    std::wstring out;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        if (i != 0) {
            out += L"\n";
        }
        out += lines[i];
    }
    return out;
}

}  // namespace

// ---------------------------------------------------------------- 数据

void InitTimetable(AppState& state, const std::wstring& exeDir) {
    state.dataPath = exeDir + L"\\timetable.txt";

    if (FileExists(state.dataPath)) {
        state.tt.Load(state.dataPath);
    }
    if (state.tt.items.empty()) {
        state.tt.SeedSample();
        state.tt.Save(state.dataPath);
    }

    state.tt.RecomputeCurrentWeek();
    state.viewWeek = state.tt.currentWeek;
}

void SaveTimetable(AppState& state) {
    state.tt.Save(state.dataPath);
}

bool ExportWeekCsv(AppState& state, std::wstring& outPath) {
    outPath = GetExeDir() + L"\\timetable_week" + std::to_wstring(state.viewWeek) + L".csv";

    FILE* fp = nullptr;
    if (_wfopen_s(&fp, outPath.c_str(), L"wb") != 0 || fp == nullptr) {
        return false;
    }

    std::fputs("\xEF\xBB\xBF", fp);
    std::fputs("星期,起始节,结束节,时间,课程,教师,教室,周次规则\n", fp);

    const PeriodInfo* table = PeriodTable();
    for (const CourseItem& item : state.tt.items) {
        if (!IsVisibleOn(item, state.viewWeek)) {
            continue;
        }
        const int last = std::min(item.period + item.span - 2, kPeriodCount - 1);
        const std::string timeRange =
            std::string(table[item.period - 1].begin) + "-" + std::string(table[last].end);

        char buffer[512] = {};
        std::snprintf(buffer, sizeof(buffer), "%s,%d,%d,%s,%s,%s,%s,第%d周\n",
                      DayText(item.day).c_str(), item.period, item.period + item.span - 1,
                      timeRange.c_str(), item.name.c_str(), item.teacher.c_str(),
                      item.room.c_str(), state.viewWeek);
        std::fputs(buffer, fp);
    }
    std::fclose(fp);
    return true;
}

// ---------------------------------------------------------------- 渲染器

float Renderer::PxToDip(int px) const {
    return static_cast<float>(px) * 96.0f / dpiX_;
}

bool Renderer::Init(HWND hwnd) {
    hwnd_ = hwnd;

    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &d2d_))) {
        return false;
    }
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown**>(&dwrite_)))) {
        return false;
    }

    RECT rc = {};
    GetClientRect(hwnd_, &rc);
    dpiX_ = static_cast<float>(GetDpiForWindow(hwnd_));
    dpiY_ = dpiX_;
    widthDip_ = PxToDip(rc.right - rc.left);
    heightDip_ = PxToDip(rc.bottom - rc.top);

    const D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(), dpiX_, dpiY_);
    const D2D1_SIZE_U size = D2D1::SizeU(static_cast<UINT32>(rc.right - rc.left),
                                         static_cast<UINT32>(rc.bottom - rc.top));
    if (FAILED(d2d_->CreateHwndRenderTarget(props, D2D1::HwndRenderTargetProperties(hwnd_, size),
                                            &rt_))) {
        return false;
    }

    auto makeFormat = [this](float size, DWRITE_FONT_WEIGHT weight, IDWriteTextFormat** out) {
        return dwrite_->CreateTextFormat(L"Microsoft YaHei", nullptr, weight,
                                         DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                         size, L"zh-cn", out);
    };

    if (FAILED(makeFormat(16.0f, DWRITE_FONT_WEIGHT_MEDIUM, &fmtTitle_)) ||
        FAILED(makeFormat(13.0f, DWRITE_FONT_WEIGHT_NORMAL, &fmtBody_)) ||
        FAILED(makeFormat(11.0f, DWRITE_FONT_WEIGHT_NORMAL, &fmtSmall_)) ||
        FAILED(makeFormat(10.0f, DWRITE_FONT_WEIGHT_NORMAL, &fmtTiny_)) ||
        FAILED(makeFormat(12.0f, DWRITE_FONT_WEIGHT_MEDIUM, &fmtCard_)) ||
        FAILED(makeFormat(20.0f, DWRITE_FONT_WEIGHT_MEDIUM, &fmtWeek_))) {
        return false;
    }

    LoadBackground();
    return true;
}

void Renderer::Shutdown() {
    if (background_) {
        background_->Release();
        background_ = nullptr;
    }
    IDWriteTextFormat* formats[] = {fmtTitle_, fmtBody_, fmtSmall_, fmtTiny_, fmtCard_, fmtWeek_};
    for (IDWriteTextFormat* format : formats) {
        if (format) {
            format->Release();
        }
    }
    fmtTitle_ = fmtBody_ = fmtSmall_ = fmtTiny_ = fmtCard_ = fmtWeek_ = nullptr;

    if (dwrite_) {
        dwrite_->Release();
        dwrite_ = nullptr;
    }
    if (rt_) {
        rt_->Release();
        rt_ = nullptr;
    }
    if (d2d_) {
        d2d_->Release();
        d2d_ = nullptr;
    }
}

void Renderer::Resize() {
    if (!rt_ || !hwnd_) {
        return;
    }
    RECT rc = {};
    GetClientRect(hwnd_, &rc);

    const float dpi = static_cast<float>(GetDpiForWindow(hwnd_));
    if (dpi != dpiX_ && dpi > 0.0f) {
        dpiX_ = dpi;
        dpiY_ = dpi;
        rt_->SetDpi(dpiX_, dpiY_);
    }

    widthDip_ = PxToDip(rc.right - rc.left);
    heightDip_ = PxToDip(rc.bottom - rc.top);
    rt_->Resize(D2D1::SizeU(static_cast<UINT32>(std::max<LONG>(rc.right - rc.left, 1)),
                            static_cast<UINT32>(std::max<LONG>(rc.bottom - rc.top, 1))));
}

void Renderer::Paint(AppState& state) {
    if (!rt_) {
        return;
    }

    LayoutInfo& L = state.layout;
    L.gridX = kSidebarW + kPad;
    L.colW = kColW;
    L.rowH = kRowH;
    L.timeColW = kTimeColW;
    L.weekHeader = D2D1::RectF(kSidebarW, kToolbarH, widthDip_, kToolbarH + kWeekHeaderH);
    L.dayHeader = D2D1::RectF(L.gridX, kToolbarH + kWeekHeaderH,
                              L.gridX + kTimeColW + 7 * kColW,
                              kToolbarH + kWeekHeaderH + kDayHeaderH);
    L.rowsTop = L.dayHeader.bottom;
    L.gridView = D2D1::RectF(L.gridX, L.rowsTop, L.dayHeader.right,
                             heightDip_ - kStatusH - 10.0f);

    const float contentH = kPeriodCount * kRowH;
    const float viewH = std::max(0.0f, L.gridView.bottom - L.gridView.top);
    L.visibleRows = static_cast<int>(viewH / kRowH) + 1;
    state.maxScroll = static_cast<int>(std::max(0.0f, contentH - viewH));
    state.scroll = std::min(std::max(state.scroll, 0), state.maxScroll);

    const float centerX = (kSidebarW + widthDip_) / 2.0f;
    const float headerMid = kToolbarH + kWeekHeaderH / 2.0f;
    L.prevArrow = D2D1::RectF(centerX - 104.0f, headerMid - 18.0f, centerX - 60.0f,
                              headerMid + 18.0f);
    L.nextArrow = D2D1::RectF(centerX + 60.0f, headerMid - 18.0f, centerX + 104.0f,
                              headerMid + 18.0f);
    L.todayChip = D2D1::RectF(L.dayHeader.right - 58.0f, headerMid - 13.0f, L.dayHeader.right,
                              headerMid + 13.0f);

    const float btnY = (kToolbarH - 32.0f) / 2.0f;
    state.buttons[0] = {{16.0f, btnY, 116.0f, btnY + 32.0f}, L"编辑课表", true, true, 0};
    state.buttons[1] = {{126.0f, btnY, 222.0f, btnY + 32.0f}, L"导出 CSV", false, true, 1};

    rt_->BeginDraw();
    rt_->SetTransform(D2D1::Matrix3x2F::Identity());
    rt_->Clear(Rgb(0xF4F4F7));

    DrawBackground();
    FillR(rt_, D2D1::RectF(0.0f, 0.0f, widthDip_, heightDip_), 0xFFFFFF, 0.62f);

    DrawToolbar(state);
    DrawSidebar(state);
    DrawWeekHeader(state);
    DrawGrid(state);
    DrawScrollbar(state);
    DrawStatusBar(state);

    const HRESULT hr = rt_->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        if (background_) {
            background_->Release();
            background_ = nullptr;
        }
        rt_->Release();
        rt_ = nullptr;
        Init(hwnd_);
    }
}

void Renderer::DrawBackground() {
    if (!background_) {
        return;
    }
    const D2D1_SIZE_F imageSize = background_->GetSize();
    if (imageSize.width <= 0.0f || imageSize.height <= 0.0f) {
        return;
    }
    const float scale = std::max(widthDip_ / imageSize.width, heightDip_ / imageSize.height);
    const float drawW = imageSize.width * scale;
    const float drawH = imageSize.height * scale;
    const float left = (widthDip_ - drawW) / 2.0f;
    const float top = (heightDip_ - drawH) / 2.0f;
    const D2D1_RECT_F dest = D2D1::RectF(left, top, left + drawW, top + drawH);
    rt_->DrawBitmap(background_, &dest, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
}

bool Renderer::LoadBackground() {
    if (!rt_) {
        return false;
    }

    IWICImagingFactory* wic = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&wic)))) {
        return false;
    }

    IWICBitmapDecoder* decoder = nullptr;
    const std::wstring dir = GetExeDir();
    const wchar_t* names[] = {L"\\res\\background.jpg", L"\\res\\background.png",
                              L"\\res\\background.jpeg", L"\\background.jpg"};
    for (const wchar_t* name : names) {
        const std::wstring path = dir + name;
        if (!FileExists(path)) {
            continue;
        }
        if (SUCCEEDED(wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                                     WICDecodeMetadataCacheOnLoad, &decoder))) {
            break;
        }
    }

    bool ok = false;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICFormatConverter* converter = nullptr;
    if (decoder != nullptr && SUCCEEDED(decoder->GetFrame(0, &frame)) && frame != nullptr &&
        SUCCEEDED(wic->CreateFormatConverter(&converter)) && converter != nullptr) {
        if (SUCCEEDED(converter->Initialize(frame, GUID_WICPixelFormat32bppPBGRA,
                                            WICBitmapDitherTypeNone, nullptr, 0.0f,
                                            WICBitmapPaletteTypeCustom))) {
            ok = SUCCEEDED(rt_->CreateBitmapFromWicBitmap(converter, nullptr, &background_));
        }
    }
    if (converter) {
        converter->Release();
    }
    if (frame) {
        frame->Release();
    }
    if (decoder) {
        decoder->Release();
    }
    wic->Release();
    return ok;
}

void Renderer::DrawToolbar(AppState& state) {
    FillR(rt_, D2D1::RectF(0.0f, 0.0f, widthDip_, kToolbarH), 0xFFFFFF, 0.55f);
    LineR(rt_, 0.0f, kToolbarH, widthDip_, kToolbarH, kLine, 0.9f);

    for (int i = 0; i < 2; ++i) {
        const ToolButton& button = state.buttons[i];
        const bool hovered = (state.hoverButton == i) && button.enabled;
        if (button.primary) {
            FillRoundR(rt_, button.rect, 16.0f, hovered ? 0x5C6B98 : kAccent);
            TextIn(rt_, fmtBody_, button.label, button.rect, 0xFFFFFF,
                   DWRITE_TEXT_ALIGNMENT_CENTER);
        } else {
            FillRoundR(rt_, button.rect, 16.0f, hovered ? 0xF2F3F7 : 0xFFFFFF, 0.85f);
            StrokeRoundR(rt_, button.rect, 16.0f, 0xDCDDE4);
            TextIn(rt_, fmtBody_, button.label, button.rect, kInk, DWRITE_TEXT_ALIGNMENT_CENTER);
        }
    }

}

void Renderer::DrawSidebar(AppState& state) {
    const float top = kToolbarH;
    const float bottom = heightDip_ - kStatusH;
    FillR(rt_, D2D1::RectF(0.0f, top, kSidebarW, bottom), 0xFFFFFF, 0.52f);
    LineR(rt_, kSidebarW, top, kSidebarW, bottom, kLine, 0.7f);

    float y = top + 22.0f;
    TextIn(rt_, fmtTitle_, L"本学期", D2D1::RectF(20.0f, y, 220.0f, y + 24.0f), kInk);
    y += 34.0f;

    auto line = [&](const wchar_t* label, const std::wstring& value) {
        TextIn(rt_, fmtSmall_, label, D2D1::RectF(20.0f, y, 110.0f, y + 20.0f), kInk2);
        TextIn(rt_, fmtBody_, value, D2D1::RectF(110.0f, y, 220.0f, y + 20.0f), kInk2,
               DWRITE_TEXT_ALIGNMENT_TRAILING);
        y += 26.0f;
    };

    wchar_t startText[32] = {};
    swprintf_s(startText, L"%04d-%02d-%02d", state.tt.startYear, state.tt.startMonth,
               state.tt.startDay);
    line(L"开学日期", startText);
    line(L"当前周次", L"第 " + std::to_wstring(state.tt.currentWeek) + L" 周");
    line(L"学期周数", std::to_wstring(state.tt.totalWeeks) + L" 周");

    y += 10.0f;
    LineR(rt_, 20.0f, y, 220.0f, y, kLine, 0.9f);
    y += 18.0f;

    int count = 0;
    for (const CourseItem& item : state.tt.items) {
        if (IsVisibleOn(item, state.viewWeek)) {
            ++count;
        }
    }

    TextIn(rt_, fmtTitle_, L"第 " + std::to_wstring(state.viewWeek) + L" 周",
           D2D1::RectF(20.0f, y, 220.0f, y + 24.0f), kInk);
    y += 32.0f;
    TextIn(rt_, fmtBody_, L"共 " + std::to_wstring(count) + L" 门课",
           D2D1::RectF(20.0f, y, 220.0f, y + 20.0f), kInk2);
    y += 26.0f;

    const wchar_t* hint = (state.viewWeek == state.tt.currentWeek) ? L"已与系统时间同步"
                                                                  : L"正在查看非本周课表";
    TextIn(rt_, fmtSmall_, hint, D2D1::RectF(20.0f, y, 220.0f, y + 18.0f), kInk3);

    TextIn(rt_, fmtSmall_, L"点空白格子新增课程", D2D1::RectF(20.0f, heightDip_ - kStatusH - 62.0f,
                                                        220.0f, heightDip_ - kStatusH - 46.0f),
           kInk2);
    TextIn(rt_, fmtSmall_, L"点卡片编辑或删除", D2D1::RectF(20.0f, heightDip_ - kStatusH - 42.0f,
                                                      220.0f, heightDip_ - kStatusH - 26.0f),
           kInk2);
}

void Renderer::DrawWeekHeader(AppState& state) {
    const LayoutInfo& L = state.layout;
    const float midY = (L.weekHeader.top + L.weekHeader.bottom) / 2.0f;
    const float centerX = (L.weekHeader.left + L.weekHeader.right) / 2.0f;

    ID2D1SolidColorBrush* brush = nullptr;
    if (SUCCEEDED(rt_->CreateSolidColorBrush(Rgb(state.hoverPrev ? kInk : kInk2), &brush))) {
        ID2D1PathGeometry* path = nullptr;
        ID2D1GeometrySink* sink = nullptr;
        const float x = centerX - 62.0f;
        if (SUCCEEDED(d2d_->CreatePathGeometry(&path)) && SUCCEEDED(path->Open(&sink))) {
            sink->BeginFigure(D2D1::Point2F(x + 9.0f, midY - 9.0f), D2D1_FIGURE_BEGIN_FILLED);
            sink->AddLine(D2D1::Point2F(x, midY));
            sink->AddLine(D2D1::Point2F(x + 9.0f, midY + 9.0f));
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            sink->Close();
            rt_->FillGeometry(path, brush);
            sink->Release();
            path->Release();
        }
        brush->Release();
    }

    if (SUCCEEDED(rt_->CreateSolidColorBrush(Rgb(state.hoverNext ? kInk : kInk2), &brush))) {
        ID2D1PathGeometry* path = nullptr;
        ID2D1GeometrySink* sink = nullptr;
        const float x = centerX + 53.0f;
        if (SUCCEEDED(d2d_->CreatePathGeometry(&path)) && SUCCEEDED(path->Open(&sink))) {
            sink->BeginFigure(D2D1::Point2F(x, midY - 9.0f), D2D1_FIGURE_BEGIN_FILLED);
            sink->AddLine(D2D1::Point2F(x + 9.0f, midY));
            sink->AddLine(D2D1::Point2F(x, midY + 9.0f));
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            sink->Close();
            rt_->FillGeometry(path, brush);
            sink->Release();
            path->Release();
        }
        brush->Release();
    }

    TextIn(rt_, fmtWeek_, L"第 " + std::to_wstring(state.viewWeek) + L" 周",
           D2D1::RectF(centerX - 56.0f, midY - 18.0f, centerX + 56.0f, midY + 18.0f), kInk,
           DWRITE_TEXT_ALIGNMENT_CENTER);

    FillRoundR(rt_, L.todayChip, 13.0f, state.hoverToday ? 0xE4E7F1 : kAccentSoft, 0.95f);
    TextIn(rt_, fmtSmall_, L"本周", L.todayChip, kAccent, DWRITE_TEXT_ALIGNMENT_CENTER);
}

void Renderer::DrawGrid(AppState& state) {
    const LayoutInfo& L = state.layout;
    const PeriodInfo* table = PeriodTable();

    const D2D1_RECT_F panel = D2D1::RectF(L.gridX - 14.0f, L.dayHeader.top - 8.0f,
                                          L.dayHeader.right + 14.0f, L.gridView.bottom + 8.0f);
    FillRoundR(rt_, panel, 18.0f, 0xFFFFFF, 0.93f);
    StrokeRoundR(rt_, panel, 18.0f, 0xFFFFFF, 0.75f, 1.4f);

    SYSTEMTIME local = {};
    GetLocalTime(&local);
    int today = static_cast<int>(local.wDayOfWeek);
    today = (today == 0) ? 7 : today;

    for (int d = 0; d < 7; ++d) {
        const float x = L.gridX + L.timeColW + d * L.colW;
        const bool isToday = (d + 1) == today;
        if (isToday) {
            FillRoundR(rt_, D2D1::RectF(x + 8.0f, L.dayHeader.top + 2.0f, x + L.colW - 8.0f,
                                        L.dayHeader.bottom - 2.0f),
                       12.0f, kAccentSoft, 0.95f);
        }
        TextIn(rt_, fmtBody_, kDayNames[d],
               D2D1::RectF(x, L.dayHeader.top, x + L.colW, L.dayHeader.bottom),
               isToday ? kAccent : kInk2, DWRITE_TEXT_ALIGNMENT_CENTER);
    }

    rt_->PushAxisAlignedClip(L.gridView, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

    const float contentTop = L.rowsTop - static_cast<float>(state.scroll);
    const float x0 = L.gridX;
    const float xRight = L.dayHeader.right;

    for (int p = 0; p < kPeriodCount; ++p) {
        const float y = contentTop + p * kRowH;
        if (y > L.gridView.bottom || y + kRowH < L.gridView.top) {
            continue;
        }
        TextIn(rt_, fmtBody_, std::to_wstring(p + 1),
               D2D1::RectF(x0, y + 2.0f, x0 + L.timeColW, y + 22.0f), kInk2,
               DWRITE_TEXT_ALIGNMENT_CENTER);
        TextIn(rt_, fmtTiny_, U8(table[p].begin),
               D2D1::RectF(x0, y + 21.0f, x0 + L.timeColW, y + 34.0f), kInk3,
               DWRITE_TEXT_ALIGNMENT_CENTER);
        TextIn(rt_, fmtTiny_, U8(table[p].end),
               D2D1::RectF(x0, y + 32.0f, x0 + L.timeColW, y + 45.0f), kInk3,
               DWRITE_TEXT_ALIGNMENT_CENTER);
    }

    for (int p = 0; p <= kPeriodCount; ++p) {
        const float y = contentTop + p * kRowH;
        if (y < L.gridView.top - 1.0f || y > L.gridView.bottom + 1.0f) {
            continue;
        }
        LineR(rt_, x0 + L.timeColW, y, xRight, y, kLineSoft, 1.0f);
    }

    for (int d = 0; d <= 7; ++d) {
        const float x = x0 + L.timeColW + d * L.colW;
        LineR(rt_, x, L.gridView.top, x, L.gridView.bottom, kLineSoft, 1.0f);
    }

    for (std::size_t i = 0; i < state.tt.items.size(); ++i) {
        const CourseItem& item = state.tt.items[i];
        if (!IsVisibleOn(item, state.viewWeek)) {
            continue;
        }
        const float x = x0 + L.timeColW + (item.day - 1) * L.colW + 3.0f;
        const float y = contentTop + (item.period - 1) * kRowH + 3.0f;
        const float w = L.colW - 6.0f;
        const float h = item.span * kRowH - 6.0f;
        if (y + h < L.gridView.top || y > L.gridView.bottom) {
            continue;
        }

        const D2D1_RECT_F card = D2D1::RectF(x, y, x + w, y + h);
        const UINT32 fill =
            kCardFills[((item.color % kCardFillCount) + kCardFillCount) % kCardFillCount];
        const bool hovered = (static_cast<int>(i) == state.hoverItem);
        FillRoundR(rt_, card, 12.0f, fill, hovered ? 1.0f : 0.99f);

        const float innerW = w - 16.0f;
        const bool showRoom = !item.room.empty() && h >= 58.0f;
        const float roomSpace = showRoom ? 18.0f : 0.0f;
        const int maxLines = std::max(1, static_cast<int>((h - roomSpace - 12.0f) / 16.0f));
        const std::wstring wrapped = WrapW(U8(item.name), innerW, 12.0f, maxLines);

        const float roomH = showRoom ? 18.0f : 0.0f;
        TextIn(rt_, fmtCard_, wrapped,
               D2D1::RectF(x + 8.0f, y + 6.0f, x + w - 8.0f, y + h - roomH - 6.0f), 0xFFFFFF,
               DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, 0.98f);
        if (showRoom) {
            TextIn(rt_, fmtSmall_, U8(item.room),
                   D2D1::RectF(x + 8.0f, y + h - roomH - 4.0f, x + w - 8.0f, y + h - 4.0f),
                   0xFFFFFF, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                   0.85f);
        }
    }

    rt_->PopAxisAlignedClip();
}

void Renderer::DrawScrollbar(AppState& state) {
    if (state.maxScroll <= 0) {
        return;
    }
    const LayoutInfo& L = state.layout;
    const float trackX = L.dayHeader.right + 6.0f;
    const float trackTop = L.gridView.top;
    const float trackBottom = L.gridView.bottom;
    const float trackH = trackBottom - trackTop;
    if (trackH <= 10.0f) {
        return;
    }

    const float contentH = kPeriodCount * kRowH;
    const float thumbH = std::max(28.0f, trackH * (trackH / contentH));
    const float travel = trackH - thumbH;
    const float progress =
        static_cast<float>(state.scroll) / static_cast<float>(state.maxScroll);
    const float thumbTop = trackTop + travel * progress;

    FillRoundR(rt_, D2D1::RectF(trackX, trackTop, trackX + 6.0f, trackBottom), 3.0f, 0x000000,
               0.06f);
    FillRoundR(rt_, D2D1::RectF(trackX, thumbTop, trackX + 6.0f, thumbTop + thumbH), 3.0f,
               0x000000, 0.24f);
}

void Renderer::DrawStatusBar(AppState& state) {
    const float top = heightDip_ - kStatusH;
    FillR(rt_, D2D1::RectF(0.0f, top, widthDip_, heightDip_), 0xFFFFFF, 0.62f);
    LineR(rt_, 0.0f, top, widthDip_, top, kLine, 0.9f);

    int count = 0;
    for (const CourseItem& item : state.tt.items) {
        if (IsVisibleOn(item, state.viewWeek)) {
            ++count;
        }
    }

    const std::wstring text = L"第 " + std::to_wstring(state.viewWeek) + L" 周 · " +
                              std::to_wstring(count) + L" 门课 · 点击卡片可编辑，滚轮可上下浏览";
    TextIn(rt_, fmtSmall_, text, D2D1::RectF(16.0f, top, widthDip_ - 80.0f, heightDip_), kInk3);
    TextIn(rt_, fmtSmall_, L"v0.2",
           D2D1::RectF(widthDip_ - 80.0f, top, widthDip_ - 16.0f, heightDip_), kInk3,
           DWRITE_TEXT_ALIGNMENT_TRAILING);
}

int Renderer::ItemAt(const AppState& state, float x, float y) const {
    const LayoutInfo& L = state.layout;
    const float contentTop = L.rowsTop - static_cast<float>(state.scroll);
    for (std::size_t i = 0; i < state.tt.items.size(); ++i) {
        const CourseItem& item = state.tt.items[i];
        if (!IsVisibleOn(item, state.viewWeek)) {
            continue;
        }
        const float cx = L.gridX + L.timeColW + (item.day - 1) * L.colW + 3.0f;
        const float cy = contentTop + (item.period - 1) * kRowH + 3.0f;
        const D2D1_RECT_F card =
            D2D1::RectF(cx, cy, cx + L.colW - 6.0f, cy + item.span * kRowH - 6.0f);
        if (HitTest(card, x, y)) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

bool Renderer::CellAt(const AppState& state, float x, float y, int& day, int& period) const {
    const LayoutInfo& L = state.layout;
    if (x < L.gridX + L.timeColW || x > L.dayHeader.right) {
        return false;
    }
    if (y < L.rowsTop || y > L.gridView.bottom) {
        return false;
    }
    day = static_cast<int>((x - L.gridX - L.timeColW) / L.colW) + 1;
    const float inContent = y - L.rowsTop + static_cast<float>(state.scroll);
    period = static_cast<int>(inContent / kRowH) + 1;
    if (day < 1 || day > 7 || period < 1 || period > kPeriodCount) {
        return false;
    }
    return true;
}
