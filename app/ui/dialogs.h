#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace smartschedule::desktop {

enum class FieldKind { Text, Integer, Choice };

struct FormField {
    std::wstring label;
    FieldKind kind = FieldKind::Text;
    std::wstring value;
    std::vector<std::wstring> choices;
    std::size_t selected = 0;
    int minValue = 0;
    int maxValue = 0;

    FormField() = default;
    FormField(std::wstring labelText, FieldKind fieldKind, std::wstring initial)
        : label(std::move(labelText)), kind(fieldKind), value(std::move(initial)) {}
    FormField(std::wstring labelText, FieldKind fieldKind, std::wstring initial,
              std::vector<std::wstring> options, std::size_t preselected, int minimum, int maximum)
        : label(std::move(labelText)), kind(fieldKind), value(std::move(initial)), choices(std::move(options)),
          selected(preselected), minValue(minimum), maxValue(maximum) {}
};

// Modal form: returns true when the user confirmed every field. Integer fields
// are range checked and text fields must not be blank.
bool showForm(HWND owner, const std::wstring& title, std::vector<FormField>& fields);

struct ListWindow {
    std::wstring title;
    std::vector<std::wstring> columns;
    std::vector<int> widths;
    std::function<std::vector<std::vector<std::wstring>>()> rows;
    std::function<void()> onAdd;
    std::function<void(std::size_t)> onEdit;
    std::function<void(std::size_t)> onDelete;
    std::wstring hint;
};

// Modal manager window: list rows plus 新增/编辑/删除, repopulated after every action.
void showListWindow(HWND owner, const ListWindow& window);

}  // namespace smartschedule::desktop
