// Economy stage 5: external sector (src/sim/include/gsg/sim/external.hpp).
// Pure-function checks first, then deterministic simulations that follow one
// shock through its documented cause chain: rates and risk move the real
// exchange rate, the exchange rate moves trade, trade moves output and the
// current account, and import prices move inflation.

#include "gsg/data/statistics.hpp"
#include "gsg/sim/external.hpp"
#include "gsg/sim/report.hpp"
#include "gsg/sim/save.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/sim/world_state.hpp"
#include "test_harness.hpp"

#include <cmath>
#include <optional>
#include <string>
#include <vector>

namespace {

using gsg::ExternalParams;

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

void add_country(std::vector<gsg::CountryState>& countries,
                 std::vector<gsg::RegionState>& regions, const std::string& id) {
  gsg::CountryState country;
  country.id = id;
  country.name = id;
  country.iso2 = id.substr(0, 2);
  country.capital_region = id + "_1";
  country.treasury = 100.0;
  countries.push_back(country);
  for (int i = 0; i < 2; ++i) {
    gsg::RegionState r;
    r.id = id + "_" + std::to_string(i + 1);
    r.country = id;
    r.name = r.id;
    r.unrest = 0.0;
    r.baseline_unrest = 0.0;
    r.unemployment = 0.05;
    r.education = 0.5;
    r.healthcare = 0.5;
    r.food = 1.0e6;
    r.energy = 1.0e6;
    r.materials = 1.0e6;
    regions.push_back(r);
  }
}

/// Two trading countries at reference figures, no player.
gsg::WorldState make_world() {
  gsg::WorldState world;
  std::vector<gsg::CountryState> countries;
  std::vector<gsg::RegionState> regions;
  add_country(countries, regions, "aaa");
  add_country(countries, regions, "bbb");
  world.set_countries(countries);
  world.set_regions(regions);
  return world;
}

gsg::data::StatRow row(const std::string& iso, const std::string& indicator,
                       std::optional<double> value,
                       gsg::data::StatStatus status = gsg::data::StatStatus::Sourced) {
  gsg::data::StatRow r;
  r.iso3 = iso;
  r.indicator = indicator;
  r.value = value;
  r.status = value.has_value() ? status : gsg::data::StatStatus::Missing;
  return r;
}

/// aaa: exports 30%, imports 35%, current account −3%, reserves $20bn on a
/// $100bn GDP (about 6.9 months of imports), 10 local units per dollar.
/// bbb: exports 20%, imports 20%, balanced, $400bn GDP.
std::vector<gsg::data::StatRow> stats() {
  return {
      row("aaa", "exports_pct_gdp", 30.0),
      row("aaa", "imports_pct_gdp", 35.0),
      row("aaa", "current_account_pct_gdp", -3.0),
      row("aaa", "reserves_usd", 20.0e9),
      row("aaa", "gdp_usd", 100.0e9),
      row("aaa", "fx_lcu_per_usd", 10.0),
      row("bbb", "exports_pct_gdp", 20.0),
      row("bbb", "imports_pct_gdp", 20.0),
      row("bbb", "current_account_pct_gdp", 0.0),
      row("bbb", "gdp_usd", 400.0e9),
  };
}

gsg::WorldState make_trading_world() {
  auto world = make_world();
  GSG_EXPECT(world.seed_external_sector(stats()) == 2);
  return world;
}

void run_days(gsg::WorldState& world, int days) {
  gsg::DeterministicRng rng(7);
  for (int d = 0; d < days; ++d) {
    world.advance_day(rng);
  }
}

[[nodiscard]] double country_gdp(const gsg::WorldState& world, const std::string& id) {
  double g = 0.0;
  for (const auto& r : world.regions()) {
    if (r.country == id) {
      g += r.gdp;
    }
  }
  return g;
}

} // namespace

// --- Pure functions -------------------------------------------------------

GSG_TEST(external_trade_shares_reproduce_the_data_at_the_start) {
  GSG_EXPECT(nearly_equal(gsg::export_share(0.3, 1.0, 0.0), 0.3));
  GSG_EXPECT(nearly_equal(gsg::import_share(0.35, 1.0, 0.0), 0.35));
  GSG_EXPECT(gsg::export_share(0.0, 1.0, 0.0) == 0.0);
  GSG_EXPECT(gsg::import_share(0.0, 1.0, 0.0) == 0.0);
}

