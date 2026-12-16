cmake_minimum_required(VERSION 3.20)

# Standalone:
#   cmake -S src/borders -B build/borders -DGSG_BORDERS_DATA_DIR=/abs/path/to/data/borders
#   cmake --build build/borders
#   ctest --test-dir build/borders --output-on-failure

project(gsg_borders LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(gsg_borders
  src/load.cpp
  src/lookup.cpp
  src/neighbors.cpp
  src/labels.cpp
  src/lod.cpp
  src/caps.cpp
  src/segments.cpp
  src/segment_sides.cpp
  src/country_segments.cpp
  src/region_segments.cpp
  src/fill_mesh.cpp
)
add_library(gsg::borders ALIAS gsg_borders)

target_include_directories(gsg_borders
  PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
  PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party
)

target_compile_features(gsg_borders PUBLIC cxx_std_20)

if(MSVC)
  target_compile_options(gsg_borders PRIVATE /W4 /permissive- /Zc:__cplusplus)
else()
  target_compile_options(gsg_borders PRIVATE -Wall -Wextra -Wpedantic)
endif()

enable_testing()

add_executable(gsg_borders_tests
  tests/test_borders.cpp
)
target_link_libraries(gsg_borders_tests PRIVATE gsg_borders)
if(MSVC)
  target_compile_options(gsg_borders_tests PRIVATE /W4 /permissive- /Zc:__cplusplus)
else()
  target_compile_options(gsg_borders_tests PRIVATE -Wall -Wextra -Wpedantic)
endif()

# Resolve converted border packs for tests. Prefer an explicit cache variable, then
# the in-repo data/borders directory relative to this module.
if(NOT GSG_BORDERS_DATA_DIR)
  set(GSG_BORDERS_DATA_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../data/borders")
endif()
target_compile_definitions(gsg_borders_tests
  PRIVATE
    GSG_BORDERS_DATA_DIR="${GSG_BORDERS_DATA_DIR}"
)

add_test(NAME gsg_borders_load COMMAND gsg_borders_tests)
set_tests_properties(gsg_borders_load PROPERTIES
  WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
)

add_executable(gsg_borders_build_neighbors
  tools/build_neighbors_main.cpp
)
target_link_libraries(gsg_borders_build_neighbors PRIVATE gsg_borders)
if(MSVC)
  target_compile_options(gsg_borders_build_neighbors PRIVATE /W4 /permissive- /Zc:__cplusplus)
else()
  target_compile_options(gsg_borders_build_neighbors PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_executable(gsg_borders_build_labels
  tools/build_labels_main.cpp
)
target_link_libraries(gsg_borders_build_labels PRIVATE gsg_borders)
if(MSVC)
  target_compile_options(gsg_borders_build_labels PRIVATE /W4 /permissive- /Zc:__cplusplus)
else()
  target_compile_options(gsg_borders_build_labels PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_executable(gsg_borders_build_lod
  tools/build_lod_main.cpp
)
target_link_libraries(gsg_borders_build_lod PRIVATE gsg_borders)
if(MSVC)
  target_compile_options(gsg_borders_build_lod PRIVATE /W4 /permissive- /Zc:__cplusplus)
else()
  target_compile_options(gsg_borders_build_lod PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_executable(gsg_borders_build_caps
  tools/build_caps_main.cpp
)
target_link_libraries(gsg_borders_build_caps PRIVATE gsg_borders)
if(MSVC)
  target_compile_options(gsg_borders_build_caps PRIVATE /W4 /permissive- /Zc:__cplusplus)
else()
  target_compile_options(gsg_borders_build_caps PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_executable(gsg_borders_build_segments
  tools/build_segments_main.cpp
)
target_link_libraries(gsg_borders_build_segments PRIVATE gsg_borders)
if(MSVC)
  target_compile_options(gsg_borders_build_segments PRIVATE /W4 /permissive- /Zc:__cplusplus)
else()
  target_compile_options(gsg_borders_build_segments PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_executable(gsg_borders_build_segment_sides
  tools/build_segment_sides_main.cpp
)
target_link_libraries(gsg_borders_build_segment_sides PRIVATE gsg_borders)
if(MSVC)
  target_compile_options(gsg_borders_build_segment_sides PRIVATE /W4 /permissive- /Zc:__cplusplus)
else()
  target_compile_options(gsg_borders_build_segment_sides PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_executable(gsg_borders_build_country_segments
  tools/build_country_segments_main.cpp
)
target_link_libraries(gsg_borders_build_country_segments PRIVATE gsg_borders)
if(MSVC)
  target_compile_options(gsg_borders_build_country_segments PRIVATE /W4 /permissive- /Zc:__cplusplus)
else()
  target_compile_options(gsg_borders_build_country_segments PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_executable(gsg_borders_build_region_segments
  tools/build_region_segments_main.cpp
)
target_link_libraries(gsg_borders_build_region_segments PRIVATE gsg_borders)
if(MSVC)
  target_compile_options(gsg_borders_build_region_segments PRIVATE /W4 /permissive- /Zc:__cplusplus)
else()
  target_compile_options(gsg_borders_build_region_segments PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_executable(gsg_borders_build_fill_meshes
  tools/build_fill_meshes_main.cpp
)
target_link_libraries(gsg_borders_build_fill_meshes PRIVATE gsg_borders)
if(MSVC)
  target_compile_options(gsg_borders_build_fill_meshes PRIVATE /W4 /permissive- /Zc:__cplusplus)
else()
  target_compile_options(gsg_borders_build_fill_meshes PRIVATE -Wall -Wextra -Wpedantic)
endif()

