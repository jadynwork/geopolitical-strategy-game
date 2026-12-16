cmake_minimum_required(VERSION 3.20)

# Standalone:
#   cmake -S src/ui -B build/ui -DCMAKE_CXX_COMPILER=g++
#   cmake --build build/ui
#   ctest --test-dir build/ui --output-on-failure
#
# Later root integration (do not edit root here):
#   add_subdirectory(src/text)
#   add_subdirectory(src/sim)
#   add_subdirectory(src/ui)

project(gsg_ui LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Pull in dependencies when this file is the top-level project.
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../text" gsg_text_build)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../sim" gsg_sim_build)
endif()

# When nested (platform/globe), expect gsg::sim to exist already — or pull it in.
if(NOT TARGET gsg_sim AND NOT TARGET gsg::sim)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../sim" gsg_sim_build)
endif()

add_library(gsg_ui
  src/ui.cpp
  src/sim_time.cpp
)
add_library(gsg::ui ALIAS gsg_ui)

target_include_directories(gsg_ui
  PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_compile_features(gsg_ui PUBLIC cxx_std_20)
target_link_libraries(gsg_ui PUBLIC gsg::text gsg::sim)

if(MSVC)
  target_compile_options(gsg_ui PRIVATE /W4 /permissive- /Zc:__cplusplus)
else()
  target_compile_options(gsg_ui PRIVATE -Wall -Wextra -Wpedantic)
endif()

enable_testing()

add_executable(gsg_ui_tests
  tests/test_ui.cpp
)
target_link_libraries(gsg_ui_tests PRIVATE gsg_ui)
if(MSVC)
  target_compile_options(gsg_ui_tests PRIVATE /W4 /permissive- /Zc:__cplusplus)
else()
  target_compile_options(gsg_ui_tests PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_test(NAME gsg_ui_cpu COMMAND gsg_ui_tests)
