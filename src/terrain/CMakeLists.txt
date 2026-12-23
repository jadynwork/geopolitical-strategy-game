cmake_minimum_required(VERSION 3.20)

# World terrain data (DDS textures, theater packs, sectors). CPU only.
# Standalone:
#   cmake -S src/terrain -B build/terrain
#   cmake --build build/terrain
#   ctest --test-dir build/terrain --output-on-failure

project(gsg_terrain LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(gsg_terrain
  src/dds.cpp
  src/terrain.cpp
  src/features.cpp
  src/priority.cpp
  src/synth.cpp
  src/admin.cpp
  src/props.cpp
)
add_library(gsg::terrain ALIAS gsg_terrain)

target_include_directories(gsg_terrain
  PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_compile_features(gsg_terrain PUBLIC cxx_std_20)
find_package(Threads REQUIRED)
target_link_libraries(gsg_terrain PUBLIC Threads::Threads)

if(MSVC)
  target_compile_options(gsg_terrain PRIVATE /W4 /permissive- /Zc:__cplusplus)
else()
  target_compile_options(gsg_terrain PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(NOT GSG_TERRAIN_DATA_DIR)
  set(GSG_TERRAIN_DATA_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../data/terrain")
  get_filename_component(GSG_TERRAIN_DATA_DIR "${GSG_TERRAIN_DATA_DIR}" ABSOLUTE)
endif()

enable_testing()

add_executable(gsg_terrain_tests tests/test_terrain.cpp)
target_link_libraries(gsg_terrain_tests PRIVATE gsg_terrain)
target_compile_definitions(gsg_terrain_tests PRIVATE
  GSG_TERRAIN_DATA_DIR="${GSG_TERRAIN_DATA_DIR}")
if(MSVC)
  target_compile_options(gsg_terrain_tests PRIVATE /W4 /permissive- /Zc:__cplusplus)
else()
  target_compile_options(gsg_terrain_tests PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME gsg_terrain_tests COMMAND gsg_terrain_tests)

# Writes a synthesized theater as PPM images (colour, height) for review:
#   gsg_terrain_synth_preview <data/terrain> <lat> <lon> <out-prefix>
add_executable(gsg_terrain_synth_preview tools/synth_preview.cpp)
target_link_libraries(gsg_terrain_synth_preview PRIVATE gsg_terrain)

# Writes the theater imagery with scattered props painted on, for review:
#   gsg_terrain_props_preview <data/terrain> <lat> <lon> <out.ppm>
add_executable(gsg_terrain_props_preview tools/props_preview.cpp)
target_link_libraries(gsg_terrain_props_preview PRIVATE gsg_terrain)
