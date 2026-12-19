cmake_minimum_required(VERSION 3.20)
project(armor_lens CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(MSVC)
  add_compile_options(/W4 /utf-8 /permissive-)
  add_compile_definitions(_CRT_SECURE_NO_WARNINGS NOMINMAX)
  # Static runtime: the exe runs without the VC++ redistributable (portable).
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

add_executable(armor-lens
  src/main.cpp
  src/pkg.cpp
  src/packed_xml.cpp
  src/havok_tag.cpp
  src/collision.cpp
)

add_custom_command(TARGET armor-lens POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
          ${CMAKE_SOURCE_DIR}/viewer/viewer_template.html
          $<TARGET_FILE_DIR:armor-lens>/viewer_template.html)
