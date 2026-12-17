add_executable(gsg_tests
  test_main.cpp
  test_clock.cpp
  test_rng.cpp
  test_determinism.cpp
  test_save_load.cpp
  test_world_state.cpp
  test_economy.cpp
  test_economy_pass.cpp
  test_economy_contributions.cpp
  test_stability.cpp
  test_spending.cpp
  test_tax.cpp
  test_revenue.cpp
  test_rebellion.cpp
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
  test_real_data_balance.cpp
  test_sectors.cpp
  test_goods_trade.cpp
  test_economy_horizon.cpp
  test_report.cpp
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

# KI-006 trade benchmark (not a ctest test; run by hand, see docs/audits/trade-benchmark.md).
add_executable(gsg_bench_trade bench_trade.cpp)
target_link_libraries(gsg_bench_trade PRIVATE gsg::sim gsg::data)
target_compile_features(gsg_bench_trade PRIVATE cxx_std_20)
target_compile_definitions(gsg_bench_trade PRIVATE
  "GSG_BENCH_WORLD_DIR=\"${GSG_DATA_ROOT}/world/roster\""
)
if(MSVC)
  target_compile_options(gsg_bench_trade PRIVATE /W4 /permissive- /Zc:__cplusplus)
else()
  target_compile_options(gsg_bench_trade PRIVATE -Wall -Wextra -Wpedantic)
endif()

# Balance diagnostic (not a ctest): reports which starting countries break the
# five-year economy bounds and why. gsg_diag_balance --years N --country ISO
add_executable(gsg_diag_balance diag_balance.cpp)
target_link_libraries(gsg_diag_balance PRIVATE gsg::sim gsg::data)
target_compile_features(gsg_diag_balance PRIVATE cxx_std_20)
target_compile_definitions(gsg_diag_balance PRIVATE
  "GSG_BENCH_WORLD_DIR=\"${GSG_DATA_ROOT}/world/roster\""
)
