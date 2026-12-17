cmake_minimum_required(VERSION 3.20)

# Standalone: cmake -S src/data -B build/data
# Integrated:  add_subdirectory(src/data) from the repo root.
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  project(gsg_data LANGUAGES CXX)
  set(CMAKE_CXX_STANDARD 20)
  set(CMAKE_CXX_STANDARD_REQUIRED ON)
  set(CMAKE_CXX_EXTENSIONS OFF)
  set(GSG_DATA_STANDALONE TRUE)
else()
  set(GSG_DATA_STANDALONE FALSE)
endif()

add_library(gsg_data
  src/loader.cpp
  src/statistics.cpp
)
add_library(gsg::data ALIAS gsg_data)

target_include_directories(gsg_data
  PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_compile_features(gsg_data PUBLIC cxx_std_20)

if(MSVC)
  target_compile_options(gsg_data PRIVATE /W4 /permissive- /Zc:__cplusplus)
else()
  target_compile_options(gsg_data PRIVATE -Wall -Wextra -Wpedantic)
endif()

# Locate repo-root data/ whether this file is the top-level project or a
# subdirectory of the root CMakeLists.txt.
set(_gsg_data_root "${CMAKE_CURRENT_SOURCE_DIR}/../../data")
get_filename_component(_gsg_data_root "${_gsg_data_root}" ABSOLUTE)
if(NOT EXISTS "${_gsg_data_root}/world/example/countries.gsd")
  message(FATAL_ERROR "Expected sample data at ${_gsg_data_root}/world/example")
endif()
if(NOT EXISTS "${_gsg_data_root}/world/roster/countries.gsd")
  message(FATAL_ERROR "Expected roster data at ${_gsg_data_root}/world/roster")
endif()

# Expose the repo data root to dependents (e.g. headless default --world).
set(GSG_DATA_ROOT "${_gsg_data_root}" CACHE INTERNAL "Repository data/ directory")

if(GSG_DATA_STANDALONE)
  enable_testing()
endif()

# Loader tests: always when standalone; under the root when CTest is enabled.
if(GSG_DATA_STANDALONE OR BUILD_TESTING)
  add_executable(gsg_data_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/../../tests/data/test_loader.cpp
  )
  target_link_libraries(gsg_data_tests PRIVATE gsg_data)
  target_compile_features(gsg_data_tests PRIVATE cxx_std_20)

  add_test(NAME gsg_data_loader COMMAND gsg_data_tests)
  set_tests_properties(gsg_data_loader PROPERTIES
    ENVIRONMENT "GSG_DATA_ROOT=${_gsg_data_root}"
  )
endif()
