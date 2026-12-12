#include "app/ui/dialogs.h"

#include <commctrl.h>

#include <cwchar>
#include <cwctype>
#include <utility>

namespace smartschedule::desktop {
namespace {

constexpr int kIdConfirm = 1;
constexpr int kIdCancel = 2;
constexpr int kIdAdd = 10;
constexpr int kIdEdit = 11;
constexpr int kIdDelete = 12;

const wchar_t* const kFormClass = L"SmartScheduleFormWindow";
const wchar_t* const kListClass = L"SmartScheduleListWindow";

HFONT uiFont() {
    static HFONT font = nullptr;
    if (font != nullptr) return font;
    NONCLIENTMETRICSW metrics{};
    metrics.cbSize = sizeof(metrics);
    if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0)) {
        HDC screen = GetDC(nullptr);
        const int dpi = screen != nullptr ? GetDeviceCaps(screen, LOGPIXELSY) : 96;
        if (screen != nullptr) ReleaseDC(nullptr, screen);
        metrics.lfMessageFont.lfHeight = -MulDiv(10, dpi, 72);
        metrics.lfMessageFont.lfWeight = FW_NORMAL;
        font = CreateFontIndirectW(&metrics.lfMessageFont);
    }
    if (font == nullptr) font = static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
    return font;
}

int scaled(HWND window, int value) {
    const UINT dpi = window != nullptr ? GetDpiForWindow(window) : GetDpiForSystem();
    return MulDiv(value, static_cast<int>(dpi == 0 ? 96 : dpi), 96);
}

void applyFont(HWND control) {
    SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(uiFont()), TRUE);
}

std::wstring trim(const std::wstring& text) {
    std::size_t begin = 0, end = text.size();
    while (begin < end && std::iswspace(text[begin]) != 0) ++begin;
    while (end > begin && std::iswspace(text[end - 1]) != 0) --end;
    return text.substr(begin, end - begin);
}

std::wstring controlText(HWND control) {
    const int length = GetWindowTextLengthW(control);
    std::wstring text(static_cast<std::size_t>(length) + 1, L'\0');
    GetWindowTextW(control, text.data(), length + 1);
    text.resize(static_cast<std::size_t>(length));
    return text;
}

