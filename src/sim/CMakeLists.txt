add_library(gsg_sim
  src/calendar.cpp
  src/clock.cpp
  src/rng.cpp
  src/save.cpp
  src/simulation.cpp
)

add_library(gsg::sim ALIAS gsg_sim)

target_include_directories(gsg_sim
  PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
)

target_compile_features(gsg_sim PUBLIC cxx_std_20)

if(MSVC)
  target_compile_options(gsg_sim PRIVATE /W4 /permissive- /Zc:__cplusplus)
else()
  target_compile_options(gsg_sim PRIVATE -Wall -Wextra -Wpedantic)
endif()
