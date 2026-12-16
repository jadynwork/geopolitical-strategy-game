cmake_minimum_required(VERSION 3.20)
project(geopolitical-strategy-game
  VERSION 0.1.0
  LANGUAGES CXX
  DESCRIPTION "Geopolitical strategy game — Phase 0 simulation + world data"
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(GSG_BUILD_TESTS "Build and register automated tests" ON)
option(GSG_BUILD_APP "Build the headless simulation runner" ON)
option(GSG_BUILD_DATA "Build the world data library (gsg_data)" ON)

# Enable CTest before subdirectories that call add_test().
# include(CTest) sets BUILD_TESTING so src/data can register loader tests.
if(GSG_BUILD_TESTS)
  include(CTest)
endif()

add_subdirectory(src/sim)

if(GSG_BUILD_DATA)
  add_subdirectory(src/data)
endif()

if(GSG_BUILD_APP)
  if(NOT GSG_BUILD_DATA)
    message(FATAL_ERROR "GSG_BUILD_APP requires GSG_BUILD_DATA (headless loads world data).")
  endif()
  add_subdirectory(src/app)
endif()

if(GSG_BUILD_TESTS)
  add_subdirectory(tests)
endif()