GSG_TEST(external_depreciation_improves_the_trade_balance) {
  // Marshall-Lerner: εx + εm > 1, so a 10% real depreciation raises x − m.
  GSG_EXPECT(ExternalParams::k_export_price_elasticity +
                 ExternalParams::k_import_price_elasticity >
             1.0);
  const double before = gsg::export_share(0.3, 1.0, 0.0) - gsg::import_share(0.3, 1.0, 0.0);
  const double after = gsg::export_share(0.3, 1.1, 0.0) - gsg::import_share(0.3, 1.1, 0.0);
  GSG_EXPECT(after > before);
  // Foreign demand raises exports; domestic demand raises imports.
  GSG_EXPECT(gsg::export_share(0.3, 1.0, 0.02) > 0.3);
  GSG_EXPECT(gsg::import_share(0.3, 1.0, 0.02) > 0.3);
}

GSG_TEST(external_import_propensity_is_capped_for_entrepot_economies) {
  // Imports at 160% of GDP: one more point of output may add at most
  // k_max_marginal_import points of imports, not 1.5 × 1.6.
  const double m0 = 1.6;
  const double extra = gsg::import_share(m0, 1.0, 0.01) - m0;
  GSG_EXPECT(extra <= ExternalParams::k_max_marginal_import * 0.01 * 1.01);
  GSG_EXPECT(extra > 0.0);
  // Pass-through uses at most k_max_basket_import_share of the basket.
  GSG_EXPECT(nearly_equal(gsg::import_price_inflation(1.6, 0.1),
                          gsg::import_price_inflation(
                              ExternalParams::k_max_basket_import_share, 0.1)));
}

GSG_TEST(external_exchange_rate_terms_have_textbook_signs) {
  gsg::ExternalExplain e;
  gsg::FxInputs in;
  // Nothing changed since the start: the currency does not move.
  GSG_EXPECT(gsg::real_fx_change(in, e) == 0.0);
  in.real_rate = 0.02; // higher real rate than at the start → appreciation
  GSG_EXPECT(gsg::real_fx_change(in, e) < 0.0);
  in = {};
  in.premium = 0.03; // more default risk → depreciation
  GSG_EXPECT(gsg::real_fx_change(in, e) > 0.0);
  in = {};
  in.current_account = -0.02; // a wider deficit than at the start → depreciation
  GSG_EXPECT(gsg::real_fx_change(in, e) > 0.0);
  in = {};
  in.reserve_stress = 0.5; // reserves running out → depreciation
  GSG_EXPECT(gsg::real_fx_change(in, e) > 0.0);
  in = {};
  in.real_fx = 1.2; // away from parity → reverts
  GSG_EXPECT(gsg::real_fx_change(in, e) < 0.0);
  // The real-rate channel saturates.
  in = {};
  in.real_rate = 0.5;
  GSG_EXPECT(nearly_equal(gsg::real_fx_change(in, e),
                          -ExternalParams::k_fx_real_rate *
                              ExternalParams::k_fx_real_rate_gap_cap));
}

GSG_TEST(external_reserve_adequacy_is_measured_in_months_of_imports) {
  GSG_EXPECT(nearly_equal(gsg::reserve_months(0.1, 0.4), 3.0));
  GSG_EXPECT(gsg::reserve_stress(3.0, 3.0) == 0.0);
  GSG_EXPECT(nearly_equal(gsg::reserve_stress(1.5, 3.0), 0.5));
  GSG_EXPECT(gsg::reserve_stress(0.0, 3.0) == 1.0);
}

// --- Seeding from the statistics pack ---------------------------------------

GSG_TEST(external_seed_uses_sourced_figures_and_leaves_missing_ones_out) {
  auto world = make_world();
  auto rows = stats();
  // bbb's imports are missing: its external sector stays off, nothing filled.
  for (auto& r : rows) {
    if (r.iso3 == "bbb" && r.indicator == "imports_pct_gdp") {
      r.value.reset();
      r.status = gsg::data::StatStatus::Missing;
    }
  }
  GSG_EXPECT(world.seed_external_sector(rows) == 1);
  const auto& a = world.countries()[0].external;
  const auto& b = world.countries()[1].external;
  GSG_EXPECT(a.active());
  GSG_EXPECT(nearly_equal(a.export_share0, 0.30));
  GSG_EXPECT(nearly_equal(a.import_share0, 0.35));
  GSG_EXPECT(nearly_equal(a.current_account0, -0.03));
  // Income balance is the part of the current account that trade is not.
  GSG_EXPECT(nearly_equal(a.income_share0, 0.02));
  GSG_EXPECT(nearly_equal(a.reserves0, 0.2));
  GSG_EXPECT(nearly_equal(a.nominal_fx, 10.0));
  GSG_EXPECT(!b.active());
  GSG_EXPECT(!b.has_reserves());
  GSG_EXPECT(b.world_weight == 400.0e9);
}

