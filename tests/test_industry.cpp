// Economy stage 6a: sector accounts and supply chains
// (src/sim/include/gsg/sim/industry.hpp). Pure-function checks first, then
// deterministic simulations that follow a trade block through its cause
// chain: blocked partners → missing imported inputs → lost sector output
// (directly and through domestic suppliers) → lower potential and GDP,
// higher inflation → recovery as firms find other suppliers.

#include "gsg/data/statistics.hpp"
#include "gsg/sim/industry.hpp"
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

using gsg::IndustryParams;
using gsg::Sector;

[[nodiscard]] std::size_t at(Sector s) { return static_cast<std::size_t>(s); }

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

gsg::data::StatRow row(const std::string& iso, const std::string& indicator, double value) {
  gsg::data::StatRow r;
  r.iso3 = iso;
  r.indicator = indicator;
  r.value = value;
  r.status = gsg::data::StatStatus::Sourced;
  return r;
}

void add_stats(std::vector<gsg::data::StatRow>& rows, const std::string& iso, double gdp_usd) {
  rows.push_back(row(iso, "exports_pct_gdp", 30.0));
  rows.push_back(row(iso, "imports_pct_gdp", 30.0));
  rows.push_back(row(iso, "current_account_pct_gdp", 0.0));
  rows.push_back(row(iso, "gdp_usd", gdp_usd));
  rows.push_back(row(iso, "agriculture_va_pct_gdp", 5.0));
  rows.push_back(row(iso, "industry_va_pct_gdp", 30.0));
  rows.push_back(row(iso, "manufacturing_va_pct_gdp", 15.0));
  rows.push_back(row(iso, "natural_resource_rents_pct_gdp", 4.0));
}

