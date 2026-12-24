cmake_minimum_required(VERSION 3.20)

# Strategic military layer: simulation companies on the map (gsg::warroom).
# Standalone (Linux or Windows):
#   cmake -S src/warroom -B build/warroom -DCMAKE_BUILD_TYPE=Release
#   cmake --build build/warroom
#   ctest --test-dir build/warroom --output-on-failure
#   ./build/warroom/gsg_warroom_sample out.ppm     # globe + companies render

project(gsg_warroom LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(_gsg_warroom_standalone FALSE)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  set(_gsg_warroom_standalone TRUE)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../data" gsg_data_build)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../sim" gsg_sim_build)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../text" gsg_text_build)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../ui" gsg_ui_build)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../draw" gsg_draw_build)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../tacmap" gsg_tacmap_build)
endif()

if(NOT TARGET gsg::tacmap)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../tacmap" gsg_tacmap_build)
endif()

add_library(gsg_warroom src/warroom.cpp src/crisis_borders.cpp src/sea_lanes.cpp src/panels.cpp src/fleets.cpp src/uprising.cpp src/demo.cpp)
add_library(gsg::warroom ALIAS gsg_warroom)
target_include_directories(gsg_warroom PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(gsg_warroom PUBLIC cxx_std_20)
target_link_libraries(gsg_warroom PUBLIC gsg::sim gsg::tacmap)
if(MSVC)
  target_compile_options(gsg_warroom PRIVATE /W4 /permissive- /Zc:__cplusplus)
else()
  target_compile_options(gsg_warroom PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(_gsg_warroom_standalone)
  enable_testing()
  get_filename_component(_gsg_data_root "${CMAKE_CURRENT_SOURCE_DIR}/../../data" ABSOLUTE)
  add_executable(gsg_warroom_tests tests/test_warroom.cpp)
  target_link_libraries(gsg_warroom_tests PRIVATE gsg_warroom)
  target_compile_definitions(gsg_warroom_tests PRIVATE GSG_DATA_ROOT_DIR="${_gsg_data_root}")
  add_test(NAME gsg_warroom_cpu COMMAND gsg_warroom_tests)

  # Globe + companies render for visual review (needs the border packs).
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../borders" gsg_borders_build)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../globe" gsg_globe_build)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../terrain" gsg_terrain_build)
  add_executable(gsg_warroom_sample src/sample_main.cpp)
  target_link_libraries(gsg_warroom_sample PRIVATE gsg_warroom gsg::globe gsg::borders gsg::terrain)
  target_compile_definitions(gsg_warroom_sample PRIVATE GSG_DATA_ROOT_DIR="${_gsg_data_root}")
endif()
