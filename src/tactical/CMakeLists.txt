cmake_minimum_required(VERSION 3.20)

# Tactical battle layer: rules, AI, map generation (gsg_tactical_core, no
# drawing) and the isometric battle screen (gsg_tactical, CPU rendered into a
# gsg::draw::Image).
#
# Standalone:
#   cmake -S src/tactical -B build/tactical -DCMAKE_BUILD_TYPE=Release
#   cmake --build build/tactical
#   ctest --test-dir build/tactical --output-on-failure
#   ./build/tactical/gsg_tactical_shot out.ppm   # render a battle screenshot

project(gsg_tactical LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../text" gsg_text_build)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../ui" gsg_ui_build)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../draw" gsg_draw_build)
endif()

if(MSVC)
  set(_gsg_tac_warn /W4 /permissive- /Zc:__cplusplus)
else()
  set(_gsg_tac_warn -Wall -Wextra -Wpedantic)
endif()

# Rules only: safe for gsg::sim / headless resolvers to link.
add_library(gsg_tactical_core
  src/engagement.cpp
  src/mapgen.cpp
  src/ground.cpp
  src/battle.cpp
  src/ai.cpp
)
add_library(gsg::tactical_core ALIAS gsg_tactical_core)
target_include_directories(gsg_tactical_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(gsg_tactical_core PUBLIC cxx_std_20)
target_compile_options(gsg_tactical_core PRIVATE ${_gsg_tac_warn})

# Battle screen: software 3D battlefield + HUD drawn into a gsg::draw::Image.
add_library(gsg_tactical
  src/raster.cpp
  src/shape.cpp
  src/models.cpp
  src/soldier_model.cpp
  src/vehicle_models.cpp
  src/scene.cpp
  src/reach_outline.cpp
  src/hud.cpp
  src/battle_hud.cpp
  src/screen.cpp
)
add_library(gsg::tactical ALIAS gsg_tactical)
target_include_directories(gsg_tactical PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(gsg_tactical PUBLIC gsg_tactical_core gsg::draw gsg::text)
find_package(Threads REQUIRED)
target_link_libraries(gsg_tactical PUBLIC Threads::Threads)
target_compile_options(gsg_tactical PRIVATE ${_gsg_tac_warn})

# Dev tools and tests build only when this directory is the top-level project.
if(NOT CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  return()
endif()

add_executable(gsg_tactical_scene_shot tools/scene_shot.cpp)
target_link_libraries(gsg_tactical_scene_shot PRIVATE gsg_tactical)

add_executable(gsg_tactical_model_shot tools/model_shot.cpp)
target_link_libraries(gsg_tactical_model_shot PRIVATE gsg_tactical)

add_executable(gsg_tactical_shot tools/battle_shot.cpp)
target_link_libraries(gsg_tactical_shot PRIVATE gsg_tactical)
get_filename_component(GSG_TACTICAL_FONT
  "${CMAKE_CURRENT_SOURCE_DIR}/../../data/fonts/Inter-Variable.ttf" ABSOLUTE)
target_compile_definitions(gsg_tactical_shot PRIVATE GSG_TACTICAL_FONT="${GSG_TACTICAL_FONT}")

enable_testing()

add_executable(gsg_tactical_tests tests/test_tactical.cpp)
target_link_libraries(gsg_tactical_tests PRIVATE gsg_tactical_core)
target_compile_options(gsg_tactical_tests PRIVATE ${_gsg_tac_warn})
add_test(NAME gsg_tactical_rules COMMAND gsg_tactical_tests)

add_executable(gsg_tactical_gpu_record_tests tests/test_gpu_record.cpp)
target_link_libraries(gsg_tactical_gpu_record_tests PRIVATE gsg_tactical)
target_compile_options(gsg_tactical_gpu_record_tests PRIVATE ${_gsg_tac_warn})
add_test(NAME gsg_tactical_gpu_record COMMAND gsg_tactical_gpu_record_tests)

# Panels and input of the battle screen at every window size the game supports.
add_executable(gsg_tactical_screen_tests tests/test_screen.cpp)
target_link_libraries(gsg_tactical_screen_tests PRIVATE gsg_tactical)
target_include_directories(gsg_tactical_screen_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_definitions(gsg_tactical_screen_tests PRIVATE GSG_TACTICAL_FONT="${GSG_TACTICAL_FONT}")
target_compile_options(gsg_tactical_screen_tests PRIVATE ${_gsg_tac_warn})
add_test(NAME gsg_tactical_screen COMMAND gsg_tactical_screen_tests)