/// aaa ($100bn), bbb ($300bn), ccc ($100bn): same structure, all trading.
gsg::WorldState make_world() {
  gsg::WorldState world;
  std::vector<gsg::CountryState> countries;
  std::vector<gsg::RegionState> regions;
  add_country(countries, regions, "aaa");
  add_country(countries, regions, "bbb");
  add_country(countries, regions, "ccc");
  world.set_countries(countries);
  world.set_regions(regions);
  std::vector<gsg::data::StatRow> rows;
  add_stats(rows, "aaa", 100.0e9);
  add_stats(rows, "bbb", 300.0e9);
  add_stats(rows, "ccc", 100.0e9);
  GSG_EXPECT(world.seed_external_sector(rows) == 3);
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

GSG_TEST(industry_sector_shares_come_from_value_added_and_sum_to_one) {
  const auto s = gsg::sector_shares(5.0, 30.0, 15.0, 4.0);
  GSG_EXPECT(nearly_equal(s[at(Sector::agriculture)], 0.05));
  GSG_EXPECT(nearly_equal(s[at(Sector::extraction)], 0.04));
  GSG_EXPECT(nearly_equal(s[at(Sector::manufacturing)], 0.15));
  GSG_EXPECT(nearly_equal(s[at(Sector::other_industry)], 0.11));
  GSG_EXPECT(nearly_equal(s[at(Sector::services)], 0.65));
  // Rents above non-manufacturing industry are capped there (rents are not
  // value added; they only stand in for mining).
  const auto oil = gsg::sector_shares(2.0, 40.0, 10.0, 45.0);
  GSG_EXPECT(nearly_equal(oil[at(Sector::extraction)], 0.30));
  GSG_EXPECT(nearly_equal(oil[at(Sector::other_industry)], 0.0));
  // Manufacturing missing: the rest of industry is other industry.
  const auto no_manu = gsg::sector_shares(5.0, 30.0, -1.0, 4.0);
  GSG_EXPECT(no_manu[at(Sector::manufacturing)] == 0.0);
  GSG_EXPECT(nearly_equal(no_manu[at(Sector::other_industry)], 0.26));
  // Unusable inputs leave the accounts off.
  const auto bad = gsg::sector_shares(-1.0, 30.0, 15.0, 4.0);
  GSG_EXPECT(bad[0] == 0.0 && bad[4] == 0.0);
}

GSG_TEST(industry_input_mix_columns_sum_to_one) {
  for (std::size_t j = 0; j < gsg::k_sector_count; ++j) {
    double sum = 0.0;
    for (std::size_t i = 0; i < gsg::k_sector_count; ++i) {
      sum += IndustryParams::k_input_mix[i][j];
    }
    GSG_EXPECT(nearly_equal(sum, 1.0, 1e-12));
  }
}

GSG_TEST(industry_import_penetration_is_imports_over_domestic_use) {
  GSG_EXPECT(nearly_equal(gsg::import_penetration(0.3, 0.3), 0.3));
  GSG_EXPECT(nearly_equal(gsg::import_penetration(0.2, 0.4), 0.4 / 1.2));
  GSG_EXPECT(gsg::import_penetration(0.0, 0.3) < 0.0);
}

GSG_TEST(industry_missing_inputs_hit_manufacturing_hardest_and_spread_downstream) {
  const auto none = gsg::supply_losses(0.3, 0.0);
  for (const double l : none) {
    GSG_EXPECT(l == 0.0);
  }
  const auto loss = gsg::supply_losses(0.3, 0.5);
  // Manufacturing buys the most inputs, so it loses the most output.
  for (std::size_t j = 0; j < gsg::k_sector_count; ++j) {
    GSG_EXPECT(loss[at(Sector::manufacturing)] >= loss[j]);
  }
  // Domestic propagation adds to the direct loss.
  const double direct_services =
      IndustryParams::k_intermediate_share[at(Sector::services)] * 0.3 * 0.5;
  GSG_EXPECT(loss[at(Sector::services)] > direct_services);
  // More import dependence, more loss.
  const auto open = gsg::supply_losses(0.6, 0.5);
  GSG_EXPECT(open[at(Sector::manufacturing)] > loss[at(Sector::manufacturing)]);
  const auto shares = gsg::sector_shares(5.0, 30.0, 15.0, 4.0);
  const double f = gsg::supply_factor(shares, loss);
  GSG_EXPECT(f < 1.0 && f > 0.8);
}

GSG_TEST(industry_firms_adapt_toward_the_shock_over_time) {
  double adapted = 0.0;
  for (int d = 0; d < 365; ++d) {
    adapted = gsg::adapt(adapted, 0.5, 1.0 / 365.0);
  }
  // About 1 − e^−0.5 of the gap after a year.
  GSG_EXPECT(adapted > 0.18 && adapted < 0.22);
  GSG_EXPECT(gsg::adapt(0.2, 0.0, 1.0) < 0.2);
}

// --- Seeding and the sector mix -------------------------------------------

GSG_TEST(industry_seed_reads_value_added_and_trade) {
  const auto world = make_world();
  const auto& ind = world.countries()[0].industry;
  GSG_EXPECT(ind.active());
  GSG_EXPECT(ind.trades());
  GSG_EXPECT(nearly_equal(ind.shares[at(Sector::manufacturing)], 0.15));
  GSG_EXPECT(nearly_equal(ind.import_penetration, 0.3));
  GSG_EXPECT(ind.supply_factor == 1.0);
}

GSG_TEST(industry_sector_output_uses_sourced_shares) {
  auto world = make_world();
  run_days(world, 2);
  const auto& r = world.regions()[0];
  // Stocks are deep, so no shortage reweights the mix.
  GSG_EXPECT(nearly_equal(r.agriculture_output / r.gdp, 0.05, 1e-9));
  GSG_EXPECT(nearly_equal(r.industry_output / r.gdp, 0.30, 1e-9));
  GSG_EXPECT(nearly_equal(r.services_output / r.gdp, 0.65, 1e-9));
}

// --- Cause chains ---------------------------------------------------------

GSG_TEST(industry_no_block_means_no_supply_loss) {
  auto world = make_world();
  run_days(world, 200);
  for (const auto& c : world.countries()) {
    GSG_EXPECT(c.industry.supply_factor == 1.0);
    GSG_EXPECT(c.industry_explain.scarcity_inflation == 0.0);
  }
}

GSG_TEST(industry_sanctions_cut_inputs_output_and_raise_prices) {
  // aaa sanctions bbb, 3/4 of aaa's world. Imported inputs from bbb stop:
  // manufacturing loses most, domestic suppliers pass the shortfall on,
  // potential and GDP fall by the supply factor, the inflation target gains
  // an input-scarcity term, and aaa's exports to bbb are lost.
  auto calm = make_world();
  auto hit = make_world();
  run_days(calm, 10);
  run_days(hit, 10);
  GSG_EXPECT(hit.set_sanction("aaa", "bbb", true));
  run_days(calm, 20);
  run_days(hit, 20);
  const auto& a = hit.countries()[0];
  GSG_EXPECT(nearly_equal(a.industry_explain.blocked, 0.75, 1e-12));
  GSG_EXPECT(a.industry_explain.missing > 0.35);
  GSG_EXPECT(a.industry.supply_factor < 0.95);
  GSG_EXPECT(a.industry_explain.loss[at(Sector::manufacturing)] >
             a.industry_explain.loss[at(Sector::services)]);
  GSG_EXPECT(country_gdp(hit, "aaa") < country_gdp(calm, "aaa") * 0.97);
  GSG_EXPECT(a.external_explain.exports < calm.countries()[0].external_explain.exports);
  const auto lines = gsg::make_period_contributions(hit, "aaa");
  GSG_EXPECT(lines.has_value());
  GSG_EXPECT(find_amount(lines->inflation_target, "input_scarcity") > 0.0);
  // bbb lost a small partner (aaa is 1/5 of its world): a smaller hit.
  GSG_EXPECT(hit.countries()[1].industry.supply_factor > a.industry.supply_factor);
}

GSG_TEST(industry_supply_loss_lowers_potential_by_the_supply_factor) {
  // The supply factor scales potential, so the gap does not read the supply
  // loss as weak demand (and the gap-closing term does not undo it). What is
  // left in the gap is the lost export demand.
  auto calm = make_world();
  auto hit = make_world();
  run_days(calm, 10);
  run_days(hit, 10);
  GSG_EXPECT(hit.set_sanction("aaa", "bbb", true));
  run_days(calm, 70);
  run_days(hit, 70);
  const auto& h = hit.countries()[0];
  const auto& c = calm.countries()[0];
  GSG_EXPECT(h.macro_explain.potential < c.macro_explain.potential * 0.97);
  GSG_EXPECT(std::fabs(h.macro_explain.potential / c.macro_explain.potential -
                       h.industry.supply_factor) < 0.01);
  // The gap is about the export markets lost (exports · missing), not the
  // supply loss on top of it.
  const double lost_exports =
      c.external_explain.exports - h.external_explain.exports;
  GSG_EXPECT(h.macro.output_gap < c.macro.output_gap);
  GSG_EXPECT(c.macro.output_gap - h.macro.output_gap < 1.5 * lost_exports);
}

GSG_TEST(industry_firms_recover_as_they_find_other_suppliers) {
  auto world = make_world();
  run_days(world, 10);
  GSG_EXPECT(world.set_sanction("aaa", "bbb", true));
  run_days(world, 30);
  const double early = world.countries()[0].industry.supply_factor;
  run_days(world, 3 * 365);
  const double late = world.countries()[0].industry.supply_factor;
  GSG_EXPECT(late > early);
  GSG_EXPECT(late > 1.0 - 0.3 * (1.0 - early));
}

GSG_TEST(industry_a_block_present_at_the_start_is_priced_in) {
  auto world = make_world();
  GSG_EXPECT(world.set_sanction("aaa", "bbb", true));
  run_days(world, 60);
  GSG_EXPECT(world.countries()[0].industry_explain.blocked > 0.7);
  GSG_EXPECT(world.countries()[0].industry.supply_factor == 1.0);
}

GSG_TEST(industry_same_inputs_give_identical_results) {
  auto a = make_world();
  auto b = make_world();
  run_days(a, 5);
  run_days(b, 5);
  GSG_EXPECT(a.set_sanction("aaa", "bbb", true));
  GSG_EXPECT(b.set_sanction("aaa", "bbb", true));
  run_days(a, 300);
  run_days(b, 300);
  GSG_EXPECT(a == b);
}

GSG_TEST(industry_state_survives_save_and_load) {
  gsg::Simulation sim{};
  sim.world() = make_world();
  for (int d = 0; d < 5; ++d) {
    sim.tick_one_day();
  }
  GSG_EXPECT(sim.world().set_sanction("aaa", "bbb", true));
  for (int d = 0; d < 60; ++d) {
    sim.tick_one_day();
  }
  GSG_EXPECT(sim.world().countries()[0].industry.supply_factor < 1.0);
  const std::string text = gsg::serialize_simulation(sim);
  GSG_EXPECT(text.find("version=47") != std::string::npos);
  GSG_EXPECT(text.find("ind_supply_factor") != std::string::npos);
  gsg::Simulation loaded{};
  gsg::deserialize_simulation(loaded, text);
  GSG_EXPECT(loaded.world().countries()[0].industry == sim.world().countries()[0].industry);
  for (int d = 0; d < 60; ++d) {
    sim.tick_one_day();
    loaded.tick_one_day();
  }
  GSG_EXPECT(loaded.world().countries()[0].industry == sim.world().countries()[0].industry);
  GSG_EXPECT(country_gdp(loaded.world(), "aaa") == country_gdp(sim.world(), "aaa"));
}
