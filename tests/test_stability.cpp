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
  return std::fabs(a - b) < 1e-12;
}

} // namespace

GSG_TEST(stability_zero_treasury_raises_unrest) {
  gsg::WorldState world;
  gsg::CountryState country;
  country.id = "broke";
  country.name = "Broke";
  country.iso2 = "BR";
  country.capital_region = "broke_a";
  country.treasury = 0.0;

  gsg::RegionState region;
  region.id = "broke_a";
  region.country = "broke";
  region.name = "A";
  region.unrest = 0.20;
  region.baseline_unrest = 0.20;
  region.production = 10.0;

  world.set_countries({country});
  world.set_regions({region});
  world.apply_stability_day();

  GSG_EXPECT(nearly_equal(world.regions()[0].unrest,
                          0.20 + gsg::EconomyParams::k_placeholder_broke_unrest_raise));
}

GSG_TEST(stability_positive_treasury_recovers_toward_baseline) {
  gsg::WorldState world;
  gsg::CountryState country;
  country.id = "ok";
  country.name = "Ok";
  country.iso2 = "OK";
  country.capital_region = "ok_a";
  country.treasury = 50.0;

  gsg::RegionState region;
  region.id = "ok_a";
  region.country = "ok";
  region.name = "A";
  region.baseline_unrest = 0.10;
  region.unrest = 0.25; // above baseline
  region.production = 10.0;

  world.set_countries({country});
  world.set_regions({region});
  world.apply_stability_day();

  // The gap (0.15) is far from baseline, so the proportional pull (1% of the
  // gap, balance D-008) is larger than the flat step and sets the day's move.
  GSG_EXPECT(nearly_equal(world.regions()[0].unrest,
                          0.25 - gsg::EconomyParams::k_unrest_recover_rate * 0.15));
}

GSG_TEST(stability_unrest_stays_in_range) {
  gsg::WorldState world;
  gsg::CountryState broke;
  broke.id = "broke";
  broke.name = "Broke";
  broke.iso2 = "BR";
  broke.capital_region = "broke_a";
  broke.treasury = 0.0;

  gsg::RegionState high;
  high.id = "broke_a";
  high.country = "broke";
  high.name = "A";
  high.unrest = 0.995;
  high.baseline_unrest = 0.5;
  high.production = 10.0;

  world.set_countries({broke});
  world.set_regions({high});
  world.apply_stability_day();
  GSG_EXPECT(world.regions()[0].unrest <= 1.0);
  GSG_EXPECT(world.regions()[0].unrest >= 0.0);

  gsg::CountryState ok;
  ok.id = "ok";
  ok.name = "Ok";
  ok.iso2 = "OK";
  ok.capital_region = "ok_b";
  ok.treasury = 10.0;

  gsg::RegionState low;
  low.id = "ok_b";
  low.country = "ok";
  low.name = "B";
  low.unrest = 0.001;
  low.baseline_unrest = 0.0;
  low.production = 10.0;

  world.set_countries({ok});
  world.set_regions({low});
  world.apply_stability_day();
  GSG_EXPECT(world.regions()[0].unrest <= 1.0);
  GSG_EXPECT(world.regions()[0].unrest >= 0.0);
}

GSG_TEST(stability_same_seed_matches) {
  const auto data = load_example_world();
  gsg::SimulationConfig cfg{};
  cfg.rng_seed = 0x57AB01ULL;

  gsg::Simulation a{cfg};
  gsg::Simulation b{cfg};
  a.load_world_data(data);
  b.load_world_data(data);
  for (int i = 0; i < 25; ++i) {
    a.tick_one_day();
    b.tick_one_day();
  }
  GSG_EXPECT(a == b);
}

GSG_TEST(stability_save_load_preserves_unrest) {
  const auto data = load_example_world();
  gsg::SimulationConfig cfg{};
  cfg.rng_seed = 99;

  gsg::Simulation original{cfg};
  original.load_world_data(data);
  // Force a broke country so stability mutates unrest distinctly.
  original.world().find_country("usa")->treasury = 0.0;
  original.world().apply_stability_day();

  const auto text = gsg::serialize_simulation(original);
  GSG_EXPECT(text.find("version=46") != std::string::npos);
  GSG_EXPECT(text.find("baseline_unrest") != std::string::npos);

  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, text);
  GSG_EXPECT(restored == original);
  GSG_EXPECT(restored.world().regions()[0].unrest == original.world().regions()[0].unrest);
  GSG_EXPECT(restored.world().regions()[0].baseline_unrest ==
             original.world().regions()[0].baseline_unrest);
}

GSG_TEST(unrest_recovers_a_share_of_the_gap_far_from_baseline) {
  // Balance D-008: far from baseline, unrest recovers 1% of the gap each day,
  // which is more than the flat step. A chronic pressure therefore settles at
  // baseline + pressure / rate instead of climbing until the region rebels.
  gsg::WorldState world;
  gsg::CountryState country;
  country.id = "ok";
  country.name = "OK";
  country.iso2 = "OK";
  country.capital_region = "ok_a";
  country.treasury = 50.0;

  gsg::RegionState region;
  region.id = "ok_a";
  region.country = "ok";
  region.name = "A";
  region.baseline_unrest = 0.10;
  region.unrest = 0.80;
  region.production = 10.0;

  world.set_countries({country});
  world.set_regions({region});
  world.apply_stability_day();

  GSG_EXPECT(nearly_equal(world.regions()[0].unrest,
                          0.80 - gsg::EconomyParams::k_unrest_recover_rate * 0.70));
}
