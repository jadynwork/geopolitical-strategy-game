// Economy stage 1: national macro core (src/sim/include/gsg/sim/macro.hpp).
// Pure-function checks first, then deterministic multi-month simulations
// that follow one policy or shock through its documented cause chain.

#include "gsg/sim/macro.hpp"
#include "gsg/sim/report.hpp"
#include "gsg/sim/save.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/sim/world_state.hpp"
#include "test_harness.hpp"

#include <cmath>
#include <string>

namespace {

using gsg::MacroParams;

[[nodiscard]] bool nearly_equal(double a, double b, double eps = 1e-9) {
  return std::fabs(a - b) < eps;
}

[[nodiscard]] double find_amount(const std::vector<gsg::ContributionLine>& lines,
                                 const char* key) {
  for (const auto& line : lines) {
    if (line.key == key) {
      return line.amount;
    }
  }
  return 0.0;
}

/// Two-region country at reference figures, no player.
gsg::WorldState make_world(double unemployment = 0.05) {
  gsg::WorldState world;
  gsg::CountryState country;
  country.id = "aaa";
  country.name = "Alpha";
  country.iso2 = "AA";
  country.capital_region = "aaa_1";
  country.treasury = 100.0;
  std::vector<gsg::RegionState> regions;
  for (int i = 0; i < 2; ++i) {
    gsg::RegionState r;
    r.id = "aaa_" + std::to_string(i + 1);
    r.country = "aaa";
    r.name = r.id;
    r.unrest = 0.0;
    r.baseline_unrest = 0.0;
    r.unemployment = unemployment;
    r.education = 0.5;
    r.healthcare = 0.5;
    r.food = 1.0e6;
    r.energy = 1.0e6;
    r.materials = 1.0e6;
    regions.push_back(r);
  }
  world.set_countries({country});
  world.set_regions(regions);
  return world;
}

void run_days(gsg::WorldState& world, int days) {
  gsg::DeterministicRng rng(7);
  for (int d = 0; d < days; ++d) {
    world.advance_day(rng);
  }
}

} // namespace

// --- Pure functions -------------------------------------------------------

GSG_TEST(macro_cobb_douglas_has_constant_returns_to_scale) {
  const double a = gsg::cobb_douglas(1.5, 300.0, 100.0, MacroParams::k_capital_share);
  const double b = gsg::cobb_douglas(1.5, 600.0, 200.0, MacroParams::k_capital_share);
  GSG_EXPECT(a > 0.0);
  GSG_EXPECT(nearly_equal(b, 2.0 * a, 1e-9 * b));
  GSG_EXPECT(gsg::cobb_douglas(1.0, 0.0, 100.0, 0.3) == 0.0);
  GSG_EXPECT(gsg::cobb_douglas(1.0, 100.0, 0.0, 0.3) == 0.0);
}

GSG_TEST(macro_calibrated_tfp_reproduces_output) {
  const double tfp = gsg::calibrate_tfp(1000.0, 3000.0, 950.0, MacroParams::k_capital_share);
  GSG_EXPECT(nearly_equal(gsg::cobb_douglas(tfp, 3000.0, 950.0, MacroParams::k_capital_share),
                          1000.0, 1e-9));
  GSG_EXPECT(gsg::calibrate_tfp(0.0, 3000.0, 950.0, 0.3) == 0.0);
}

GSG_TEST(macro_capital_is_steady_when_investment_matches_depreciation) {
  // s·Y = δ·K at K/Y = s/δ.
  const double y = 1000.0;
  const double k = MacroParams::k_private_investment_share / MacroParams::k_depreciation * y;
  const double invest = MacroParams::k_private_investment_share * y;
  GSG_EXPECT(nearly_equal(gsg::accumulate_capital(k, invest, MacroParams::k_depreciation, 1.0),
                          k, 1e-9));
  GSG_EXPECT(gsg::accumulate_capital(k, invest * 2.0, MacroParams::k_depreciation, 1.0) > k);
  GSG_EXPECT(gsg::accumulate_capital(1.0, 0.0, 2.0, 1.0) == 0.0);
}

