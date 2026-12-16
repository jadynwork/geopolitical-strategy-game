#include "gsg/data/loader.hpp"
#include "gsg/sim/save.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/sim/world_state.hpp"
#include "test_harness.hpp"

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

gsg::WorldState make_one_region(double unrest) {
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
  region.unrest = unrest;
  region.baseline_unrest = unrest;
  region.production = 10.0;

  world.set_countries({country});
  world.set_regions({region});
  return world;
}

} // namespace

GSG_TEST(rebellion_threshold_marks_after_30_high_days) {
  auto world = make_one_region(0.85);
  for (std::uint32_t i = 0; i < gsg::EconomyParams::k_rebellion_days_required - 1; ++i) {
    world.regions()[0].unrest = 0.85;
    world.apply_rebellion_day();
    GSG_EXPECT(!world.regions()[0].rebelling);
    GSG_EXPECT(world.regions()[0].high_unrest_days == i + 1);
  }

  world.regions()[0].unrest = 0.85;
  world.apply_rebellion_day();
  GSG_EXPECT(world.regions()[0].rebelling);
  GSG_EXPECT(world.regions()[0].high_unrest_days ==
             gsg::EconomyParams::k_rebellion_days_required);

  // Stays rebelling even if unrest later drops (no end path yet).
  world.regions()[0].unrest = 0.1;
  world.apply_rebellion_day();
  GSG_EXPECT(world.regions()[0].rebelling);
  GSG_EXPECT(world.regions()[0].high_unrest_days == 0);
}

GSG_TEST(rebellion_counter_resets_below_threshold) {
  auto world = make_one_region(0.9);
  for (int i = 0; i < 10; ++i) {
    world.regions()[0].unrest = 0.9;
    world.apply_rebellion_day();
  }
  GSG_EXPECT(world.regions()[0].high_unrest_days == 10);
  GSG_EXPECT(!world.regions()[0].rebelling);

  world.regions()[0].unrest = 0.79;
  world.apply_rebellion_day();
  GSG_EXPECT(world.regions()[0].high_unrest_days == 0);
  GSG_EXPECT(!world.regions()[0].rebelling);

  // Need a full 30 consecutive days again after the reset.
  for (std::uint32_t i = 0; i < gsg::EconomyParams::k_rebellion_days_required; ++i) {
    world.regions()[0].unrest = 0.8;
    world.apply_rebellion_day();
  }
  GSG_EXPECT(world.regions()[0].rebelling);
  GSG_EXPECT(world.regions()[0].high_unrest_days ==
             gsg::EconomyParams::k_rebellion_days_required);
}

GSG_TEST(rebellion_same_seed_matches) {
  const auto data = load_example_world();
  gsg::SimulationConfig cfg{};
  cfg.rng_seed = 0x4EB01ULL;

  gsg::Simulation a{cfg};
  gsg::Simulation b{cfg};
  a.load_world_data(data);
  b.load_world_data(data);

  // Force high starting unrest so rebellion can fire deterministically.
  for (auto& r : a.world().regions()) {
    r.unrest = 0.95;
    r.baseline_unrest = 0.95;
  }
  for (auto& r : b.world().regions()) {
    r.unrest = 0.95;
    r.baseline_unrest = 0.95;
  }

  for (int i = 0; i < 40; ++i) {
    a.tick_one_day();
    b.tick_one_day();
  }
  GSG_EXPECT(a == b);
  GSG_EXPECT(a.world().regions()[0].rebelling);
}

GSG_TEST(rebellion_save_load_preserves_state) {
  const auto data = load_example_world();
  gsg::Simulation original{};
  original.load_world_data(data);
  auto& region = original.world().regions()[0];
  region.unrest = 0.91;
  region.baseline_unrest = 0.91;
  region.high_unrest_days = 17;
  region.rebelling = false;

  const auto text = gsg::serialize_simulation(original);
  GSG_EXPECT(text.find("version=12") != std::string::npos);
  GSG_EXPECT(text.find("high_unrest_days") != std::string::npos);
  GSG_EXPECT(text.find("rebelling") != std::string::npos);

  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, text);
  GSG_EXPECT(restored == original);
  GSG_EXPECT(restored.world().regions()[0].high_unrest_days == 17);
  GSG_EXPECT(!restored.world().regions()[0].rebelling);

  // Also preserve a true rebelling flag.
  original.world().regions()[0].rebelling = true;
  original.world().regions()[0].high_unrest_days = 30;
  const auto rebel_text = gsg::serialize_simulation(original);
  gsg::Simulation rebel_restored{};
  gsg::deserialize_simulation(rebel_restored, rebel_text);
  GSG_EXPECT(rebel_restored.world().regions()[0].rebelling);
  GSG_EXPECT(rebel_restored.world().regions()[0].high_unrest_days == 30);
}
