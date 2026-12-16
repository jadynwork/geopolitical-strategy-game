cmake_minimum_required(VERSION 3.20)
project(gsg_data LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(gsg_data
  src/loader.cpp
)
add_library(gsg::data ALIAS gsg_data)

target_include_directories(gsg_data
  PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

# Locate repo-root data/ whether this file is the top-level project or a
# subdirectory of the future root CMakeLists.txt.
set(_gsg_data_root "${CMAKE_CURRENT_SOURCE_DIR}/../../data")
get_filename_component(_gsg_data_root "${_gsg_data_root}" ABSOLUTE)
if(NOT EXISTS "${_gsg_data_root}/world/example/countries.gsd")
  message(FATAL_ERROR "Expected sample data at ${_gsg_data_root}/world/example")
endif()

enable_testing()

add_executable(gsg_data_tests
  ${CMAKE_CURRENT_SOURCE_DIR}/../../tests/data/test_loader.cpp
)
target_link_libraries(gsg_data_tests PRIVATE gsg_data)

add_test(NAME gsg_data_loader COMMAND gsg_data_tests)
set_tests_properties(gsg_data_loader PROPERTIES
  ENVIRONMENT "GSG_DATA_ROOT=${_gsg_data_root}"
)

# --- Integration notes for the future root CMakeLists.txt -----------------
# add_subdirectory(src/data)
# # or, if you prefer not to enable tests from this file at the root:
# # add_library(...) / target_include_directories(...) mirrored there,
# # and register tests/data/test_loader.cpp with the root test runner.
# Copy or install data/world alongside the game binary; keep example/ clearly
# labeled as placeholder until licensed real datasets are chosen.
