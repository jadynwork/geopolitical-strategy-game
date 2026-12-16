cmake_minimum_required(VERSION 3.20)

# Standalone:
#   cmake -S src/globe -B build/globe -DCMAKE_CXX_COMPILER=g++
#   cmake --build build/globe
#   ctest --test-dir build/globe --output-on-failure
#   ./build/globe/gsg_globe_sample src/globe/samples/globe_shaded.ppm

project(gsg_globe LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../text" gsg_text_build)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../ui" gsg_ui_build)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../draw" gsg_draw_build)
endif()

add_library(gsg_globe
  src/math.cpp
  src/mesh.cpp
  src/camera.cpp
  src/raster.cpp
  src/pick.cpp
  src/polyline.cpp
  src/shade.cpp
  src/controls.cpp
)
add_library(gsg::globe ALIAS gsg_globe)

target_include_directories(gsg_globe
  PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_compile_features(gsg_globe PUBLIC cxx_std_20)
target_link_libraries(gsg_globe PUBLIC gsg::draw)

if(MSVC)
  target_compile_options(gsg_globe PRIVATE /W4 /permissive- /Zc:__cplusplus)
else()
  target_compile_options(gsg_globe PRIVATE -Wall -Wextra -Wpedantic)
endif()

enable_testing()

add_executable(gsg_globe_tests
  tests/test_globe.cpp
)
target_link_libraries(gsg_globe_tests PRIVATE gsg_globe)
if(MSVC)
  target_compile_options(gsg_globe_tests PRIVATE /W4 /permissive- /Zc:__cplusplus)
else()
  target_compile_options(gsg_globe_tests PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME gsg_globe_cpu COMMAND gsg_globe_tests)

add_executable(gsg_globe_sample
  src/sample_main.cpp
)
target_link_libraries(gsg_globe_sample PRIVATE gsg_globe)
