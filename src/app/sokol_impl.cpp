// Implementation unit for the vendored sokol headers and their Dear ImGui integration.
// The graphics backend is chosen per platform in CMakeLists.txt (SOKOL_D3D11 / SOKOL_METAL /
// SOKOL_GLCORE). On macOS this file is compiled as Objective-C++.
#define SOKOL_IMPL
#if defined(_WIN32)
#define SOKOL_WIN32_FORCE_MAIN  // console program: main() instead of WinMain()
#endif
#include "sokol_app.h"
#include "sokol_gfx.h"
#include "sokol_glue.h"
#include "sokol_log.h"

#include "imgui.h"
#define SOKOL_IMGUI_IMPL
#include "util/sokol_imgui.h"
