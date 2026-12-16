# Win32 window + DX12 present of the CPU globe framebuffer (Windows / MSVC).
#
# Standalone:
#   cmake -S src/platform -B build/platform -G "Visual Studio 18 2026" -A x64
#   cmake --build build/platform --config Release
#   .\build\platform\Release\gsg_blank.exe

set(_gsg_platform_standalone FALSE)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  set(_gsg_platform_standalone TRUE)
  cmake_minimum_required(VERSION 3.20)
  if(NOT CMAKE_HOST_WIN32)
    message(FATAL_ERROR
      "src/platform requires Windows (Win32 + DirectX 12 / MSVC). "
      "Cannot configure the blank window target on this host.")
  endif()
  project(gsg_platform_dx12 LANGUAGES CXX)
  set(CMAKE_CXX_STANDARD 20)
  set(CMAKE_CXX_STANDARD_REQUIRED ON)
  set(CMAKE_CXX_EXTENSIONS OFF)
endif()

if(NOT WIN32)
  message(STATUS "gsg_platform: skipped (Win32 only)")
  return()
endif()

if(_gsg_platform_standalone)
  # CPU content stack used by gsg_blank (GameClock via ui; borders + globe).
  # Do not add_subdirectory(src/sim): foundation sim may require gsg::data.
  # ui embeds calendar/clock sources when gsg::sim is absent.
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../text" gsg_text_build)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../ui" gsg_ui_build)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../draw" gsg_draw_build)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../borders" gsg_borders_build)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../globe" gsg_globe_build)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../render" gsg_render_build)
endif()

add_library(gsg_platform
  src/window.cpp
)
add_library(gsg::platform ALIAS gsg_platform)

target_include_directories(gsg_platform
  PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_compile_features(gsg_platform PUBLIC cxx_std_20)

target_compile_definitions(gsg_platform
  PUBLIC
    NOMINMAX
    WIN32_LEAN_AND_MEAN
    UNICODE
    _UNICODE
)

target_link_libraries(gsg_platform
  PUBLIC
    user32
    gdi32
)

if(MSVC)
  target_compile_options(gsg_platform PRIVATE /W4 /permissive- /Zc:__cplusplus)
endif()

# Windows executable: CPU shaded globe presented via DX12 texture copy.
add_executable(gsg_blank WIN32
  src/blank_main.cpp
)
target_link_libraries(gsg_blank PRIVATE gsg::platform gsg::render gsg::globe
                      gsg::borders)
target_compile_features(gsg_blank PRIVATE cxx_std_20)
if(MSVC)
  target_compile_options(gsg_blank PRIVATE /W4 /permissive- /Zc:__cplusplus)
endif()

if(NOT GSG_BORDERS_DATA_DIR)
  set(GSG_BORDERS_DATA_DIR
      "${CMAKE_CURRENT_SOURCE_DIR}/../../data/borders")
endif()
target_compile_definitions(gsg_blank
  PRIVATE
    GSG_BORDERS_MANIFEST="${GSG_BORDERS_DATA_DIR}/manifest.gsgbm"
)
