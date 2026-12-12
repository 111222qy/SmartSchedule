#pragma once

#include <string>

namespace smartschedule::desktop {

// UTF-8 (domain/storage) and UTF-16 (Win32) conversion helpers.
std::wstring toWide(const std::string& text);
std::string toUtf8(const std::wstring& text);

}  // namespace smartschedule::desktop
