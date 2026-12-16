#include "gsg/data/loader.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/sim/world_state.hpp"
#include "test_harness.hpp"

#include <cmath>
#include <cstdlib>
#include <filesystem>

namespace fs = std::filesystem;

namespace {

[[nodiscard]] bool nearly_equal(double a, double b, double eps = 1e-12) {
  return std::fabs(a - b) < eps;
}

gsg::data::WorldData load_example_world() {
  fs::path root = fs::path("data") / "world" / "example";
  if (const char* env = std::getenv("GSG_DATA_ROOT")) {
    root = fs::path(env) / "world" / "example";
  }
  const auto result = gsg::data::load_world((root / "countries.gsd").string(),
                                            (root / "regions.gsd").string());
  GSG_EXPECT(result.ok());
  return *result.world;
}

} // namespace

GSG_TEST(economy_pass_interest_charged_once_per_day) {
  gsg::WorldState world;
  gsg::CountryState country;
  country.id = "debtor";
  country.name = "Debtor";
  country.iso2 = "DB";
  country.capital_region = "none";
  country.treasury = 10.0;
  country.debt = 365.0;
  country.interest_rate = 0.04;
  country.inflation = 0.02;
  country.army_strength = 0.0;
  world.set_countries({country});
  world.set_regions({});

  gsg::DeterministicRng rng{1};
  world.advance_day(rng);

  // Single charge: 365 * 0.04 / 365 = 0.04, paid from treasury.
  GSG_EXPECT(nearly_equal(world.countries()[0].last_debt_interest, 0.04));
  GSG_EXPECT(nearly_equal(world.countries()[0].debt, 365.0));
  GSG_EXPECT(nearly_equal(world.countries()[0].treasury, 10.0 - 0.04));
}

GSG_TEST(economy_pass_default_new_game_stable_day_one) {
  const auto data = load_example_world();
  gsg::Simulation sim{};
  sim.load_world_data(data);

  for (const auto& c : sim.world().countries()) {
    GSG_EXPECT(nearly_equal(c.debt, 0.0));
    GSG_EXPECT(c.treasury > 0.0);
  }
  for (const auto& r : sim.world().regions()) {
    GSG_EXPECT(r.food > 0.0);
    GSG_EXPECT(r.energy > 0.0);
    GSG_EXPECT(r.materials > 0.0);
  }

  sim.tick_one_day();

  for (const auto& c : sim.world().countries()) {
    GSG_EXPECT(nearly_equal(c.debt, 0.0));
    GSG_EXPECT(c.treasury > 0.0);
  }
  for (const auto& r : sim.world().regions()) {
    // Starting ~90 days of use; day 1 must not empty stocks.
    GSG_EXPECT(r.food > 0.0);
    GSG_EXPECT(r.energy > 0.0);
    GSG_EXPECT(r.materials > 0.0);
  }
}

GSG_TEST(economy_pass_army_upkeep_costs_treasury) {
  auto make = [](double army) {
    gsg::WorldState world;
    gsg::CountryState country;
    country.id = "testland";
    country.name = "Testland";
    country.iso2 = "TL";
    country.capital_region = "test_a";
    country.treasury = 100.0;
    country.army_strength = army;
    country.military_spending = gsg::EconomyParams::k_default_military_spending;

    gsg::RegionState region;
    region.id = "test_a";
    region.country = "testland";
    region.name = "A";
    region.unrest = 0.0;
    region.production = 10.0;
    world.set_countries({country});
    world.set_regions({region});
    return world;
  };

  auto zero = make(0.0);
  auto base = make(gsg::EconomyParams::k_placeholder_initial_army_strength);
  auto high = make(50.0);
  zero.apply_economy_day();
  base.apply_economy_day();
  high.apply_economy_day();

  GSG_EXPECT(base.countries()[0].treasury < zero.countries()[0].treasury);
  GSG_EXPECT(high.countries()[0].treasury < base.countries()[0].treasury);
  // Default army upkeep alone does not create day-1 debt with default income.
  GSG_EXPECT(nearly_equal(base.countries()[0].debt, 0.0));
  GSG_EXPECT(base.countries()[0].treasury > 100.0);
}

