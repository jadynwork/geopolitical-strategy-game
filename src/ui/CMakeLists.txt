cmake_minimum_required(VERSION 3.20)

# Standalone:
#   cmake -S src/ui -B build/ui -DCMAKE_CXX_COMPILER=g++
#   cmake --build build/ui
#   ctest --test-dir build/ui --output-on-failure
#
# Later root integration (do not edit root here):
#   add_subdirectory(src/text)
#   add_subdirectory(src/ui)

project(gsg_ui LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Pull in text when this file is the top-level project.
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../text" gsg_text_build)
endif()

# SimTimeController needs GameClock + CalendarDate. Prefer an existing gsg::sim
# (root / foundation builds). Otherwise compile only calendar+clock sources so
# standalone platform/ui builds do not pull sim's optional gsg::data dependency.
set(_gsg_ui_own_clock FALSE)
if(TARGET gsg::sim OR TARGET gsg_sim)
  set(_gsg_ui_sim_target gsg::sim)
else()
  set(_gsg_ui_own_clock TRUE)
endif()

add_library(gsg_ui
  src/ui.cpp
  src/sim_time.cpp
  src/controls_legend.cpp
  src/market_page.cpp
  src/play_hud.cpp
  src/sample_history.cpp
  src/line_graph.cpp
  src/cause_list.cpp
  src/stat_label.cpp
)
add_library(gsg::ui ALIAS gsg_ui)

target_include_directories(gsg_ui
  PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

if(_gsg_ui_own_clock)
  target_sources(gsg_ui PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../sim/src/calendar.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/../sim/src/clock.cpp"
  )
  target_include_directories(gsg_ui
    PUBLIC
      "${CMAKE_CURRENT_SOURCE_DIR}/../sim/include"
  )
endif()

target_compile_features(gsg_ui PUBLIC cxx_std_20)
target_link_libraries(gsg_ui PUBLIC gsg::text)
if(NOT _gsg_ui_own_clock)
  target_link_libraries(gsg_ui PUBLIC ${_gsg_ui_sim_target})
endif()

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
# Layout tests run with the shipped TrueType face when it is present.
get_filename_component(GSG_UI_TEST_FONT
  "${CMAKE_CURRENT_SOURCE_DIR}/../../data/fonts/Inter-Variable.ttf" ABSOLUTE)
get_filename_component(GSG_UI_TEST_ICON_FONT
  "${CMAKE_CURRENT_SOURCE_DIR}/../../data/fonts/tabler-icons-subset.ttf" ABSOLUTE)
target_compile_definitions(gsg_ui_tests PRIVATE
  GSG_UI_TEST_FONT="${GSG_UI_TEST_FONT}"
  GSG_UI_TEST_ICON_FONT="${GSG_UI_TEST_ICON_FONT}")
if(MSVC)
  target_compile_options(gsg_ui_tests PRIVATE /W4 /permissive- /Zc:__cplusplus)
else()
  target_compile_options(gsg_ui_tests PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_test(NAME gsg_ui_cpu COMMAND gsg_ui_tests)

add_executable(gsg_ui_graph_tests
  tests/test_graphs.cpp
)
target_link_libraries(gsg_ui_graph_tests PRIVATE gsg_ui)
if(MSVC)
  target_compile_options(gsg_ui_graph_tests PRIVATE /W4 /permissive- /Zc:__cplusplus)
else()
  target_compile_options(gsg_ui_graph_tests PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_test(NAME gsg_ui_graphs COMMAND gsg_ui_graph_tests)

add_executable(gsg_ui_cause_tests
  tests/test_causes.cpp
)
target_link_libraries(gsg_ui_cause_tests PRIVATE gsg_ui)
if(MSVC)
  target_compile_options(gsg_ui_cause_tests PRIVATE /W4 /permissive- /Zc:__cplusplus)
else()
  target_compile_options(gsg_ui_cause_tests PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_test(NAME gsg_ui_causes COMMAND gsg_ui_cause_tests)

add_executable(gsg_ui_stat_tests
  tests/test_stat_label.cpp
)
target_link_libraries(gsg_ui_stat_tests PRIVATE gsg_ui)
if(MSVC)
  target_compile_options(gsg_ui_stat_tests PRIVATE /W4 /permissive- /Zc:__cplusplus)
else()
  target_compile_options(gsg_ui_stat_tests PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_test(NAME gsg_ui_stat_labels COMMAND gsg_ui_stat_tests)
