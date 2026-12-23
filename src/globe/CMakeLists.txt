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

set(_gsg_globe_standalone FALSE)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  set(_gsg_globe_standalone TRUE)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../text" gsg_text_build)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../ui" gsg_ui_build)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../draw" gsg_draw_build)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../borders" gsg_borders_build)
endif()

find_package(Threads REQUIRED)

add_library(gsg_globe
  src/math.cpp
  src/mesh.cpp
  src/camera.cpp
  src/raster.cpp
  src/pick.cpp
  src/polyline.cpp
  src/shade.cpp
  src/controls.cpp
  src/border_overlay.cpp
  src/solar.cpp
  src/highlight.cpp
  src/map_view.cpp
  src/ground_view.cpp
  src/region_shapes.cpp
  src/shared_border.cpp
  src/thin_outline.cpp
  src/outline_index.cpp
)
add_library(gsg::globe ALIAS gsg_globe)

target_include_directories(gsg_globe
  PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_compile_features(gsg_globe PUBLIC cxx_std_20)
target_link_libraries(gsg_globe PUBLIC gsg::draw Threads::Threads)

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
target_compile_definitions(gsg_globe_tests PRIVATE
  GSG_GLOBE_GPU_SRC="${CMAKE_CURRENT_SOURCE_DIR}/../render/src/globe_gpu.cpp"
  GSG_GAME_APP_SRC="${CMAKE_CURRENT_SOURCE_DIR}/../platform/src/game_app.cpp"
  GSG_GLOBE_SCENE_SRC="${CMAKE_CURRENT_SOURCE_DIR}/../platform/src/globe_scene.cpp"
)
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

add_executable(gsg_space_sample
  src/space_sample_main.cpp
)
target_link_libraries(gsg_space_sample PRIVATE gsg_globe)

# Border drawing tests + sample need the ADM0 packs and gsg::borders.
# Standalone globe pulls borders in; platform adds borders before globe.
if(TARGET gsg_borders OR TARGET gsg::borders)
  if(NOT GSG_BORDERS_DATA_DIR)
    set(GSG_BORDERS_DATA_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../data/borders")
  endif()
  set(_gsg_borders_manifest "${GSG_BORDERS_DATA_DIR}/manifest.gsgbm")

  target_link_libraries(gsg_globe_tests PRIVATE gsg::borders)
  target_compile_definitions(gsg_globe_tests
    PRIVATE
      GSG_BORDERS_MANIFEST="${_gsg_borders_manifest}"
  )

  target_link_libraries(gsg_globe_sample PRIVATE gsg::borders)
  target_compile_definitions(gsg_globe_sample
    PRIVATE
      GSG_BORDERS_MANIFEST="${_gsg_borders_manifest}"
  )
endif()
