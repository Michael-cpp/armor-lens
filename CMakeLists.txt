cmake_minimum_required(VERSION 3.20)
project(armor_lens CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(MSVC)
  add_compile_definitions(_CRT_SECURE_NO_WARNINGS NOMINMAX WIN32_LEAN_AND_MEAN)
  add_compile_options(/utf-8 /permissive-)
  # Static runtime: the exe runs without the VC++ redistributable (portable).
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  set(WARN /W4)
else()
  set(WARN -Wall -Wextra)
endif()

# ---------------------------------------------------------------- core: game file parsing
add_library(armor-lens-core STATIC
  src/pkg.cpp
  src/packed_xml.cpp
  src/havok_tag.cpp
  src/collision.cpp
  src/vehicle.cpp
)
target_include_directories(armor-lens-core PUBLIC src)
target_compile_options(armor-lens-core PRIVATE ${WARN})

# ---------------------------------------------------------------- third party: sokol + Dear ImGui
add_library(armor-lens-ui STATIC
  src/app/sokol_impl.cpp
  third_party/imgui/imgui.cpp
  third_party/imgui/imgui_draw.cpp
  third_party/imgui/imgui_tables.cpp
  third_party/imgui/imgui_widgets.cpp
)
target_include_directories(armor-lens-ui PUBLIC third_party/sokol third_party/imgui)

if(WIN32)
  target_compile_definitions(armor-lens-ui PUBLIC SOKOL_D3D11)
  target_link_libraries(armor-lens-ui PUBLIC d3d11 dxgi)
elseif(APPLE)
  target_compile_definitions(armor-lens-ui PUBLIC SOKOL_METAL)
  set_source_files_properties(src/app/sokol_impl.cpp PROPERTIES COMPILE_OPTIONS "-x;objective-c++;-fobjc-arc")
  target_link_libraries(armor-lens-ui PUBLIC
    "-framework Cocoa" "-framework QuartzCore" "-framework Metal" "-framework MetalKit")
else()
  target_compile_definitions(armor-lens-ui PUBLIC SOKOL_GLCORE)
  find_package(Threads REQUIRED)
  find_package(X11 REQUIRED)
  find_package(OpenGL REQUIRED)
  target_link_libraries(armor-lens-ui PUBLIC X11::X11 X11::Xi X11::Xcursor OpenGL::GL Threads::Threads ${CMAKE_DL_LIBS} m)
endif()

# ---------------------------------------------------------------- the app
# A console program on every platform, so `armor-lens --check-all` behaves like a normal
# command-line tool. On Windows the manifest stops a console window from appearing when the
# app is started from Explorer.
add_executable(armor-lens src/app/app.cpp)
if(WIN32)
  target_sources(armor-lens PRIVATE src/app/armor-lens.manifest)
endif()
target_link_libraries(armor-lens PRIVATE armor-lens-core armor-lens-ui)
target_compile_options(armor-lens PRIVATE ${WARN})