void centerOver(HWND window, HWND owner) {
    RECT windowRect{}, ownerRect{};
    GetWindowRect(window, &windowRect);
    if (owner == nullptr || IsWindowVisible(owner) == FALSE) {
        const int width = windowRect.right - windowRect.left;
        const int height = windowRect.bottom - windowRect.top;
        const int screenW = GetSystemMetrics(SM_CXSCREEN);
        const int screenH = GetSystemMetrics(SM_CYSCREEN);
        SetWindowPos(window, nullptr, (screenW - width) / 2, (screenH - height) / 2, 0, 0,
                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        return;
    }
    GetWindowRect(owner, &ownerRect);
    const int width = windowRect.right - windowRect.left;
    const int height = windowRect.bottom - windowRect.top;
    const int x = ownerRect.left + ((ownerRect.right - ownerRect.left) - width) / 2;
    const int y = ownerRect.top + ((ownerRect.bottom - ownerRect.top) - height) / 2;
    SetWindowPos(window, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

// Nested modal loop shared by both windows. Enter/Escape are mapped to the
// confirm/cancel commands because these are plain popup windows, not dialogs.
void runModal(HWND window, HWND owner, int confirmId, int cancelId, HWND focusTarget) {
    EnableWindow(owner, FALSE);
    ShowWindow(window, SW_SHOW);
    SetForegroundWindow(window);
    if (focusTarget != nullptr) SetFocus(focusTarget);
    MSG message{};
    while (IsWindow(window) != FALSE && GetMessageW(&message, nullptr, 0, 0) > 0) {
        if (message.message == WM_KEYDOWN && GetAncestor(message.hwnd, GA_ROOT) == window) {
            if (message.wParam == VK_RETURN && confirmId >= 0) {
                SendMessageW(window, WM_COMMAND, static_cast<WPARAM>(confirmId), 0);
                continue;
            }
            if (message.wParam == VK_ESCAPE) {
                SendMessageW(window, WM_COMMAND, static_cast<WPARAM>(cancelId), 0);
                continue;
            }
        }
        if (IsDialogMessageW(window, &message) == FALSE) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    if (owner != nullptr) {
        EnableWindow(owner, TRUE);
        SetActiveWindow(owner);
    }
}

struct FormState {
    std::vector<FormField>* fields = nullptr;
    std::vector<HWND>* inputs = nullptr;
    bool accepted = false;
};

bool validateAndCollect(HWND window, FormState& state) {
    for (std::size_t index = 0; index < state.fields->size(); ++index) {
        FormField& field = (*state.fields)[index];
        HWND input = (*state.inputs)[index];
        if (field.kind == FieldKind::Choice) {
            const int selection = static_cast<int>(SendMessageW(input, CB_GETCURSEL, 0, 0));
            if (selection < 0 && !field.choices.empty()) {
                MessageBoxW(window, (field.label + L" 必须选择一个选项。").c_str(), L"输入校验",
                            MB_OK | MB_ICONWARNING);
                SetFocus(input);
                return false;
            }
            field.selected = selection < 0 ? 0 : static_cast<std::size_t>(selection);
            continue;
        }
        field.value = trim(controlText(input));
        if (field.value.empty()) {
            MessageBoxW(window, (field.label + L" 不能为空。").c_str(), L"输入校验", MB_OK | MB_ICONWARNING);
            SetFocus(input);
            return false;
        }
        if (field.kind != FieldKind::Integer) continue;
        wchar_t* end = nullptr;
        const long value = std::wcstol(field.value.c_str(), &end, 10);
        if (end == nullptr || *end != L'\0' || value < field.minValue || value > field.maxValue) {
            const std::wstring message = field.label + L" 必须是 " + std::to_wstring(field.minValue) + L" 到 " +
                                         std::to_wstring(field.maxValue) + L" 之间的整数。";
            MessageBoxW(window, message.c_str(), L"输入校验", MB_OK | MB_ICONWARNING);
            SetFocus(input);
            return false;
        }
        field.value = std::to_wstring(value);
    }
    return true;
}

LRESULT CALLBACK formProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* state = reinterpret_cast<FormState*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        state = static_cast<FormState*>(create->lpCreateParams);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
        return DefWindowProcW(window, message, wParam, lParam);
    }
    if (state == nullptr) return DefWindowProcW(window, message, wParam, lParam);
    switch (message) {
    case WM_COMMAND:
        switch (LOWORD(wParam)) {
        case kIdConfirm:
            if (validateAndCollect(window, *state)) {
                state->accepted = true;
                DestroyWindow(window);
            }
            return 0;
        case kIdCancel: DestroyWindow(window); return 0;
        default: return 0;
        }
    case WM_CLOSE: DestroyWindow(window); return 0;
    default: return DefWindowProcW(window, message, wParam, lParam);
    }
}

void ensureClass(const wchar_t* name, WNDPROC procedure) {
    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.lpfnWndProc = procedure;
    windowClass.hInstance = GetModuleHandleW(nullptr);
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
    windowClass.lpszClassName = name;
    if (RegisterClassExW(&windowClass) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return;
}

HWND createPopup(const wchar_t* className, const std::wstring& title, HWND owner, int clientWidth,
                 int clientHeight, void* parameter, DWORD extraStyle) {
    RECT rect{0, 0, clientWidth, clientHeight};
    const DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU;
    AdjustWindowRectEx(&rect, style, FALSE, extraStyle);
    const int width = rect.right - rect.left;
    const int height = rect.bottom - rect.top;
    HWND window = CreateWindowExW(extraStyle, className, title.c_str(), style, CW_USEDEFAULT, CW_USEDEFAULT,
                                  width, height, owner, nullptr, GetModuleHandleW(nullptr), parameter);
    if (window != nullptr) centerOver(window, owner);
    return window;
}

HWND createButton(HWND parent, const wchar_t* text, int id, int x, int y, int width, int height,
                  bool defaultButton) {
    HWND button = CreateWindowExW(0, L"BUTTON", text,
                                  WS_CHILD | WS_VISIBLE | WS_TABSTOP | (defaultButton ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON),
                                  x, y, width, height, parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                  GetModuleHandleW(nullptr), nullptr);
    applyFont(button);
    return button;
}

// ---------------------------------------------------------------- list window

struct ListState {
    const ListWindow* spec = nullptr;
    HWND list = nullptr;
    bool busy = false;
};

void fillList(ListState& state) {
    if (state.list == nullptr || state.spec == nullptr) return;
    SendMessageW(state.list, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(state.list);
    if (state.spec->rows) {
        const auto rows = state.spec->rows();
        for (std::size_t index = 0; index < rows.size(); ++index) {
            const auto& cells = rows[index];
            LVITEMW item{};
            item.mask = LVIF_TEXT;
            item.iItem = static_cast<int>(index);
            item.pszText = const_cast<wchar_t*>(cells.empty() ? L"" : cells[0].c_str());
            ListView_InsertItem(state.list, &item);
            for (std::size_t column = 1; column < cells.size(); ++column)
                ListView_SetItemText(state.list, static_cast<int>(index), static_cast<int>(column),
                                     const_cast<wchar_t*>(cells[column].c_str()));
        }
    }
    SendMessageW(state.list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(state.list, nullptr, TRUE);
}

int selectedRow(HWND list) { return ListView_GetNextItem(list, -1, LVNI_SELECTED); }

LRESULT CALLBACK listProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* state = reinterpret_cast<ListState*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        state = static_cast<ListState*>(create->lpCreateParams);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
        return DefWindowProcW(window, message, wParam, lParam);
    }
    if (state == nullptr || state->spec == nullptr) return DefWindowProcW(window, message, wParam, lParam);
    switch (message) {
    case WM_COMMAND:
        switch (LOWORD(wParam)) {
        case kIdAdd:
            if (!state->busy && state->spec->onAdd) {
                state->busy = true;
                state->spec->onAdd();
                state->busy = false;
                fillList(*state);
            }
            return 0;
        case kIdEdit: {
            const int row = selectedRow(state->list);
            if (row < 0) {
                MessageBoxW(window, L"请先在列表中选择一行。", L"提示", MB_OK | MB_ICONINFORMATION);
                return 0;
            }
            if (!state->busy && state->spec->onEdit) {
                state->busy = true;
                state->spec->onEdit(static_cast<std::size_t>(row));
                state->busy = false;
                fillList(*state);
            }
            return 0;
        }
        case kIdDelete: {
            const int row = selectedRow(state->list);
            if (row < 0) {
                MessageBoxW(window, L"请先在列表中选择一行。", L"提示", MB_OK | MB_ICONINFORMATION);
                return 0;
            }
            if (!state->busy && state->spec->onDelete) {
                state->busy = true;
                state->spec->onDelete(static_cast<std::size_t>(row));
                state->busy = false;
                fillList(*state);
            }
            return 0;
        }
        case kIdCancel: DestroyWindow(window); return 0;
        default: return 0;
        }
    case WM_CLOSE: DestroyWindow(window); return 0;
    default: return DefWindowProcW(window, message, wParam, lParam);
    }
}

}  // namespace

bool showForm(HWND owner, const std::wstring& title, std::vector<FormField>& fields) {
    if (fields.empty()) return false;
    ensureClass(kFormClass, formProc);
    INITCOMMONCONTROLSEX controls{};
    controls.dwSize = sizeof(controls);
    controls.dwICC = ICC_STANDARD_CLASSES;
    InitCommonControlsEx(&controls);

    FormState state;
    state.fields = &fields;
    std::vector<HWND> inputs(fields.size(), nullptr);
    state.inputs = &inputs;

    const int margin = scaled(owner, 18);
    const int rowHeight = scaled(owner, 34);
    const int labelWidth = scaled(owner, 130);
    const int clientWidth = scaled(owner, 520);
    const int clientHeight = margin * 2 + static_cast<int>(fields.size()) * rowHeight + scaled(owner, 50);
    HWND window = createPopup(kFormClass, title, owner, clientWidth, clientHeight, &state,
                              WS_EX_DLGMODALFRAME | WS_EX_CONTROLPARENT);
    if (window == nullptr) return false;

    const int inputX = margin + labelWidth;
    const int inputWidth = clientWidth - inputX - margin;
    const int inputHeight = scaled(owner, 26);
    for (std::size_t index = 0; index < fields.size(); ++index) {
        const int top = margin + static_cast<int>(index) * rowHeight;
        HWND label = CreateWindowExW(0, L"STATIC", fields[index].label.c_str(),
                                     WS_CHILD | WS_VISIBLE | SS_LEFT, margin, top + scaled(owner, 5), labelWidth,
                                     inputHeight, window, nullptr, GetModuleHandleW(nullptr), nullptr);
        applyFont(label);
        if (fields[index].kind == FieldKind::Choice) {
            HWND combo = CreateWindowExW(0, L"COMBOBOX", L"",
                                         WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST,
                                         inputX, top, inputWidth, inputHeight * 8, window,
                                         reinterpret_cast<HMENU>(static_cast<INT_PTR>(100 + index)),
                                         GetModuleHandleW(nullptr), nullptr);
            applyFont(combo);
            for (const auto& choice : fields[index].choices)
                SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(choice.c_str()));
            const std::size_t selection = fields[index].selected < fields[index].choices.size()
                                              ? fields[index].selected
                                              : 0;
            SendMessageW(combo, CB_SETCURSEL, selection, 0);
            inputs[index] = combo;
        } else {
            HWND edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", fields[index].value.c_str(),
                                        WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL, inputX, top,
                                        inputWidth, inputHeight, window,
                                        reinterpret_cast<HMENU>(static_cast<INT_PTR>(100 + index)),
                                        GetModuleHandleW(nullptr), nullptr);
            applyFont(edit);
            inputs[index] = edit;
        }
    }

    const int buttonWidth = scaled(owner, 96);
    const int buttonHeight = scaled(owner, 30);
    const int buttonTop = clientHeight - margin - buttonHeight + scaled(owner, 8);
    createButton(window, L"确定", kIdConfirm, clientWidth - margin - buttonWidth * 2 - scaled(owner, 10),
                 buttonTop, buttonWidth, buttonHeight, true);
    createButton(window, L"取消", kIdCancel, clientWidth - margin - buttonWidth, buttonTop, buttonWidth,
                 buttonHeight, false);

    runModal(window, owner, kIdConfirm, kIdCancel, inputs.empty() ? nullptr : inputs.front());
    return state.accepted;
}

