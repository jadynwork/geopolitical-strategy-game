cmake_minimum_required(VERSION 3.20)
project(geopolitical-strategy-game
  VERSION 0.1.0
  LANGUAGES CXX
  DESCRIPTION "Geopolitical strategy game — Phase 0 simulation foundation"
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(GSG_BUILD_TESTS "Build and register automated tests" ON)
option(GSG_BUILD_APP "Build the headless simulation runner" ON)

# Future world-data loader (another agent). Do not enable until src/data/ exists.
# When ready:
#   option(GSG_BUILD_DATA "Build the data library" ON)
#   if(GSG_BUILD_DATA)
#     add_subdirectory(src/data)
#   endif()

add_subdirectory(src/sim)

if(GSG_BUILD_APP)
  add_subdirectory(src/app)
endif()

if(GSG_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
