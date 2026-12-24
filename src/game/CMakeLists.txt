cmake_minimum_required(VERSION 3.20)

# Play screens fed from the simulation (gsg::game): menus, the play pages
# (Overview, Policy, Military, Trade, Diplomacy), the inspector and info
# cards, page charts and the "why" panels, the battle bridge, and the countries
# and regions on the map (map_places.hpp). Split out of
# src/platform/src/blank_main.cpp (fix log item 27). Portable: no Win32 or
# DirectX, so the pages build and draw on Linux too.
#
# Standalone (Linux or Windows):
#   cmake -S src/game -B build/game -DCMAKE_BUILD_TYPE=Release
#   cmake --build build/game
#   ctest --test-dir build/game --output-on-failure
#   ./build/game/gsg_pages_shot out_dir   # draw each play page to a PPM

project(gsg_game LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(_gsg_game_standalone FALSE)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  set(_gsg_game_standalone TRUE)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../data" gsg_data_build)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../sim" gsg_sim_build)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../text" gsg_text_build)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../ui" gsg_ui_build)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../draw" gsg_draw_build)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../tactical" gsg_tactical_build)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../borders" gsg_borders_build)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../globe" gsg_globe_build)
endif()

add_library(gsg_game
  src/battle_bridge.cpp
  src/bodies.cpp
  src/budget.cpp
  src/cards.cpp
  src/charts.cpp
  src/crisis.cpp
  src/diplomacy.cpp
  src/hud.cpp
  src/map_places.cpp
  src/market.cpp
  src/intel.cpp
  src/menus.cpp
  src/nuclear.cpp
  src/offers.cpp
  src/policy.cpp
)
add_library(gsg::game ALIAS gsg_game)
target_include_directories(gsg_game PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(gsg_game PUBLIC cxx_std_20)
target_link_libraries(gsg_game PUBLIC gsg::sim gsg::data gsg::ui gsg::draw gsg::text
                      gsg::tactical gsg::borders gsg::globe)
if(MSVC)
  target_compile_options(gsg_game PRIVATE /W4 /permissive- /Zc:__cplusplus)
else()
  target_compile_options(gsg_game PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(_gsg_game_standalone)
  enable_testing()
  get_filename_component(_gsg_data_root "${CMAKE_CURRENT_SOURCE_DIR}/../../data" ABSOLUTE)
  add_executable(gsg_pages_shot src/pages_shot_main.cpp)
  target_link_libraries(gsg_pages_shot PRIVATE gsg_game)
  target_compile_definitions(gsg_pages_shot PRIVATE GSG_DATA_ROOT_DIR="${_gsg_data_root}")
  add_executable(gsg_game_tests tests/test_game_pages.cpp)
  target_link_libraries(gsg_game_tests PRIVATE gsg_game)
  target_compile_definitions(gsg_game_tests PRIVATE GSG_DATA_ROOT_DIR="${_gsg_data_root}")
  add_test(NAME gsg_game_pages COMMAND gsg_game_tests)
  add_executable(gsg_map_places_tests tests/test_map_places.cpp)
  target_link_libraries(gsg_map_places_tests PRIVATE gsg_game)
  target_compile_definitions(gsg_map_places_tests PRIVATE GSG_DATA_ROOT_DIR="${_gsg_data_root}")
  add_test(NAME gsg_map_places COMMAND gsg_map_places_tests)
  # Smoke test: a new game's pages fill and draw without error.
  add_test(NAME gsg_pages_shot_smoke
           COMMAND gsg_pages_shot ${CMAKE_CURRENT_BINARY_DIR}/pages_smoke USA 5 1280 720)
endif()