GSG_TEST(external_no_data_means_no_change_to_the_economy) {
  // A world seeded with no trade rows runs exactly like an unseeded one.
  auto plain = make_world();
  auto seeded = make_world();
  GSG_EXPECT(seeded.seed_external_sector({}) == 0);
  run_days(plain, 200);
  run_days(seeded, 200);
  GSG_EXPECT(plain == seeded);
}

// --- Cause chains ---------------------------------------------------------

GSG_TEST(external_start_is_an_equilibrium) {
  auto world = make_trading_world();
  run_days(world, 180);
  const auto& a = world.countries()[0];
  GSG_EXPECT(std::fabs(a.external.real_fx - 1.0) < 0.01);
  GSG_EXPECT(std::fabs(a.external_explain.current_account - a.external.current_account0) <
             0.005);
  // The starting deficit is financed: reserves stay where the data put them.
  GSG_EXPECT(std::fabs(a.external.reserves - a.external.reserves0) < 0.005);
}

GSG_TEST(external_rising_default_risk_weakens_the_currency_and_lifts_prices) {
  // Cause chain: debt far above its start → risk premium → real depreciation
  // → exports up and imports down (net exports up, an output line) and dearer
  // imports (a Phillips supply term), and the nominal rate weakens.
  auto calm = make_trading_world();
  auto risky = make_trading_world();
  run_days(calm, 1);
  run_days(risky, 1);
  risky.countries()[0].debt = 4000.0; // debt/GDP 2
  run_days(calm, 120);
  run_days(risky, 120);
  const auto& r = risky.countries()[0];
  const auto& c = calm.countries()[0];
  GSG_EXPECT(r.external_explain.fx_risk_premium > 0.0);
  GSG_EXPECT(r.external.real_fx > c.external.real_fx);
  GSG_EXPECT(r.external.nominal_fx > c.external.nominal_fx);
  GSG_EXPECT(r.external.net_exports > c.external.net_exports);
  GSG_EXPECT(r.external_explain.exports > c.external_explain.exports);
  const auto lines = gsg::make_period_contributions(risky, "aaa");
  GSG_EXPECT(lines.has_value());
  GSG_EXPECT(find_amount(lines->inflation_target, "import_prices") > 0.0);
}

GSG_TEST(external_higher_real_rate_strengthens_the_currency) {
  // Cause chain: a rate above the rule (held for a while) → higher real rate
  // than at the start → real appreciation → net exports fall.
  auto calm = make_trading_world();
  auto tight = make_trading_world();
  run_days(calm, 1);
  run_days(tight, 1);
  for (int d = 0; d < 90; ++d) {
    tight.countries()[0].interest_rate += 0.0005;
    run_days(calm, 1);
    run_days(tight, 1);
  }
  const auto& t = tight.countries()[0];
  const auto& c = calm.countries()[0];
  GSG_EXPECT(t.external_explain.fx_real_rate < 0.0);
  GSG_EXPECT(t.external.real_fx < c.external.real_fx);
  GSG_EXPECT(t.external.net_exports < c.external.net_exports);
}

GSG_TEST(external_foreign_recession_cuts_exports_and_output) {
  // Cause chain: bbb's output falls 10% below potential → a negative world
  // gap for aaa → aaa exports less → aaa's GDP takes a negative trade line.
  auto calm = make_trading_world();
  auto slump = make_trading_world();
  run_days(calm, 1);
  run_days(slump, 1);
  for (auto& r : slump.regions()) {
    if (r.country == "bbb") {
      r.gdp *= 0.9;
    }
  }
  run_days(calm, 45);
  run_days(slump, 45);
  GSG_EXPECT(slump.countries()[1].macro.output_gap < -0.05);
  GSG_EXPECT(slump.countries()[0].external_explain.exports <
             calm.countries()[0].external_explain.exports);
  GSG_EXPECT(country_gdp(slump, "aaa") < country_gdp(calm, "aaa"));
}