GSG_TEST(macro_okun_and_phillips_respond_to_the_gap) {
  GSG_EXPECT(nearly_equal(gsg::okun_unemployment(0.06, 0.02, 0.5), 0.05));
  GSG_EXPECT(nearly_equal(gsg::okun_unemployment(0.06, -0.04, 0.5), 0.08));
  GSG_EXPECT(gsg::okun_unemployment(0.01, 0.5, 0.5) == 0.0);
  GSG_EXPECT(nearly_equal(gsg::phillips_inflation(0.02, 0.01, 0.3, 0.0), 0.023));
  GSG_EXPECT(nearly_equal(gsg::phillips_inflation(0.02, -0.01, 0.3, 0.01), 0.027));
}

GSG_TEST(macro_taylor_rule_matches_textbook_and_floors_at_zero) {
  // r* 2%, π 4%, π* 2%, gap +1%: 0.02 + 0.04 + 0.5·0.02 + 0.5·0.01 = 0.075
  GSG_EXPECT(nearly_equal(gsg::taylor_rate(0.02, 0.04, 0.02, 0.01, 0.5, 0.5), 0.075));
  // At target with no gap the rate is neutral nominal: r* + π*.
  GSG_EXPECT(nearly_equal(gsg::taylor_rate(0.02, 0.02, 0.02, 0.0, 0.5, 0.5), 0.04));
  GSG_EXPECT(gsg::taylor_rate(0.02, -0.03, 0.02, -0.05, 0.5, 0.5) == 0.0);
}

GSG_TEST(macro_risk_premium_starts_at_the_safe_ratio_and_is_capped) {
  GSG_EXPECT(gsg::risk_premium(0.9, 0.9, 0.03, 0.15) == 0.0);
  GSG_EXPECT(nearly_equal(gsg::risk_premium(1.9, 0.9, 0.03, 0.15), 0.03));
  GSG_EXPECT(nearly_equal(gsg::risk_premium(20.0, 0.9, 0.03, 0.15), 0.15));
}

GSG_TEST(macro_debt_law_splits_into_interest_growth_and_primary_terms) {
  // r = g, pb = 0 → ratio unchanged.
  const auto flat = gsg::debt_dynamics(0.8, 0.04, 0.04, 0.0);
  GSG_EXPECT(nearly_equal(flat.next, 0.8));
  GSG_EXPECT(nearly_equal(flat.interest_growth, 0.0));
  // r > g grows the ratio; a primary surplus cuts it.
  const auto d = gsg::debt_dynamics(1.0, 0.06, 0.02, 0.01);
  GSG_EXPECT(nearly_equal(d.interest_growth, 0.04 / 1.02));
  GSG_EXPECT(nearly_equal(d.primary, -0.01));
  GSG_EXPECT(nearly_equal(d.next, 1.0 * 1.06 / 1.02 - 0.01));
}

GSG_TEST(macro_expectations_anchor_toward_target) {
  double expected = 0.10;
  for (int year = 0; year < 20; ++year) {
    expected = gsg::update_expectations(expected, 0.02, 0.02, 0.6, 0.3, 1.0);
  }
  GSG_EXPECT(std::fabs(expected - 0.02) < 1e-6);
}

// --- World integration ----------------------------------------------------

GSG_TEST(macro_calibrates_from_real_starting_figures_on_day_one) {
  auto world = make_world(0.08);
  world.apply_macro_day();
  const auto& m = world.countries()[0].macro;
  GSG_EXPECT(m.calibrated());
  // Output: 2 regions × 1e6 people × index 1000/1000.
  const double output = 2.0e6;
  GSG_EXPECT(nearly_equal(m.capital, MacroParams::k_capital_output_ratio * output, 1e-6));
  GSG_EXPECT(nearly_equal(m.natural_unemployment, 0.08));
  GSG_EXPECT(m.output_gap == 0.0);
  GSG_EXPECT(nearly_equal(m.expected_inflation, world.countries()[0].inflation));
  // Potential equals output at calibration.
  const double labor = 2.0e6 * (1.0 - 0.08);
  GSG_EXPECT(nearly_equal(gsg::cobb_douglas(m.tfp, m.capital, labor,
                                            MacroParams::k_capital_share),
                          output, 1e-6));
}

