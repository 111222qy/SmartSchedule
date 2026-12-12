#pragma once
#include "app/session.h"
#include "app/ui/dialogs.h"

namespace smartschedule::desktop {
void showPlanning(HWND owner, Session& session);
void showSavedPlanning(HWND owner, Session& session);
struct PlanningSmokeResult {
    bool previewPopulated = false;
    bool generationPreservedSchedule = false;
    bool confirmationSaved = false;
};
PlanningSmokeResult testPlanningUi(HWND owner, Session& session);
} // namespace smartschedule::desktop