void showListWindow(HWND owner, const ListWindow& window) {
    ensureClass(kListClass, listProc);
    INITCOMMONCONTROLSEX controls{};
    controls.dwSize = sizeof(controls);
    controls.dwICC = ICC_LISTVIEW_CLASSES;
    InitCommonControlsEx(&controls);

    ListState state;
    state.spec = &window;

    const int margin = scaled(owner, 14);
    const int buttonHeight = scaled(owner, 30);
    const int footer = scaled(owner, 26);
    const int clientWidth = scaled(owner, 660);
    const int clientHeight = scaled(owner, 420);
    HWND dialog = createPopup(kListClass, window.title, owner, clientWidth, clientHeight, &state,
                              WS_EX_DLGMODALFRAME | WS_EX_CONTROLPARENT);
    if (dialog == nullptr) return;

    const int listHeight = clientHeight - margin * 2 - buttonHeight - footer;
    HWND list = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
                                WS_CHILD | WS_VISIBLE | WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL |
                                    LVS_SHOWSELALWAYS,
                                margin, margin, clientWidth - margin * 2, listHeight, dialog,
                                reinterpret_cast<HMENU>(static_cast<INT_PTR>(1000)), GetModuleHandleW(nullptr),
                                nullptr);
    applyFont(list);
    ListView_SetExtendedListViewStyle(list, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES);
    for (std::size_t index = 0; index < window.columns.size(); ++index) {
        LVCOLUMNW column{};
        column.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
        column.iSubItem = static_cast<int>(index);
        column.cx = scaled(owner, index < window.widths.size() ? window.widths[index] : 140);
        column.pszText = const_cast<wchar_t*>(window.columns[index].c_str());
        ListView_InsertColumn(list, static_cast<int>(index), &column);
    }
    state.list = list;

    if (!window.hint.empty()) {
        HWND hint = CreateWindowExW(0, L"STATIC", window.hint.c_str(), WS_CHILD | WS_VISIBLE | SS_LEFT, margin,
                                    margin + listHeight + scaled(owner, 6), clientWidth - margin * 2, footer,
                                    dialog, nullptr, GetModuleHandleW(nullptr), nullptr);
        applyFont(hint);
    }

    const int buttonWidth = scaled(owner, 92);
    const int buttonTop = clientHeight - margin - buttonHeight;
    int left = margin;
    const std::pair<const wchar_t*, int> buttons[] = {
        {L"新增", kIdAdd}, {L"编辑", kIdEdit}, {L"删除", kIdDelete}};
    for (const auto& [label, id] : buttons) {
        createButton(dialog, label, id, left, buttonTop, buttonWidth, buttonHeight, id == kIdAdd);
        left += buttonWidth + scaled(owner, 8);
    }
    createButton(dialog, L"关闭", kIdCancel, clientWidth - margin - buttonWidth, buttonTop, buttonWidth,
                 buttonHeight, false);

    fillList(state);
    runModal(dialog, owner, kIdEdit, kIdCancel, list);
}

}  // namespace smartschedule::desktop