GSG_TEST(macro_settles_every_thirty_days) {
  auto world = make_world();
  world.apply_macro_day(); // calibrate
  for (std::uint32_t d = 1; d < MacroParams::k_settle_days; ++d) {
    world.apply_macro_day();
  }
  GSG_EXPECT(world.countries()[0].macro.days_since_settle ==
             MacroParams::k_settle_days - 1);
  world.apply_macro_day();
  GSG_EXPECT(world.countries()[0].macro.days_since_settle == 0);
  GSG_EXPECT(world.countries()[0].macro_explain.potential > 0.0);
}

GSG_TEST(macro_output_above_potential_raises_inflation_and_rates_and_cuts_jobs) {
  // Cause chain: GDP 5% above potential → positive gap → Okun lowers the
  // unemployment target, Phillips raises the inflation target, the Taylor
  // rule raises the rate, and the higher real rate slows GDP.
  auto calm = make_world();
  auto hot = make_world();
  calm.apply_macro_day();
  hot.apply_macro_day();
  for (auto& r : hot.regions()) {
    r.gdp *= 1.05;
  }
  run_days(calm, 30);
  run_days(hot, 30);
  const auto& hc = hot.countries()[0];
  const auto& cc = calm.countries()[0];
  GSG_EXPECT(hc.macro.output_gap > 0.03);
  GSG_EXPECT(hc.macro_explain.unemployment_target < hc.macro.natural_unemployment);
  GSG_EXPECT(hc.macro_explain.phillips_gap > 0.0);
  GSG_EXPECT(gsg::macro_policy_rate(hc) > gsg::macro_policy_rate(cc));

  run_days(calm, 120);
  run_days(hot, 120);
  const auto& h = hot.countries()[0];
  const auto& c = calm.countries()[0];
  GSG_EXPECT(h.inflation > c.inflation);
  GSG_EXPECT(h.interest_rate > c.interest_rate);
  double hot_u = 0.0;
  double calm_u = 0.0;
  for (std::size_t i = 0; i < 2; ++i) {
    hot_u += hot.regions()[i].unemployment;
    calm_u += calm.regions()[i].unemployment;
  }
  GSG_EXPECT(hot_u < calm_u);
  // The rate channel now pulls GDP down: the "debt" GDP line (real rate gap).
  const auto lines = gsg::make_period_contributions(hot, "aaa");
  GSG_EXPECT(find_amount(lines->gdp, "debt") < 0.0);
  GSG_EXPECT(find_amount(lines->interest_target, "output_gap") > 0.0);
  GSG_EXPECT(find_amount(lines->inflation_target, "output_gap") > 0.0);
}

GSG_TEST(macro_infrastructure_investment_builds_capital_and_potential) {
  auto base = make_world();
  auto invest = make_world();
  invest.countries()[0].infrastructure_investment = 1.0;
  run_days(base, 1 + 365);
  run_days(invest, 1 + 365);
  GSG_EXPECT(invest.countries()[0].macro.capital > base.countries()[0].macro.capital);
  GSG_EXPECT(invest.countries()[0].macro_explain.potential >
             base.countries()[0].macro_explain.potential);
  GSG_EXPECT(invest.countries()[0].macro_explain.investment >
             base.countries()[0].macro_explain.investment);
}

GSG_TEST(macro_research_raises_technology) {
  auto base = make_world();
  auto research = make_world();
  research.countries()[0].research_spending = 1.0;
  run_days(base, 1 + 365);
  run_days(research, 1 + 365);
  GSG_EXPECT(research.countries()[0].research_level > 0.0);
  GSG_EXPECT(research.countries()[0].macro.tfp > base.countries()[0].macro.tfp);
  GSG_EXPECT(research.countries()[0].macro_explain.tfp_growth > 0.0);
}

GSG_TEST(macro_high_debt_raises_the_rate_through_the_risk_premium) {
  // Lenders price the starting debt in. Debt rising well past the calibrated
  // ratio (not the level itself) brings the premium.
  auto low = make_world();
  auto high = make_world();
  low.apply_macro_day();
  high.apply_macro_day();
  high.countries()[0].debt = 4000.0; // debt/GDP 2, far above the start ratio
  run_days(low, 200);
  run_days(high, 200);
  GSG_EXPECT(high.countries()[0].macro_explain.risk_premium > 0.0);
  GSG_EXPECT(high.countries()[0].interest_rate > low.countries()[0].interest_rate);
  const auto lines = gsg::make_period_contributions(high, "aaa");
  GSG_EXPECT(find_amount(lines->interest_target, "risk_premium") > 0.0);
}

