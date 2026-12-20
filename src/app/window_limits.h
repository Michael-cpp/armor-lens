// Native window size helpers (sokol_app has no options for these).
#pragma once

namespace app {

// Keeps the window's client area at least width x height logical pixels (scaled with the
// display's DPI). Call once the window exists (in sokol's init callback).
void setMinimumWindowSize(int width, int height);

// Resizes the window to `fraction` of the work area of the screen it is on (the screen minus
// taskbar / menu bar / Dock), centered there, but never smaller than minWidth x minHeight
// logical pixels. Call once the window exists.
void fitWindowToScreen(float fraction, int minWidth, int minHeight);

}  // namespace app
