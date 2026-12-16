cmake_minimum_required(VERSION 3.20)

# Standalone:
#   cmake -S src/draw -B build/draw -DCMAKE_CXX_COMPILER=g++
#   cmake --build build/draw
#   ctest --test-dir build/draw --output-on-failure
#   ./build/draw/gsg_draw_sample src/draw/samples/ui_demo.ppm

project(gsg_draw LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../text" gsg_text_build)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../ui" gsg_ui_build)
endif()

add_library(gsg_draw
  src/image.cpp
  src/paint.cpp
  src/ppm.cpp
)
add_library(gsg::draw ALIAS gsg_draw)

target_include_directories(gsg_draw
  PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_compile_features(gsg_draw PUBLIC cxx_std_20)
target_link_libraries(gsg_draw PUBLIC gsg::ui gsg::text)

if(MSVC)
  target_compile_options(gsg_draw PRIVATE /W4 /permissive- /Zc:__cplusplus)
else()
  target_compile_options(gsg_draw PRIVATE -Wall -Wextra -Wpedantic)
endif()

enable_testing()

add_executable(gsg_draw_tests
  tests/test_draw.cpp
)
target_link_libraries(gsg_draw_tests PRIVATE gsg_draw)
if(MSVC)
  target_compile_options(gsg_draw_tests PRIVATE /W4 /permissive- /Zc:__cplusplus)
else()
  target_compile_options(gsg_draw_tests PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME gsg_draw_cpu COMMAND gsg_draw_tests)

add_executable(gsg_draw_sample
  src/sample_main.cpp
)
target_link_libraries(gsg_draw_sample PRIVATE gsg_draw)
