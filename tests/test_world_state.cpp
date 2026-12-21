#include "gsg/data/loader.hpp"
#include "gsg/sim/save.hpp"
#include "gsg/sim/simulation.hpp"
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

  // Some region must have moved (proves live tick). Unrest alone is no longer
  // guaranteed to move: an empty treasury only raises it through the risk
  // premium (economy stage 4), and the example world has none, so GDP or
  // unemployment must show the tick instead.
  bool moved = false;
  for (std::size_t i = 0; i < a.world().regions().size(); ++i) {
    const auto& now = a.world().regions()[i];
    const auto& start = data.regions[i];
    if (now.unrest != start.unrest || now.gdp != start.gdp ||
        now.unemployment != start.unemployment) {
      moved = true;
      break;
    }
  }
  GSG_EXPECT(moved);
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
  GSG_EXPECT(text.find("version=52") != std::string::npos);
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

GSG_TEST(roster_world_ticks_and_saves_deterministically) {
  fs::path root = example_world_dir().parent_path() / "roster";
  const auto result = gsg::data::load_world((root / "countries.gsd").string(),
                                            (root / "regions.gsd").string());
  GSG_EXPECT(result.ok());
  GSG_EXPECT(result.world.has_value());
  const auto& data = *result.world;
  GSG_EXPECT(data.countries.size() == 195);
  GSG_EXPECT(data.regions.size() == 3360);

  gsg::SimulationConfig cfg{};
  cfg.rng_seed = 1;
  cfg.initial_speed = 1;

  gsg::Simulation a{cfg};
  gsg::Simulation b{cfg};
  a.load_world_data(data);
  b.load_world_data(data);

  bool saw_usa = false;
  const gsg::data::Country* usa_data = nullptr;
  const gsg::data::Country* isl_data = nullptr;
  for (const auto& country : data.countries) {
    if (country.id == "USA") {
      usa_data = &country;
    } else if (country.id == "ISL") {
      isl_data = &country;
    }
  }
  for (const auto& country : a.world().countries()) {
    GSG_EXPECT(country.army_strength >= 0.0);
    GSG_EXPECT(country.military_spending >= 0.0 && country.military_spending <= 1.0);
    GSG_EXPECT(country.readiness >= 0.0 && country.readiness <= 1.0);
    GSG_EXPECT(std::isfinite(country.treasury));
    if (country.id == "USA") {
      saw_usa = true;
    }
  }
  GSG_EXPECT(saw_usa);
  GSG_EXPECT(usa_data && usa_data->active_personnel && usa_data->military_gdp_share);
  const auto* usa = a.world().find_country("USA");
  GSG_EXPECT(usa != nullptr);
  GSG_EXPECT(usa->army_strength ==
             *usa_data->active_personnel / gsg::EconomyParams::k_personnel_per_strength);
  double expected_military =
      *usa_data->military_gdp_share / gsg::EconomyParams::k_military_gdp_share_at_default *
      gsg::EconomyParams::k_default_military_spending;
  if (expected_military < 0.0) {
    expected_military = 0.0;
  }
  if (expected_military > 1.0) {
    expected_military = 1.0;
  }
  GSG_EXPECT(usa->military_spending == expected_military);
  GSG_EXPECT(usa->readiness == usa->military_spending);
  GSG_EXPECT(isl_data && isl_data->active_personnel && *isl_data->active_personnel == 0.0);
  const auto* isl = a.world().find_country("ISL");
  GSG_EXPECT(isl != nullptr);
  GSG_EXPECT(isl->army_strength == 0.0);
  GSG_EXPECT(isl->military_spending == 0.0);
  GSG_EXPECT(isl->readiness == 0.0);

  for (int i = 0; i < 5; ++i) {
    a.tick_one_day();
    b.tick_one_day();
  }
  GSG_EXPECT(a == b);
  for (const auto& country : a.world().countries()) {
    GSG_EXPECT(std::isfinite(country.treasury));
    GSG_EXPECT(std::isfinite(country.debt));
  }
  for (const auto& region : a.world().regions()) {
    GSG_EXPECT(std::isfinite(region.population));
    GSG_EXPECT(std::isfinite(region.gdp));
  }

  const auto text = gsg::serialize_simulation(a);
  GSG_EXPECT(text.find("version=52") != std::string::npos);
  GSG_EXPECT(text.find("country_count=195") != std::string::npos);
  GSG_EXPECT(text.find("region_count=3360") != std::string::npos);

  gsg::Simulation restored{cfg};
  restored.rng().set_state(1);
  gsg::deserialize_simulation(restored, text);
  GSG_EXPECT(restored == a);
}
