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
  GSG_EXPECT(text.find("version=28") != std::string::npos);
  GSG_EXPECT(text.find("population") != std::string::npos);

  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, text);
  GSG_EXPECT(restored == original);
  GSG_EXPECT(nearly_equal(restored.world().regions()[0].population, 1234567.5));
}
