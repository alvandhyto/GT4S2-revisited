#pragma once
// Rows about controls that more than one page has: the Controls (screen_controls.cpp) and Settings > Controls.

#include "gt4r/app/app.h"
#include "gt4r/app/page.h"

namespace gt4r {

// Phones and tablets: the on-screen controls (the shared engine's, input/touch_controls.h) and the phone's own vibration.
void touch_rows(App& app, PageRows& rows);
// How the app reads controllers, every player's: behind another window, Xbox controllers on Windows.
void reading_rows(App& app, PageRows& rows);

} // namespace gt4r
