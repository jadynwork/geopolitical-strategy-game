#include "gsg/data/loader.hpp"
#include "gsg/sim/save.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/sim/world_state.hpp"
#include "test_harness.hpp"

#include <cmath>
#include <cstdlib>
#include <filesystem>

namespace fs = std::filesystem;

namespace {

fs::path example_world_dir() {
  if (const char* env = std::getenv("GSG_DATA_ROOT")) {
    return fs::path(env) / "world" / "example";
  }
  return fs::path("data") / "world" / "example";
}

gsg::data::WorldData load_example_world() {
  const fs::path root = example_world_dir();
  const auto result = gsg::data::load_world((root / "countries.gsd").string(),
                                            (root / "regions.gsd").string());
  GSG_EXPECT(result.ok());
  return *result.world;
}

[[nodiscard]] bool nearly_equal(double a, double b) {
  return std::fabs(a - b) < 1e-9;
}

gsg::WorldState make_one_region(double unrest, double population) {
  gsg::WorldState world;
  gsg::CountryState country;
  country.id = "testland";
  country.name = "Testland";
  country.iso2 = "TL";
  country.capital_region = "test_a";

  gsg::RegionState region;
  region.id = "test_a";
  region.country = "testland";
  region.name = "A";
  region.unrest = unrest;
  region.baseline_unrest = unrest;
  region.population = population;

  world.set_countries({country});
  world.set_regions({region});
  return world;
}

} // namespace

GSG_TEST(population_grows_by_documented_formula) {
  auto world = make_one_region(0.0, 1000000.0);
  world.apply_population_day();
  // growth = 1e6 * 0.00005 * (1 - 0) = 50
  GSG_EXPECT(nearly_equal(world.regions()[0].population, 1000050.0));
}

GSG_TEST(population_high_unrest_slows_growth) {
  auto calm = make_one_region(0.0, 1000000.0);
  auto tense = make_one_region(0.8, 1000000.0);
  calm.apply_population_day();
  tense.apply_population_day();
  GSG_EXPECT(tense.regions()[0].population < calm.regions()[0].population);
  // tense growth = 1e6 * 0.00005 * 0.2 = 10 → 1000010
  GSG_EXPECT(nearly_equal(tense.regions()[0].population, 1000010.0));
}

GSG_TEST(population_never_below_zero) {
  auto world = make_one_region(0.0, -5.0);
  world.apply_population_day();
  GSG_EXPECT(world.regions()[0].population == 0.0);
}

GSG_TEST(population_default_when_gsd_omits_field) {
  const auto data = load_example_world();
  const auto world = gsg::WorldState::from_world_data(data);
  GSG_EXPECT(!world.regions().empty());
  for (const auto& r : world.regions()) {
    GSG_EXPECT(r.population == gsg::EconomyParams::k_default_region_population);
  }
}

GSG_TEST(population_same_seed_matches) {
  const auto data = load_example_world();
  gsg::SimulationConfig cfg{};
  cfg.rng_seed = 0xA0B01ULL;

  gsg::Simulation a{cfg};
  gsg::Simulation b{cfg};
  a.load_world_data(data);
  b.load_world_data(data);

  for (int i = 0; i < 25; ++i) {
    a.tick_one_day();
    b.tick_one_day();
  }
  GSG_EXPECT(a == b);
  GSG_EXPECT(a.world().regions()[0].population >
             gsg::EconomyParams::k_default_region_population);
}

GSG_TEST(population_save_load_preserves_value) {
  const auto data = load_example_world();
  gsg::Simulation original{};
  original.load_world_data(data);
  original.world().regions()[0].population = 1234567.5;

  const auto text = gsg::serialize_simulation(original);
  GSG_EXPECT(text.find("version=40") != std::string::npos);
  GSG_EXPECT(text.find("population") != std::string::npos);

  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, text);
  GSG_EXPECT(restored == original);
  GSG_EXPECT(nearly_equal(restored.world().regions()[0].population, 1234567.5));
}

gsg::WorldState make_income_region(double population) {
  gsg::WorldState world;
  gsg::CountryState country;
  country.id = "testland";
  country.name = "Testland";
  country.iso2 = "TL";
  country.capital_region = "test_a";
  country.treasury = 100.0;

  gsg::RegionState region;
  region.id = "test_a";
  region.country = "testland";
  region.name = "A";
  region.unrest = 0.0;
  region.baseline_unrest = 0.0;
  region.production = 10.0;
  region.infrastructure = gsg::EconomyParams::k_default_infrastructure;
  region.population = population;
  region.gdp = gsg::EconomyParams::k_default_region_gdp;

  world.set_countries({country});
  world.set_regions({region});
  return world;
}

GSG_TEST(population_scales_regional_income_contribution) {
  auto low = make_income_region(500000.0);   // scale 0.5
  auto mid = make_income_region(
      gsg::EconomyParams::k_default_region_population); // scale 1.0
  auto high = make_income_region(2000000.0); // scale 2.0

  low.apply_economy_day();
  mid.apply_economy_day();
  high.apply_economy_day();

  GSG_EXPECT(low.countries()[0].treasury < mid.countries()[0].treasury);
  GSG_EXPECT(high.countries()[0].treasury > mid.countries()[0].treasury);

  // mid: income 10, costs 5.5 incl army upkeep → treasury 104.5 (scale 1)
  GSG_EXPECT(nearly_equal(mid.countries()[0].treasury, 104.5));
  // low: pop scale 0.5 → income 5, costs 2.75 → treasury 102.25
  GSG_EXPECT(nearly_equal(low.countries()[0].treasury, 102.25));
  // high: pop scale 2 → income 20, costs 11 → treasury 109
  GSG_EXPECT(nearly_equal(high.countries()[0].treasury, 109.0));
}

GSG_TEST(population_default_first_day_matches_prior_income) {
  auto world = make_income_region(
      gsg::EconomyParams::k_default_region_population);
  world.apply_economy_day();
  // Same first-day treasury as before population scaling (infra 0.5, pop default).
  GSG_EXPECT(nearly_equal(world.countries()[0].treasury, 104.5));
}
