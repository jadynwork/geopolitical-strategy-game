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

gsg::WorldState make_two_region_country(double unrest) {
  gsg::WorldState world;
  gsg::CountryState country;
  country.id = "testland";
  country.name = "Testland";
  country.iso2 = "TL";
  country.capital_region = "test_a";
  country.treasury = 100.0;
  country.spending_level = gsg::EconomyParams::k_default_spending_level;
  country.tax_rate = gsg::EconomyParams::k_default_tax_rate;
  country.military_spending = gsg::EconomyParams::k_default_military_spending;
  country.army_strength = gsg::EconomyParams::k_placeholder_initial_army_strength;

  gsg::RegionState a;
  a.id = "test_a";
  a.country = "testland";
  a.name = "A";
  a.unrest = unrest;
  a.baseline_unrest = unrest;
  a.production = 10.0;

  gsg::RegionState b;
  b.id = "test_b";
  b.country = "testland";
  b.name = "B";
  b.unrest = unrest;
  b.baseline_unrest = unrest;
  b.production = 10.0;

  world.set_countries({country});
  world.set_regions({a, b});
  return world;
}

} // namespace

GSG_TEST(military_higher_costs_more) {
  auto low = make_two_region_country(0.20);
  auto high = make_two_region_country(0.20);
  GSG_EXPECT(low.set_military_spending("testland", 0.0));
  GSG_EXPECT(high.set_military_spending("testland", 1.0));

  low.apply_economy_day();
  high.apply_economy_day();

  // military_cost = 4 * M * 2 → low: 0, high: 8
  GSG_EXPECT(high.countries()[0].treasury < low.countries()[0].treasury);
}

GSG_TEST(military_army_grows_above_default_shrinks_below) {
  auto grow = make_two_region_country(0.20);
  auto shrink = make_two_region_country(0.20);
  GSG_EXPECT(grow.set_military_spending("testland", 0.75));
  GSG_EXPECT(shrink.set_military_spending("testland", 0.0));

  grow.apply_economy_day();
  shrink.apply_economy_day();

  // delta = 0.5 * (M - 0.25) * 2
  // grow: 0.5 * 0.5 * 2 = 0.5 → army 10.5
  // shrink: 0.5 * (-0.25) * 2 = -0.25 → army 9.75
  GSG_EXPECT(grow.countries()[0].army_strength >
             gsg::EconomyParams::k_placeholder_initial_army_strength);
  GSG_EXPECT(shrink.countries()[0].army_strength <
             gsg::EconomyParams::k_placeholder_initial_army_strength);
  GSG_EXPECT(grow.countries()[0].army_strength > shrink.countries()[0].army_strength);
}

GSG_TEST(military_army_strength_never_below_zero) {
  auto world = make_two_region_country(0.0);
  world.countries()[0].army_strength = 0.1;
  GSG_EXPECT(world.set_military_spending("testland", 0.0));
  // delta = 0.5 * (0 - 0.25) * 2 = -0.25 → would go negative without clamp
  world.apply_economy_day();
  GSG_EXPECT(world.countries()[0].army_strength == 0.0);
}

GSG_TEST(military_same_seed_and_decisions_match) {
  const auto data = load_example_world();
  gsg::SimulationConfig cfg{};
  cfg.rng_seed = 0xA1101ULL;

  gsg::Simulation a{cfg};
  gsg::Simulation b{cfg};
  a.load_world_data(data);
  b.load_world_data(data);
  GSG_EXPECT(a.world().set_military_spending("usa", 0.8));
  GSG_EXPECT(b.world().set_military_spending("usa", 0.8));

  for (int i = 0; i < 20; ++i) {
    a.tick_one_day();
    b.tick_one_day();
  }
  GSG_EXPECT(a == b);
  GSG_EXPECT(a.world().find_country("usa")->military_spending == 0.8);
  GSG_EXPECT(a.world().find_country("usa")->army_strength >
             gsg::EconomyParams::k_placeholder_initial_army_strength);
  GSG_EXPECT(a.world().find_country("can")->military_spending ==
             gsg::EconomyParams::k_default_military_spending);
}

GSG_TEST(military_save_load_preserves_values) {
  const auto data = load_example_world();
  gsg::Simulation original{};
  original.load_world_data(data);
  GSG_EXPECT(original.world().set_military_spending("mex", 0.6));
  original.world().find_country("mex")->army_strength = 12.5;

  const auto text = gsg::serialize_simulation(original);
  GSG_EXPECT(text.find("version=36") != std::string::npos);
  GSG_EXPECT(text.find("military_spending") != std::string::npos);
  GSG_EXPECT(text.find("army_strength") != std::string::npos);

  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, text);
  GSG_EXPECT(restored == original);
  GSG_EXPECT(restored.world().find_country("mex")->military_spending == 0.6);
  GSG_EXPECT(restored.world().find_country("mex")->army_strength == 12.5);
  GSG_EXPECT(restored.world().find_country("usa")->military_spending ==
             gsg::EconomyParams::k_default_military_spending);
  GSG_EXPECT(restored.world().find_country("usa")->army_strength ==
             gsg::EconomyParams::k_placeholder_initial_army_strength);
}