GSG_TEST(macro_same_inputs_give_identical_results) {
  auto a = make_world();
  auto b = make_world();
  run_days(a, 400);
  run_days(b, 400);
  GSG_EXPECT(a == b);
}

GSG_TEST(macro_state_survives_save_and_load) {
  gsg::Simulation sim{};
  sim.world() = make_world();
  for (int d = 0; d < 45; ++d) {
    sim.tick_one_day();
  }
  GSG_EXPECT(sim.world().countries()[0].macro.calibrated());
  const std::string text = gsg::serialize_simulation(sim);
  GSG_EXPECT(text.find("version=54") != std::string::npos);
  GSG_EXPECT(text.find("macro_capital") != std::string::npos);
  gsg::Simulation loaded{};
  gsg::deserialize_simulation(loaded, text);
  GSG_EXPECT(loaded.world().countries()[0].macro == sim.world().countries()[0].macro);
  for (int d = 0; d < 60; ++d) {
    sim.tick_one_day();
    loaded.tick_one_day();
  }
  GSG_EXPECT(loaded.world().countries()[0].macro == sim.world().countries()[0].macro);
  GSG_EXPECT(loaded.world().countries()[0].inflation == sim.world().countries()[0].inflation);
}

GSG_TEST(macro_report_lists_the_new_figures) {
  auto world = make_world();
  run_days(world, 40);
  const auto report = gsg::make_country_report(world, gsg::CalendarDate{}, "aaa");
  GSG_EXPECT(report.has_value());
  GSG_EXPECT(report->capital > 0.0);
  const std::string text = gsg::format_country_report(*report);
  GSG_EXPECT(text.find("output_gap=") != std::string::npos);
  GSG_EXPECT(text.find("policy_rate=") != std::string::npos);
}

// --- Stage 2: supply side and calibrated levels --------------------------

namespace {

[[nodiscard]] double total_gdp(const gsg::WorldState& world) {
  double g = 0.0;
  for (const auto& r : world.regions()) {
    g += r.gdp;
  }
  return g;
}

} // namespace

GSG_TEST(macro_starting_interest_rate_is_the_rule_rate) {
  auto world = make_world();
  world.countries()[0].inflation = 0.06;
  world.apply_macro_day();
  // The expected inflation (0.06) is the inflation target for the rule:
  // 0.02 + 0.06 + 0.5 · 0 = 0.08, no premium at zero debt.
  GSG_EXPECT(nearly_equal(world.countries()[0].interest_rate, 0.08));
}

GSG_TEST(macro_structural_change_shifts_the_output_level_once) {
  auto base = make_world();
  auto corrupt = make_world();
  run_days(base, 31);
  run_days(corrupt, 31);
  corrupt.countries()[0].corruption += 0.1; // level effect −0.4 · 0.1 = −4%
  run_days(base, 1);
  run_days(corrupt, 1);
  const double drop = total_gdp(corrupt) / total_gdp(base) - 1.0;
  GSG_EXPECT(drop < -0.035 && drop > -0.045);
  const auto lines = gsg::make_period_contributions(corrupt, "aaa");
  GSG_EXPECT(find_amount(lines->gdp, "corruption") < 0.0);
  // The next day the corruption line is 0: a level shift, not a growth drag.
  run_days(corrupt, 1);
  const auto next = gsg::make_period_contributions(corrupt, "aaa");
  GSG_EXPECT(find_amount(next->gdp, "corruption") == 0.0);
}

GSG_TEST(macro_output_gap_closes_toward_potential) {
  auto world = make_world();
  world.apply_macro_day();
  for (auto& r : world.regions()) {
    r.gdp *= 1.08;
  }
  run_days(world, 30);
  const double early = world.countries()[0].macro.output_gap;
  run_days(world, 365);
  const double late = world.countries()[0].macro.output_gap;
  GSG_EXPECT(early > 0.05);
  GSG_EXPECT(late < early * 0.5);
  const auto lines = gsg::make_period_contributions(world, "aaa");
  GSG_EXPECT(find_amount(lines->gdp, "potential") > 0.0);
}

