cmake_minimum_required(VERSION 3.20)
project(armor_lens VERSION 0.1.2 LANGUAGES CXX)
if(WIN32)
  enable_language(RC)  # the exe icon resource
endif()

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
  src/ballistics.cpp
  src/techtree.cpp
  src/localization.cpp
  src/gamedir.cpp
)
target_include_directories(armor-lens-core PUBLIC src)
target_compile_options(armor-lens-core PRIVATE ${WARN})

# ---------------------------------------------------------------- third party: sokol + Dear ImGui
add_library(armor-lens-ui STATIC
  src/app/sokol_impl.cpp
  src/app/textures.cpp
  third_party/imgui/imgui.cpp
  third_party/imgui/imgui_draw.cpp
  third_party/imgui/imgui_tables.cpp
  third_party/imgui/imgui_widgets.cpp
)
target_include_directories(armor-lens-ui PUBLIC third_party/sokol third_party/imgui third_party/stb)
target_link_libraries(armor-lens-ui PUBLIC armor-lens-core)

if(WIN32)
  target_compile_definitions(armor-lens-ui PUBLIC SOKOL_D3D11)
  target_link_libraries(armor-lens-ui PUBLIC d3d11 dxgi ole32 shell32 winhttp)
elseif(APPLE)
  target_compile_definitions(armor-lens-ui PUBLIC SOKOL_METAL)
  set_source_files_properties(src/app/sokol_impl.cpp src/app/folder_picker.cpp src/app/window_limits.cpp src/app/net.cpp PROPERTIES COMPILE_OPTIONS "-x;objective-c++;-fobjc-arc")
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
add_executable(armor-lens
  src/app/app.cpp
  src/app/context.cpp
  src/app/i18n.cpp
  src/app/net.cpp
  src/app/signature.cpp
  src/app/updater.cpp
  src/app/tree_view.cpp
  src/app/viewer.cpp
  src/app/folder_picker.cpp
  src/app/window_limits.cpp
)
if(WIN32)
  target_sources(armor-lens PRIVATE src/app/armor-lens.manifest src/app/armor-lens.rc)
endif()

# The fonts (assets/fonts) are built into the program as byte arrays.
set(FONT_DIR ${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts)
set(FONT_FILES
  font_regular=${FONT_DIR}/PT_Sans-Web-Regular.ttf
  font_bold=${FONT_DIR}/PT_Sans-Web-Bold.ttf
  font_title=${FONT_DIR}/PT_Sans-Narrow-Web-Bold.ttf)
string(REPLACE ";" "|" FONT_FILES_ARG "${FONT_FILES}")  # one argument for the script
set(FONT_CPP ${CMAKE_CURRENT_BINARY_DIR}/generated/font_data.cpp)
add_custom_command(
  OUTPUT ${FONT_CPP}
  COMMAND ${CMAKE_COMMAND} "-DOUT=${FONT_CPP}" "-DFILES=${FONT_FILES_ARG}" -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed.cmake
  DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed.cmake ${FONT_DIR}/PT_Sans-Web-Regular.ttf ${FONT_DIR}/PT_Sans-Web-Bold.ttf
          ${FONT_DIR}/PT_Sans-Narrow-Web-Bold.ttf
  COMMENT "Embedding the fonts"
  VERBATIM)
target_sources(armor-lens PRIVATE ${FONT_CPP})
target_link_libraries(armor-lens PRIVATE armor-lens-core armor-lens-ui)
# The release version (tag v<version>); the update check compares it with the latest release.
target_compile_definitions(armor-lens PRIVATE ARMOR_LENS_VERSION="${PROJECT_VERSION}")
target_compile_options(armor-lens PRIVATE ${WARN})