GSG_TEST(external_a_domestic_boom_widens_the_deficit_and_draws_reserves) {
  // Cause chain: aaa's output 5% above potential → imports rise with demand
  // → the current account falls below its start → reserves are drawn and the
  // currency weakens through the current-account term.
  auto calm = make_trading_world();
  auto hot = make_trading_world();
  run_days(calm, 1);
  run_days(hot, 1);
  for (auto& r : hot.regions()) {
    if (r.country == "aaa") {
      r.gdp *= 1.05;
    }
  }
  run_days(calm, 60);
  run_days(hot, 60);
  const auto& h = hot.countries()[0];
  GSG_EXPECT(h.external_explain.imports > calm.countries()[0].external_explain.imports);
  GSG_EXPECT(h.external.reserves < calm.countries()[0].external.reserves);
}

GSG_TEST(external_same_inputs_give_identical_results) {
  auto a = make_trading_world();
  auto b = make_trading_world();
  a.countries()[0].debt = 3000.0;
  b.countries()[0].debt = 3000.0;
  run_days(a, 400);
  run_days(b, 400);
  GSG_EXPECT(a == b);
}

GSG_TEST(external_state_survives_save_and_load) {
  gsg::Simulation sim{};
  sim.world() = make_trading_world();
  sim.world().countries()[0].debt = 4000.0;
  for (int d = 0; d < 75; ++d) {
    sim.tick_one_day();
  }
  GSG_EXPECT(sim.world().countries()[0].external.real_fx != 1.0);
  const std::string text = gsg::serialize_simulation(sim);
  GSG_EXPECT(text.find("version=49") != std::string::npos);
  GSG_EXPECT(text.find("ext_real_fx") != std::string::npos);
  gsg::Simulation loaded{};
  gsg::deserialize_simulation(loaded, text);
  GSG_EXPECT(loaded.world().countries()[0].external == sim.world().countries()[0].external);
  for (int d = 0; d < 60; ++d) {
    sim.tick_one_day();
    loaded.tick_one_day();
  }
  GSG_EXPECT(loaded.world().countries()[0].external == sim.world().countries()[0].external);
  GSG_EXPECT(country_gdp(loaded.world(), "aaa") == country_gdp(sim.world(), "aaa"));
}

// Program sliders start at the neutral level; research takes its sourced R&D
// share where the pack has one (DECISIONS.md D-017).
GSG_TEST(starting_programs_are_neutral_and_research_follows_the_pack) {
  auto world = make_trading_world();
  const double neutral = gsg::EconomyParams::k_neutral_program_spending;
  std::vector<gsg::data::StatRow> rows;
  rows.push_back(row("aaa", "rnd_expenditure_pct_gdp", 5.0));
  GSG_EXPECT(world.seed_starting_programs(rows) == 1);
  for (const auto& c : world.countries()) {
    GSG_EXPECT(c.education_investment == neutral);
    GSG_EXPECT(c.healthcare_investment == neutral);
    GSG_EXPECT(c.stability_spending == neutral);
    GSG_EXPECT(c.agriculture_spending == neutral);
    GSG_EXPECT(c.energy_spending == neutral);
    GSG_EXPECT(c.materials_spending == neutral);
  }
  // aaa: 5% of GDP on R&D against the reference share at full slider.
  GSG_EXPECT(nearly_equal(world.countries()[0].research_spending,
                          0.05 / gsg::EconomyParams::k_research_share_at_full));
  // bbb has no row: it keeps the neutral research level.
  GSG_EXPECT(world.countries()[1].research_spending == neutral);
}

// Before the first calibrated day the daily flows do not exist, so the report
// shows the sourced starting figures rather than zeros.
GSG_TEST(report_trade_shows_sourced_starting_figures_before_the_first_day) {
  auto world = make_trading_world();
  const auto report = gsg::make_country_report(world, gsg::CalendarDate{2026, 1, 1}, "aaa");
  GSG_EXPECT(report.has_value());
  if (!report) {
    return;
  }
  GSG_EXPECT(report->trade_active);
  GSG_EXPECT(nearly_equal(report->exports_share, 0.30));
  GSG_EXPECT(nearly_equal(report->imports_share, 0.35));
  GSG_EXPECT(nearly_equal(report->current_account_share, -0.03));
  GSG_EXPECT(nearly_equal(report->reserve_months, gsg::reserve_months(0.20, 0.35), 1e-9));
  GSG_EXPECT(nearly_equal(report->exchange_rate, 10.0));
  GSG_EXPECT(report->reserve_months > 6.0 && report->reserve_months < 7.0);
}