GSG_TEST(macro_real_starting_unemployment_is_an_equilibrium) {
  auto world = make_world(0.12);
  run_days(world, 200);
  for (const auto& r : world.regions()) {
    GSG_EXPECT(std::fabs(r.unemployment - 0.12) < 0.01);
    GSG_EXPECT(r.unemployment_offset_set);
  }
}

GSG_TEST(macro_chronic_conditions_are_normal_but_worsening_adds_unrest) {
  auto steady = make_world();
  auto worse = make_world();
  for (auto* w : {&steady, &worse}) {
    w->countries()[0].corruption = 0.8; // above the 0.6 high threshold from day one
    for (auto& r : w->regions()) {
      r.unrest = 0.1;
      r.baseline_unrest = 0.1;
    }
  }
  run_days(steady, 365);
  for (const auto& r : steady.regions()) {
    GSG_EXPECT(r.chronic_unrest > 0.0);
    GSG_EXPECT(r.unrest < 0.2);
    GSG_EXPECT(!r.rebelling);
  }
  // Inflation crossing its high threshold later is a new condition.
  run_days(worse, 2);
  worse.countries()[0].inflation = 0.5;
  worse.countries()[0].macro.expected_inflation = 0.5;
  run_days(worse, 60);
  GSG_EXPECT(worse.regions()[0].unrest > steady.regions()[0].unrest);
}

GSG_TEST(macro_inflation_erodes_real_debt_once_calibrated) {
  auto world = make_world();
  world.countries()[0].debt = 500.0;
  world.countries()[0].treasury = 1.0e6; // pays interest in cash
  run_days(world, 2);
  const auto lines = gsg::make_period_contributions(world, "aaa");
  const double erosion = find_amount(lines->debt, "inflation");
  GSG_EXPECT(erosion < 0.0);
  GSG_EXPECT(nearly_equal(-erosion, world.countries()[0].debt * world.countries()[0].inflation /
                                        365.0,
                          1e-3));
}

// --- Stage 3.2: fiscal response (debt brake) ------------------------------

namespace {

/// Calibrate a two-region country with a known national GDP, then return that
/// GDP. A zero debt start means the reply has nothing to act on.
double calibrate_with_gdp(gsg::WorldState& world, double debt) {
  for (auto& r : world.regions()) {
    r.gdp = 1000.0;
  }
  world.countries()[0].debt = debt;
  run_days(world, 1);
  double national = 0.0;
  for (const auto& r : world.regions()) {
    national += r.gdp;
  }
  return national;
}

} // namespace

GSG_TEST(fiscal_reply_cuts_spending_when_debt_runs_above_its_start) {
  auto world = make_world();
  const double national = calibrate_with_gdp(world, 400.0);
  GSG_EXPECT(world.countries()[0].macro.fiscal_calibrated());
  const double start = world.countries()[0].macro.start_debt_ratio;
  GSG_EXPECT(start > 0.0);
  const double before = world.countries()[0].macro.cost_scale;
  // Debt at twice its starting ratio: the drift is far past the step cap, so
  // exactly one capped cut applies at the next settlement.
  world.countries()[0].debt = 2.0 * start * national;
  run_days(world, static_cast<int>(gsg::MacroParams::k_settle_days));
  GSG_EXPECT(nearly_equal(world.countries()[0].macro.cost_scale,
                          before * (1.0 - gsg::MacroParams::k_fiscal_step), 1e-9));
}

GSG_TEST(fiscal_reply_never_raises_spending_when_debt_runs_below_its_start) {
  // A debt brake: below the start, the sliders alone set spending.
  auto world = make_world();
  const double national = calibrate_with_gdp(world, 400.0);
  const double start = world.countries()[0].macro.start_debt_ratio;
  const double before = world.countries()[0].macro.cost_scale;
  world.countries()[0].debt = 0.5 * start * national;
  run_days(world, static_cast<int>(gsg::MacroParams::k_settle_days));
  GSG_EXPECT(world.countries()[0].macro.cost_scale == before);
}

