#include "gsg/data/loader.hpp"
#include "gsg/sim/save.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/sim/world_state.hpp"
#include "test_harness.hpp"

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <string>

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
  return std::fabs(a - b) < 1e-12;
}

} // namespace

GSG_TEST(economy_one_day_matches_documented_formula) {
  // Manual PLACEHOLDER world — not sample statistics.
  gsg::WorldState world;
  gsg::CountryState country;
  country.id = "testland";
  country.name = "Testland";
  country.iso2 = "TL";
  country.capital_region = "test_a";
  country.treasury = 100.0;
  country.spending_level = gsg::EconomyParams::k_default_spending_level; // 0.5

  gsg::RegionState a;
  a.id = "test_a";
  a.country = "testland";
  a.name = "A";
  a.unrest = 0.10;
  a.baseline_unrest = 0.10;
  a.production = 10.0;

  gsg::RegionState b;
  b.id = "test_b";
  b.country = "testland";
  b.name = "B";
  b.unrest = 0.20;
  b.baseline_unrest = 0.20;
  b.production = 10.0;

  world.set_countries({country});
  world.set_regions({a, b});

  // income = 10*(1-0.1) + 10*(1-0.2) = 9 + 8 = 17
  // upkeep = 2.0 * 2 = 4
  // public_spend = 3.0 * 0.5 * 2 = 3
  // military_cost = 4.0 * 0.25 * 2 = 2 (default military_spending)
  // treasury = 100 + 17 - 4 - 3 - 2 = 108
  world.apply_economy_day();

  GSG_EXPECT(nearly_equal(world.countries()[0].treasury, 108.0));
  GSG_EXPECT(nearly_equal(world.countries()[0].army_strength, 10.0));
}

GSG_TEST(economy_treasury_clamps_at_zero) {
  gsg::WorldState world;
  gsg::CountryState country;
  country.id = "broke";
  country.name = "Broke";
  country.iso2 = "BR";
  country.capital_region = "broke_a";
  country.treasury = 1.0;

  gsg::RegionState a;
  a.id = "broke_a";
  a.country = "broke";
  a.name = "A";
  a.unrest = 0.0;
  a.production = 0.0; // no income; unpaid costs become debt

  world.set_countries({country});
  world.set_regions({a});
  world.apply_economy_day();
  GSG_EXPECT(nearly_equal(world.countries()[0].treasury, 0.0));
  GSG_EXPECT(world.countries()[0].debt > 0.0);
}

GSG_TEST(economy_same_seed_same_treasury) {
  const auto data = load_example_world();
  gsg::SimulationConfig cfg{};
  cfg.rng_seed = 0xEC0001ULL;

  gsg::Simulation a{cfg};
  gsg::Simulation b{cfg};
  a.load_world_data(data);
  b.load_world_data(data);

  for (int i = 0; i < 30; ++i) {
    a.tick_one_day();
    b.tick_one_day();
  }

  GSG_EXPECT(a == b);
  const auto* usa_a = a.world().find_country("usa");
  const auto* usa_b = b.world().find_country("usa");
  GSG_EXPECT(usa_a != nullptr);
  GSG_EXPECT(usa_b != nullptr);
  GSG_EXPECT(usa_a->treasury == usa_b->treasury);
  GSG_EXPECT(usa_a->treasury != gsg::EconomyParams::k_placeholder_initial_treasury);
}

GSG_TEST(economy_save_load_preserves_treasury) {
  const auto data = load_example_world();
  gsg::SimulationConfig cfg{};
  cfg.rng_seed = 42;

  gsg::Simulation original{cfg};
  original.load_world_data(data);
  for (int i = 0; i < 12; ++i) {
    original.tick_one_day();
  }

  const auto text = gsg::serialize_simulation(original);
  GSG_EXPECT(text.find("version=30") != std::string::npos);
  GSG_EXPECT(text.find("treasury") != std::string::npos);
  GSG_EXPECT(text.find("production") != std::string::npos);

  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, text);
  GSG_EXPECT(restored == original);

  const auto* usa = restored.world().find_country("usa");
  GSG_EXPECT(usa != nullptr);
  GSG_EXPECT(usa->treasury == original.world().find_country("usa")->treasury);
}