GSG_TEST(economy_pass_army_upkeep_unpaid_becomes_debt) {
  gsg::WorldState world;
  gsg::CountryState country;
  country.id = "broke";
  country.name = "Broke";
  country.iso2 = "BR";
  country.capital_region = "broke_a";
  country.treasury = 0.0;
  country.tax_rate = 0.0;
  country.spending_level = 0.0;
  country.military_spending = gsg::EconomyParams::k_default_military_spending;
  country.army_strength = 20.0; // upkeep = 2.0; M default keeps strength flat

  gsg::RegionState region;
  region.id = "broke_a";
  region.country = "broke";
  region.name = "A";
  region.production = 0.0;
  world.set_countries({country});
  world.set_regions({region});
  world.apply_economy_day();

  // costs = upkeep 2 + military 1 + army 2 = 5 → unpaid debt
  GSG_EXPECT(nearly_equal(world.countries()[0].treasury, 0.0));
  GSG_EXPECT(world.countries()[0].debt >= 5.0);
}

GSG_TEST(economy_pass_partial_shortage_less_than_empty_gdp) {
  auto make = [](double energy) {
    gsg::WorldState world;
    gsg::CountryState country;
    country.id = "aaa";
    country.name = "Alpha";
    country.iso2 = "AA";
    country.capital_region = "aaa_cap";
    gsg::RegionState region;
    region.id = "aaa_cap";
    region.country = "aaa";
    region.name = "Cap";
    region.unrest = 0.0;
    region.education = 0.5;
    region.healthcare = 0.5;
    region.population = gsg::EconomyParams::k_default_region_population;
    region.energy = energy;
    region.materials = 1000.0; // keep materials out of the penalty
    region.gdp = 1000.0;
    world.set_countries({country});
    world.set_regions({region});
    return world;
  };

  // daily energy use = 100; shortage band = 100.
  auto empty = make(0.0);
  auto partial = make(50.0); // severity 0.5 → half of shortage rate
  auto full = make(1000.0);
  empty.apply_gdp_day();
  partial.apply_gdp_day();
  full.apply_gdp_day();

  GSG_EXPECT(empty.regions()[0].gdp < partial.regions()[0].gdp);
  GSG_EXPECT(partial.regions()[0].gdp < full.regions()[0].gdp);

  // infra/edu/default unemployment → base +0.065; empty -0.2 → 999.865
  GSG_EXPECT(nearly_equal(empty.regions()[0].gdp, 999.865));
  // shortage: rate 0.0001 * 0.5 = 0.00005 → -0.05 → 1000.015
  GSG_EXPECT(nearly_equal(partial.regions()[0].gdp, 1000.015));
  GSG_EXPECT(nearly_equal(full.regions()[0].gdp, 1000.065));
}

GSG_TEST(economy_pass_partial_food_shortage_less_than_empty) {
  auto make = [](double food) {
    gsg::WorldState world;
    gsg::CountryState country;
    country.id = "aaa";
    country.name = "Alpha";
    country.iso2 = "AA";
    country.capital_region = "aaa_cap";
    gsg::RegionState region;
    region.id = "aaa_cap";
    region.country = "aaa";
    region.name = "Cap";
    region.unrest = 0.10;
    region.baseline_unrest = 0.10;
    region.production = 0.0; // isolate shortage vs consumption
    region.population = gsg::EconomyParams::k_default_region_population;
    region.food = food;
    region.energy = 1000.0;
    region.materials = 1000.0;
    world.set_countries({country});
    world.set_regions({region});
    return world;
  };

  // After consumption of 100: empty starts at 0; partial starts at 150 → left 50.
  auto empty = make(0.0);
  auto partial = make(150.0);
  empty.apply_resources_day();
  partial.apply_resources_day();

  GSG_EXPECT(nearly_equal(empty.regions()[0].food, 0.0));
  GSG_EXPECT(nearly_equal(partial.regions()[0].food, 50.0));
  // empty +0.001; partial severity 0.5 → +0.00025
  GSG_EXPECT(nearly_equal(empty.regions()[0].unrest, 0.101));
  GSG_EXPECT(nearly_equal(partial.regions()[0].unrest, 0.10025));
  GSG_EXPECT(partial.regions()[0].unrest < empty.regions()[0].unrest);
}

GSG_TEST(economy_pass_same_seed_matches) {
  const auto data = load_example_world();
  gsg::SimulationConfig cfg{};
  cfg.rng_seed = 0xECFA551ULL;

  gsg::Simulation a{cfg};
  gsg::Simulation b{cfg};
  a.load_world_data(data);
  b.load_world_data(data);
  for (int i = 0; i < 12; ++i) {
    a.tick_one_day();
    b.tick_one_day();
  }
  GSG_EXPECT(a == b);
}
