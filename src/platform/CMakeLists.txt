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
  # Build 1.0 stack: world data + full simulation, then UI/text/draw/globe.
  # Add data before sim (gsg_sim links gsg_data). UI prefers gsg::sim when present.
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../data" gsg_data_build)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../sim" gsg_sim_build)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../text" gsg_text_build)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../ui" gsg_ui_build)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../draw" gsg_draw_build)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../tactical" gsg_tactical_build)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../borders" gsg_borders_build)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../globe" gsg_globe_build)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../render" gsg_render_build)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../terrain" gsg_terrain_build)
endif()
# Companies on the map (tactical overlay + war room); both need the libraries above.
if(NOT TARGET gsg::tacmap)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../tacmap" gsg_tacmap_build)
endif()
if(NOT TARGET gsg::warroom)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../warroom" gsg_warroom_build)
endif()
# Menus and play pages (portable; split out of blank_main.cpp).
if(NOT TARGET gsg::game)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../game" gsg_game_build)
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
  src/game_app.cpp
  src/menu_screens.cpp
  src/play_screen.cpp
  src/play_draw.cpp
  src/battle_layer.cpp
  src/globe_scene.cpp
  src/startup.cpp
  src/map_render.cpp
  src/region_view.cpp
  src/state_overlays.cpp
)
target_link_libraries(gsg_blank PRIVATE gsg::platform gsg::render gsg::globe
                      gsg::borders gsg::sim gsg::data gsg::ui gsg::draw
                      gsg::text gsg::tacmap gsg::warroom gsg::terrain gsg::tactical
                      gsg::game)
target_compile_features(gsg_blank PRIVATE cxx_std_20)
if(MSVC)
  target_compile_options(gsg_blank PRIVATE /W4 /permissive- /Zc:__cplusplus)
endif()

if(NOT GSG_BORDERS_DATA_DIR)
  set(GSG_BORDERS_DATA_DIR
      "${CMAKE_CURRENT_SOURCE_DIR}/../../data/borders")
endif()
if(NOT GSG_DATA_ROOT)
  set(GSG_DATA_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../data")
  get_filename_component(GSG_DATA_ROOT "${GSG_DATA_ROOT}" ABSOLUTE)
endif()
target_compile_definitions(gsg_blank
  PRIVATE
    GSG_BORDERS_MANIFEST="${GSG_BORDERS_DATA_DIR}/manifest.gsgbm"
    GSG_DEFAULT_WORLD_DIR="${GSG_DATA_ROOT}/world/roster"
    GSG_UI_FONT_PATH="${GSG_DATA_ROOT}/fonts/Inter-Variable.ttf"
    GSG_ICON_FONT_PATH="${GSG_DATA_ROOT}/fonts/tabler-icons-subset.ttf"
    GSG_MONO_FONT_PATH="${GSG_DATA_ROOT}/fonts/JetBrainsMono-Regular.ttf"
    GSG_MONO_BOLD_FONT_PATH="${GSG_DATA_ROOT}/fonts/JetBrainsMono-Bold.ttf"
)

# Offscreen DX12 snapshots of the globe (WARP by default; runs in CI):
#   .\build\platform\Release\gsg_globe_snapshot.exe snapshots
add_executable(gsg_globe_snapshot
  src/globe_snapshot_main.cpp
  src/map_render.cpp
  src/region_view.cpp
  src/state_overlays.cpp
)
target_link_libraries(gsg_globe_snapshot PRIVATE gsg::render gsg::globe
                      gsg::borders gsg::draw gsg::terrain gsg::text
                      gsg::sim gsg::data gsg::warroom gsg::game)
target_compile_features(gsg_globe_snapshot PRIVATE cxx_std_20)
# region_view.hpp names platform::HeldKeys (camera keys) from window.hpp.
target_include_directories(gsg_globe_snapshot PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
if(MSVC)
  target_compile_options(gsg_globe_snapshot PRIVATE /W4 /permissive- /Zc:__cplusplus)
endif()

# Battle view on the CPU and on DX12 side by side (fix log item 23; WARP by
# default, runs in CI):
#   .\build\platform\Release\gsg_battle_snapshot.exe snapshots
add_executable(gsg_battle_snapshot src/battle_snapshot_main.cpp)
target_link_libraries(gsg_battle_snapshot PRIVATE gsg::render gsg::tactical gsg::draw gsg::text)
target_compile_features(gsg_battle_snapshot PRIVATE cxx_std_20)
target_compile_definitions(gsg_battle_snapshot PRIVATE
  GSG_UI_FONT_PATH="${GSG_DATA_ROOT}/fonts/Inter-Variable.ttf")
if(MSVC)
  target_compile_options(gsg_battle_snapshot PRIVATE /W4 /permissive- /Zc:__cplusplus)
endif()

if(NOT GSG_TERRAIN_DIR)
  set(GSG_TERRAIN_DIR "${GSG_DATA_ROOT}/terrain")
endif()
target_compile_definitions(gsg_blank PRIVATE
  GSG_TERRAIN_DIR="${GSG_TERRAIN_DIR}")
target_compile_definitions(gsg_globe_snapshot PRIVATE
  GSG_TERRAIN_DIR="${GSG_TERRAIN_DIR}"
  GSG_BORDERS_MANIFEST="${GSG_BORDERS_DATA_DIR}/manifest.gsgbm"
  GSG_UI_FONT_PATH="${GSG_DATA_ROOT}/fonts/Inter-Variable.ttf"
  GSG_DEFAULT_WORLD_DIR="${GSG_DATA_ROOT}/world/roster"
  GSG_MONO_FONT_PATH="${GSG_DATA_ROOT}/fonts/JetBrainsMono-Regular.ttf"
  GSG_MONO_BOLD_FONT_PATH="${GSG_DATA_ROOT}/fonts/JetBrainsMono-Bold.ttf")
