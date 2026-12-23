cmake_minimum_required(VERSION 3.20)

# Strategic military map overlay (company badges, move paths, engagement panel).
# Standalone:
#   cmake -S src/tacmap -B build/tacmap -DCMAKE_BUILD_TYPE=Release
#   cmake --build build/tacmap
#   ctest --test-dir build/tacmap --output-on-failure
#   ./build/tacmap/gsg_tacmap_sample out.ppm data/fonts

project(gsg_tacmap LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../text" gsg_text_build)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../ui" gsg_ui_build)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../draw" gsg_draw_build)
endif()

add_library(gsg_tacmap
  src/canvas.cpp
  src/icons.cpp
  src/overlay.cpp
  src/panels.cpp
  src/uprising.cpp
)
add_library(gsg::tacmap ALIAS gsg_tacmap)

target_include_directories(gsg_tacmap PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(gsg_tacmap PUBLIC cxx_std_20)
target_link_libraries(gsg_tacmap PUBLIC gsg::draw gsg::text)

if(MSVC)
  target_compile_options(gsg_tacmap PRIVATE /W4 /permissive- /Zc:__cplusplus)
else()
  target_compile_options(gsg_tacmap PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  enable_testing()
  add_executable(gsg_tacmap_tests tests/test_tacmap.cpp)
  target_link_libraries(gsg_tacmap_tests PRIVATE gsg_tacmap)
  add_test(NAME gsg_tacmap_cpu COMMAND gsg_tacmap_tests)

  add_executable(gsg_tacmap_sample src/sample_main.cpp)
  target_link_libraries(gsg_tacmap_sample PRIVATE gsg_tacmap)
endif()
