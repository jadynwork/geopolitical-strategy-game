add_library(gsg_sim
  src/calendar.cpp
  src/clock.cpp
  src/rng.cpp
  src/laws.cpp
  src/report.cpp
  src/save.cpp
  src/simulation.cpp
  src/day_runner.cpp
  src/world_state.cpp
  src/world_upgrade.cpp
  src/world_diplomacy.cpp
  src/world_macro.cpp
  src/world_economy.cpp
  src/world_society.cpp
  src/world_gdp.cpp
  src/world_rebellion.cpp
  src/civil_war.cpp
  src/world_resources.cpp
  src/world_goods.cpp
  src/world_ai.cpp
  src/world_inertia.cpp
  src/world_assessment.cpp
  src/world_laws.cpp
  src/world_politics.cpp
  src/supply.cpp
  src/rules.cpp
  src/tuning_registry.cpp
  src/war_support.cpp
  src/sea.cpp
  src/sea_grid.cpp
  src/naval.cpp
  src/settlement.cpp
  src/explain.cpp
  src/macro.cpp
  src/external.cpp
  src/fiscal.cpp
  src/industry.cpp
  src/inertia.cpp
  src/crisis.cpp
  src/forces.cpp
  src/equipment.cpp
  src/vehicle_design.cpp
  src/company_quality.cpp
  src/diplomacy.cpp
  src/arms_market.cpp
  src/market.cpp
  src/espionage.cpp
  src/nuclear.cpp
  src/missiles.cpp
  src/reputation.cpp
  src/world_bodies.cpp
  src/offers.cpp
)

add_library(gsg::sim ALIAS gsg_sim)

target_include_directories(gsg_sim
  PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
)

target_compile_features(gsg_sim PUBLIC cxx_std_20)

if(NOT TARGET gsg::data)
  message(FATAL_ERROR "gsg_sim requires gsg::data; enable GSG_BUILD_DATA and add_subdirectory(src/data) first.")
endif()
# day_runner.cpp works out a day on a second thread.
find_package(Threads REQUIRED)
target_link_libraries(gsg_sim PUBLIC gsg::data Threads::Threads)

if(MSVC)
  target_compile_options(gsg_sim PRIVATE /W4 /permissive- /Zc:__cplusplus)
else()
  target_compile_options(gsg_sim PRIVATE -Wall -Wextra -Wpedantic)
endif()
