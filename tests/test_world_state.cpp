#include "gsg/data/loader.hpp"
#include "gsg/sim/save.hpp"
#include "gsg/sim/simulation.hpp"
#include "test_harness.hpp"

#include <cstdlib>
#include <filesystem>
#include <string>

namespace fs = std::filesystem;

namespace {

fs::path example_world_dir() {
  if (const char* env = std::getenv("GSG_DATA_ROOT")) {
    return fs::path(env) / "world" / "example";
  }
  fs::path here = fs::current_path();
  for (int i = 0; i < 6; ++i) {
    const fs::path candidate = here / "data" / "world" / "example";
    if (fs::exists(candidate / "countries.gsd")) {
      return candidate;
    }
    if (!here.has_parent_path() || here.parent_path() == here) {
      break;
    }
    here = here.parent_path();
  }
  return fs::path("data") / "world" / "example";
}

gsg::data::WorldData load_example_world() {
  const fs::path root = example_world_dir();
  const auto result = gsg::data::load_world((root / "countries.gsd").string(),
                                            (root / "regions.gsd").string());
  GSG_EXPECT(result.ok());
  GSG_EXPECT(result.world.has_value());
  return *result.world;
}

} // namespace

GSG_TEST(world_state_initializes_from_placeholder_pack) {
  const auto data = load_example_world();
  gsg::Simulation sim;
  sim.load_world_data(data);

  GSG_EXPECT(sim.world().country_count() == 4);
  GSG_EXPECT(sim.world().region_count() == 8);

  bool found_usa = false;
  for (const auto& c : sim.world().countries()) {
    if (c.id == "usa") {
      found_usa = true;
      GSG_EXPECT(c.iso2 == "US");
      GSG_EXPECT(c.capital_region == "usa_dc");
    }
  }
  GSG_EXPECT(found_usa);

  bool found_west = false;
  for (const auto& r : sim.world().regions()) {
    if (r.id == "usa_west") {
      found_west = true;
      GSG_EXPECT(r.country == "usa");
      GSG_EXPECT(r.unrest == 0.22);
    }
  }
  GSG_EXPECT(found_west);
}

GSG_TEST(world_state_advance_is_deterministic_for_seed) {
  const auto data = load_example_world();

  gsg::SimulationConfig cfg{};
  cfg.rng_seed = 0xA11CEULL;
  cfg.initial_speed = 1;

  gsg::Simulation a{cfg};
  gsg::Simulation b{cfg};
  a.load_world_data(data);
  b.load_world_data(data);

  for (int i = 0; i < 45; ++i) {
    a.tick_one_day();
    b.tick_one_day();
  }

  GSG_EXPECT(a.clock().day_index() == 45);
  GSG_EXPECT(a == b);

  // Placeholder unrest must have moved for at least one region (proves live tick).
  bool unrest_moved = false;
  for (std::size_t i = 0; i < a.world().regions().size(); ++i) {
    if (a.world().regions()[i].unrest != data.regions[i].unrest) {
      unrest_moved = true;
      break;
    }
  }
  GSG_EXPECT(unrest_moved);
}

GSG_TEST(world_state_save_load_round_trip_continues_identically) {
  const auto data = load_example_world();

  gsg::SimulationConfig cfg{};
  cfg.rng_seed = 777ULL;
  cfg.initial_speed = 2;

  gsg::Simulation uninterrupted{cfg};
  uninterrupted.load_world_data(data);
  for (int i = 0; i < 20; ++i) {
    (void)uninterrupted.advance_step();
  }

  gsg::Simulation checkpointed{cfg};
  checkpointed.load_world_data(data);
  for (int i = 0; i < 8; ++i) {
    (void)checkpointed.advance_step();
  }

  const auto text = gsg::serialize_simulation(checkpointed);
  GSG_EXPECT(text.find("version=30") != std::string::npos);
  GSG_EXPECT(text.find("country_count=4") != std::string::npos);
  GSG_EXPECT(text.find("region_count=8") != std::string::npos);

  gsg::Simulation restored{cfg};
  restored.rng().set_state(1);
  gsg::deserialize_simulation(restored, text);
  GSG_EXPECT(restored == checkpointed);

  for (int i = 0; i < 12; ++i) {
    (void)restored.advance_step();
  }

  GSG_EXPECT(restored.clock().day_index() == uninterrupted.clock().day_index());
  GSG_EXPECT(restored.world() == uninterrupted.world());
  GSG_EXPECT(restored == uninterrupted);
}