GSG_TEST(fiscal_reply_is_absent_for_a_debt_free_start) {
  auto world = make_world();
  calibrate_with_gdp(world, 0.0);
  GSG_EXPECT(world.countries()[0].macro.fiscal_calibrated());
  GSG_EXPECT(world.countries()[0].macro.start_debt_ratio == 0.0);
  const double before = world.countries()[0].macro.cost_scale;
  world.countries()[0].debt = 500.0;
  run_days(world, static_cast<int>(gsg::MacroParams::k_settle_days));
  GSG_EXPECT(world.countries()[0].macro.cost_scale == before);
}

GSG_TEST(a_deficit_is_borrowed_and_leaves_the_cash_reserve_alone) {
  auto world = make_world();
  const double national = calibrate_with_gdp(world, 400.0);
  auto& c = world.countries()[0];
  c.treasury = 0.5 * gsg::MacroParams::k_starting_cash_share * national;
  c.spending_level = 1.0;
  const double cash = c.treasury;
  const double debt = c.debt;
  world.apply_economy_day();
  GSG_EXPECT(c.period.budget_balance < 0.0);
  GSG_EXPECT(nearly_equal(c.treasury, cash, 1e-9 * cash));
  GSG_EXPECT(nearly_equal(c.period.borrowing, -c.period.budget_balance, 1e-9));
  GSG_EXPECT(nearly_equal(c.debt, debt + c.period.borrowing - c.period.debt_inflation_erosion,
                          1e-9 * debt));

  // Cash above the reserve is used before anything is borrowed.
  c.treasury = 2.0 * gsg::MacroParams::k_starting_cash_share * national;
  const double rich = c.treasury;
  world.apply_economy_day();
  GSG_EXPECT(c.period.budget_balance < 0.0);
  GSG_EXPECT(c.period.borrowing == 0.0);
  GSG_EXPECT(nearly_equal(c.treasury, rich + c.period.budget_balance, 1e-9 * rich));
}

GSG_TEST(a_country_whose_debt_runs_away_spends_its_cash_before_borrowing) {
  auto world = make_world();
  const double national = calibrate_with_gdp(world, 400.0);
  auto& c = world.countries()[0];
  const double drift = 1.0 + 2.0 * gsg::MacroParams::k_reserve_debt_drift;
  c.debt = c.macro.start_debt_ratio * drift * national;
  c.treasury = 0.5 * gsg::MacroParams::k_starting_cash_share * national;
  c.spending_level = 1.0;
  const double cash = c.treasury;
  world.apply_economy_day();
  GSG_EXPECT(c.period.budget_balance < 0.0);
  GSG_EXPECT(c.period.borrowing == 0.0);
  GSG_EXPECT(nearly_equal(c.treasury, cash + c.period.budget_balance, 1e-9 * cash));
}

GSG_TEST(a_surplus_refills_the_cash_reserve_before_it_repays_debt) {
  auto world = make_world();
  const double national = calibrate_with_gdp(world, 400.0);
  auto& c = world.countries()[0];
  // The player has spent everything and now saves.
  c.treasury = 0.0;
  c.spending_level = 0.0;
  c.tax_rate = 1.0;
  world.apply_economy_day();
  GSG_EXPECT(c.period.budget_balance > 0.0);
  GSG_EXPECT(nearly_equal(c.treasury, c.period.budget_balance, 1e-9));
  GSG_EXPECT(c.period.debt_repayment == 0.0);

  // With the reserve full, the surplus pays debt as before.
  const double full = 1.5 * gsg::MacroParams::k_starting_cash_share * national;
  c.treasury = full;
  world.apply_economy_day();
  GSG_EXPECT(nearly_equal(c.period.debt_repayment, c.period.budget_balance, 1e-9));
  GSG_EXPECT(nearly_equal(c.treasury, full, 1e-9 * full));
}

// The day-one army upkeep shown before the first economy day must match the
// figure after it: calibration applies the same military scale that the
// pre-calibration formula uses.
GSG_TEST(army_upkeep_before_the_first_day_matches_the_first_day) {
  auto world = make_world();
  for (auto& r : world.regions()) {
    r.gdp = 1000.0;
  }
  const double before = world.army_upkeep_of(world.countries()[0]);
  GSG_EXPECT(before > 0.0);
  run_days(world, 1);
  GSG_EXPECT(world.countries()[0].macro.fiscal_calibrated());
  const double after = world.army_upkeep_of(world.countries()[0]);
  GSG_EXPECT(nearly_equal(before, after, 0.02 * before));
}
