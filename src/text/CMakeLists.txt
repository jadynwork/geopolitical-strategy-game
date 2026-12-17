cmake_minimum_required(VERSION 3.20)

# Standalone: cmake -S src/text -B build/text && cmake --build build/text && ctest --test-dir build/text
# Later root integration (do not edit root here):
#   add_subdirectory(src/text)

project(gsg_text LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(gsg_text
  src/font.cpp
  src/raster.cpp
  src/utf8.cpp
)
add_library(gsg::text ALIAS gsg_text)

target_include_directories(gsg_text
  PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_compile_features(gsg_text PUBLIC cxx_std_20)

if(MSVC)
  target_compile_options(gsg_text PRIVATE /W4 /permissive- /Zc:__cplusplus)
else()
  target_compile_options(gsg_text PRIVATE -Wall -Wextra -Wpedantic)
endif()

enable_testing()

add_executable(gsg_text_tests
  tests/test_text.cpp
)
target_link_libraries(gsg_text_tests PRIVATE gsg_text)
if(MSVC)
  target_compile_options(gsg_text_tests PRIVATE /W4 /permissive- /Zc:__cplusplus)
else()
  target_compile_options(gsg_text_tests PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_test(NAME gsg_text_cpu COMMAND gsg_text_tests)
