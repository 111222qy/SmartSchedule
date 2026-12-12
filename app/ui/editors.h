#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "app/session.h"

#include <filesystem>

namespace smartschedule::desktop {

bool editSemester(HWND owner, Session& session);
void manageTeachers(HWND owner, Session& session);
void manageGroups(HWND owner, Session& session);
void manageClassrooms(HWND owner, Session& session);
void manageCourses(HWND owner, Session& session);
void manageEntries(HWND owner, Session& session);
bool addEntry(HWND owner, Session& session, int weekday, int period);
bool exportWeekCsv(HWND owner, Session& session, int week);
void showSessionError(HWND owner, const Session& session);
void showInformation(HWND owner, const std::wstring& text);

}  // namespace smartschedule::desktop
