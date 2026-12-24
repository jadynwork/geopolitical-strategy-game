add_executable(gsg_tests
  test_main.cpp
  test_clock.cpp
  test_rng.cpp
  test_determinism.cpp
  test_day_runner.cpp
  test_save_load.cpp
  test_old_saves.cpp
  test_world_state.cpp
  test_economy.cpp
  test_economy_pass.cpp
  test_economy_contributions.cpp
  test_stability.cpp
  test_spending.cpp
  test_tax.cpp
  test_revenue.cpp
  test_rebellion.cpp
  test_unrest_stages.cpp
  test_unrest_causes.cpp
  test_unrest_policy.cpp
  test_military.cpp
  test_population.cpp
  test_infrastructure.cpp
  test_invest.cpp
  test_educate.cpp
  test_healthcare_invest.cpp
  test_anticorrupt.cpp
  test_police.cpp
  test_welfare.cpp
  test_research.cpp
  test_stability_spend.cpp
  test_agriculture.cpp
  test_energy.cpp
  test_materials.cpp
  test_unemployment.cpp
  test_debt.cpp
  test_repay.cpp
  test_resources.cpp
  test_trade.cpp
  test_relations.cpp
  test_alliances.cpp
  test_aid.cpp
  test_sanctions.cpp
  test_war.cpp
  test_diplomacy.cpp
  test_market.cpp
  test_offers.cpp
  test_crisis.cpp
  test_espionage.cpp
  test_nuclear.cpp
  test_missiles.cpp
  test_world_bodies.cpp
  test_forces.cpp
  test_civil_war.cpp
  test_companies.cpp
  test_vehicle_design.cpp
  test_scale.cpp
  test_sea.cpp
  test_naval.cpp
  test_supply.cpp
  test_settlement.cpp
  test_rules.cpp
  test_war_support.cpp
  test_politics.cpp
  test_explain.cpp
  test_fiscal.cpp
  test_player_summary.cpp
  test_secession.cpp
  test_education.cpp
  test_healthcare.cpp
  test_corruption.cpp
  test_approval.cpp
  test_inflation.cpp
  test_interest_rate.cpp
  test_crime.cpp
  test_gdp.cpp
  test_trend_growth.cpp
  test_sectors.cpp
  test_goods.cpp
  test_goods_trade.cpp
  test_economy_horizon.cpp
  test_macro.cpp
  test_external.cpp
  test_industry.cpp
  test_report.cpp
  test_laws.cpp
  test_inertia.cpp
  test_assessment.cpp
  test_ai_government.cpp
  data/test_statistics.cpp
)

target_link_libraries(gsg_tests PRIVATE gsg::sim)

target_compile_features(gsg_tests PRIVATE cxx_std_20)

if(MSVC)
  target_compile_options(gsg_tests PRIVATE /W4 /permissive- /Zc:__cplusplus)
else()
  target_compile_options(gsg_tests PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_test(NAME gsg_tests COMMAND gsg_tests)

if(NOT GSG_DATA_ROOT)
  message(FATAL_ERROR "GSG_DATA_ROOT unset; src/data must run before tests.")
endif()
set_tests_properties(gsg_tests PROPERTIES
  ENVIRONMENT "GSG_DATA_ROOT=${GSG_DATA_ROOT}"
)
# Same folder as a fallback for running gsg_tests directly, outside ctest.
target_compile_definitions(gsg_tests PRIVATE "GSG_DEFAULT_DATA_ROOT=\"${GSG_DATA_ROOT}\"")

target_compile_definitions(gsg_tests PRIVATE
  "GSG_OLD_SAVES_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/saves\"")

# Statistics pipeline (data/world/statistics): fixture tests and validation of
# the committed indicators.csv. Python 3 standard library only; skipped when no
# interpreter is found.
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
  add_test(NAME statistics_pipeline
    COMMAND ${Python3_EXECUTABLE} -m unittest discover
            -s ${PROJECT_SOURCE_DIR}/data/world/statistics/tools -p "test_*.py")
endif()

# Roster data checks (identifiers, ADM1 membership, population totals,
# missing-data markers). Standard-library Python; skipped when no Python 3.
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
  add_test(NAME gsg_roster_validate
    COMMAND Python3::Interpreter
            "${GSG_DATA_ROOT}/world/roster/tools/validate_roster.py")
else()
  message(STATUS "Python 3 not found: gsg_roster_validate is not registered")
endif()

add_executable(gsg_diag_balance diag_balance.cpp)
target_link_libraries(gsg_diag_balance PRIVATE gsg::sim gsg::data)
target_compile_features(gsg_diag_balance PRIVATE cxx_std_20)
target_compile_definitions(gsg_diag_balance PRIVATE "GSG_BENCH_WORLD_DIR=\"${GSG_DATA_ROOT}/world/roster\"")

# Plays budget strategies on a real new game (D-073). Measurement only.
find_package(Threads REQUIRED)
add_executable(gsg_diag_policy diag_policy.cpp)
target_link_libraries(gsg_diag_policy PRIVATE gsg::sim gsg::data Threads::Threads)
target_compile_features(gsg_diag_policy PRIVATE cxx_std_20)
target_compile_definitions(gsg_diag_policy PRIVATE "GSG_BENCH_WORLD_DIR=\"${GSG_DATA_ROOT}/world/roster\"")
