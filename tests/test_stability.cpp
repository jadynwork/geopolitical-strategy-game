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
  country.debt = 650.0;  // debt/GDP 0.65, just past the sustainable ratio (D-010)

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

  const double debt_unrest = gsg::EconomyParams::k_debt_unrest_rate *
                            (0.65 - gsg::EconomyParams::k_debt_sustainable_ratio);
  GSG_EXPECT(nearly_equal(world.regions()[0].unrest,
                          0.20 + gsg::EconomyParams::k_placeholder_broke_unrest_raise +
                              debt_unrest));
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

  // 0.15 above baseline: the proportional pull (D-008) beats the flat step.
  GSG_EXPECT(nearly_equal(world.regions()[0].unrest,
                          0.25 - gsg::EconomyParams::k_unrest_recover_rate * 0.15));

  // Close to baseline the flat step still applies.
  auto near = world;
  near.regions()[0].unrest = 0.12;
  near.apply_stability_day();
  GSG_EXPECT(nearly_equal(near.regions()[0].unrest,
                          0.12 - gsg::EconomyParams::k_placeholder_stable_unrest_recover));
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
  GSG_EXPECT(text.find("version=42") != std::string::npos);
  GSG_EXPECT(text.find("baseline_unrest") != std::string::npos);

  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, text);
  GSG_EXPECT(restored == original);
  GSG_EXPECT(restored.world().regions()[0].unrest == original.world().regions()[0].unrest);
  GSG_EXPECT(restored.world().regions()[0].baseline_unrest ==
             original.world().regions()[0].baseline_unrest);
}
