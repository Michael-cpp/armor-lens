// On macOS this file is compiled as Objective-C++ (see CMakeLists.txt).
#include "window_limits.h"

#include <algorithm>
#include <cstdint>

#include "sokol_app.h"

#if defined(_WIN32)
#include <windows.h>
#elif defined(__APPLE__)
#import <Cocoa/Cocoa.h>
#else
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#endif

namespace app {

#if defined(_WIN32)

namespace {
int g_minW = 0, g_minH = 0;
WNDPROC g_sokolProc = nullptr;

// sokol's window procedure, plus WM_GETMINMAXINFO for the minimum size.
LRESULT CALLBACK minSizeProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_GETMINMAXINFO) {
        UINT dpi = GetDpiForWindow(hwnd);
        RECT r = {0, 0, MulDiv(g_minW, (int)dpi, 96), MulDiv(g_minH, (int)dpi, 96)};
        AdjustWindowRectExForDpi(&r, (DWORD)GetWindowLongW(hwnd, GWL_STYLE), FALSE,
                                 (DWORD)GetWindowLongW(hwnd, GWL_EXSTYLE), dpi);
        MINMAXINFO* mmi = (MINMAXINFO*)lp;
        mmi->ptMinTrackSize.x = r.right - r.left;
        mmi->ptMinTrackSize.y = r.bottom - r.top;
        return 0;
    }
    return CallWindowProcW(g_sokolProc, hwnd, msg, wp, lp);
}
}  // namespace

void setMinimumWindowSize(int width, int height) {
    HWND hwnd = (HWND)sapp_win32_get_hwnd();
    if (!hwnd) return;
    g_minW = width;
    g_minH = height;
    if (!g_sokolProc) g_sokolProc = (WNDPROC)SetWindowLongPtrW(hwnd, GWLP_WNDPROC, (LONG_PTR)minSizeProc);
}

void fitWindowToScreen(float fraction, int minWidth, int minHeight) {
    HWND hwnd = (HWND)sapp_win32_get_hwnd();
    if (!hwnd) return;
    MONITORINFO mi = {sizeof mi};
    if (!GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi)) return;
    const RECT& work = mi.rcWork;  // the screen without the taskbar
    UINT dpi = GetDpiForWindow(hwnd);
    // the minimum is a client-area size: convert it to an outer window size (frame + title bar)
    RECT minR = {0, 0, MulDiv(minWidth, (int)dpi, 96), MulDiv(minHeight, (int)dpi, 96)};
    AdjustWindowRectExForDpi(&minR, (DWORD)GetWindowLongW(hwnd, GWL_STYLE), FALSE, (DWORD)GetWindowLongW(hwnd, GWL_EXSTYLE), dpi);
    int ww = work.right - work.left, wh = work.bottom - work.top;
    int w = std::min(ww, std::max((int)(ww * fraction), (int)(minR.right - minR.left)));
    int h = std::min(wh, std::max((int)(wh * fraction), (int)(minR.bottom - minR.top)));
    SetWindowPos(hwnd, nullptr, work.left + (ww - w) / 2, work.top + (wh - h) / 2, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
}

#elif defined(__APPLE__)

void setMinimumWindowSize(int width, int height) {
    NSWindow* window = (__bridge NSWindow*)sapp_macos_get_window();
    if (window) window.contentMinSize = NSMakeSize(width, height);  // points, already DPI-independent
}

void fitWindowToScreen(float fraction, int minWidth, int minHeight) {
    NSWindow* window = (__bridge NSWindow*)sapp_macos_get_window();
    if (!window || !window.screen) return;
    NSRect work = window.screen.visibleFrame;  // points, without the menu bar and Dock
    NSRect minFrame = [window frameRectForContentRect:NSMakeRect(0, 0, minWidth, minHeight)];
    CGFloat w = std::min(work.size.width, std::max(work.size.width * fraction, minFrame.size.width));
    CGFloat h = std::min(work.size.height, std::max(work.size.height * fraction, minFrame.size.height));
    [window setFrame:NSMakeRect(work.origin.x + (work.size.width - w) / 2, work.origin.y + (work.size.height - h) / 2, w, h)
             display:YES];
}

#else

void setMinimumWindowSize(int width, int height) {
    Window window = (Window)(uintptr_t)sapp_x11_get_window();
    Display* display = XOpenDisplay(nullptr);
    if (!window || !display) {
        if (display) XCloseDisplay(display);
        return;
    }
    XSizeHints* hints = XAllocSizeHints();
    long supplied = 0;
    XGetWMNormalHints(display, window, hints, &supplied);
    hints->flags |= PMinSize;
    hints->min_width = (int)(width * sapp_dpi_scale());
    hints->min_height = (int)(height * sapp_dpi_scale());
    XSetWMNormalHints(display, window, hints);
    XFree(hints);
    XFlush(display);
    XCloseDisplay(display);
}

void fitWindowToScreen(float fraction, int minWidth, int minHeight) {
    Window window = (Window)(uintptr_t)sapp_x11_get_window();
    Display* display = XOpenDisplay(nullptr);
    if (!window || !display) {
        if (display) XCloseDisplay(display);
        return;
    }
    int screen = DefaultScreen(display);
    int sw = DisplayWidth(display, screen), sh = DisplayHeight(display, screen);
    int w = std::min(sw, std::max((int)(sw * fraction), (int)(minWidth * sapp_dpi_scale())));
    int h = std::min(sh, std::max((int)(sh * fraction), (int)(minHeight * sapp_dpi_scale())));
    XMoveResizeWindow(display, window, (sw - w) / 2, (sh - h) / 2, (unsigned)w, (unsigned)h);
    XFlush(display);
    XCloseDisplay(display);
}

#endif

}  // namespace app
