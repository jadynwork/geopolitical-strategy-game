#include "gsg/data/loader.hpp"
#include "gsg/sim/save.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/sim/world_state.hpp"
#include "test_harness.hpp"

#include <cstdio>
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
  original.world().find_country("mex")->readiness = 0.4;

  const auto text = gsg::serialize_simulation(original);
  GSG_EXPECT(text.find("version=54") != std::string::npos);
  GSG_EXPECT(text.find("military_spending") != std::string::npos);
  GSG_EXPECT(text.find("army_strength") != std::string::npos);
  GSG_EXPECT(text.find("readiness") != std::string::npos);

  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, text);
  GSG_EXPECT(restored == original);
  GSG_EXPECT(restored.world().find_country("mex")->military_spending == 0.6);
  GSG_EXPECT(restored.world().find_country("mex")->army_strength == 12.5);
  GSG_EXPECT(restored.world().find_country("mex")->readiness == 0.4);
  GSG_EXPECT(restored.world().find_country("usa")->military_spending ==
             gsg::EconomyParams::k_default_military_spending);
  GSG_EXPECT(restored.world().find_country("usa")->army_strength ==
             gsg::EconomyParams::k_placeholder_initial_army_strength);
  GSG_EXPECT(restored.world().find_country("usa")->readiness ==
             gsg::EconomyParams::k_default_readiness);
}

GSG_TEST(military_v40_save_loads_default_readiness) {
  const auto data = load_example_world();
  gsg::Simulation original{};
  original.load_world_data(data);
  original.world().find_country("mex")->readiness = 0.8;
  auto text = gsg::serialize_simulation(original);
  const auto ver = text.find("version=54");
  GSG_EXPECT(ver != std::string::npos);
  text.replace(ver, std::string("version=54").size(), "version=40");

  gsg::Simulation old{};
  gsg::deserialize_simulation(old, text);
  GSG_EXPECT(old.world().find_country("mex")->readiness ==
             gsg::EconomyParams::k_default_readiness);
  GSG_EXPECT(old.world().find_country("mex")->army_strength ==
             gsg::EconomyParams::k_placeholder_initial_army_strength);
  const auto upgraded = gsg::serialize_simulation(old);
  GSG_EXPECT(upgraded.find("version=54") != std::string::npos);
}

GSG_TEST(military_placeholder_does_not_suppress_unrest) {
  auto base = make_two_region_country(0.40);
  auto none = make_two_region_country(0.40);
  none.countries()[0].army_strength = 0.0;
  base.apply_economy_day();
  none.apply_economy_day();
  GSG_EXPECT(base.regions()[0].unrest == none.regions()[0].unrest);
  GSG_EXPECT(base.countries()[0].army_strength ==
             gsg::EconomyParams::k_placeholder_initial_army_strength);
  GSG_EXPECT(base.countries()[0].readiness == gsg::EconomyParams::k_default_readiness);
}

GSG_TEST(military_deterrence_suppresses_unrest) {
  auto calm = make_two_region_country(0.40);
  auto base = make_two_region_country(0.40);
  calm.countries()[0].army_strength = 80.0;
  calm.countries()[0].readiness = 1.0;
  calm.apply_economy_day();
  base.apply_economy_day();
  GSG_EXPECT(calm.regions()[0].unrest < base.regions()[0].unrest);
  GSG_EXPECT(calm.regions()[1].unrest < base.regions()[1].unrest);
  GSG_EXPECT(gsg::military_deterrence(calm.countries()[0]) >
             gsg::military_deterrence(base.countries()[0]));
  GSG_EXPECT(gsg::military_power_projection(calm.countries()[0]) >
             gsg::military_deterrence(calm.countries()[0]) * 0.2);
}

GSG_TEST(military_readiness_rises_with_spending_and_research) {
  auto plain = make_two_region_country(0.20);
  auto spend = make_two_region_country(0.20);
  auto study = make_two_region_country(0.20);
  GSG_EXPECT(spend.set_military_spending("testland", 1.0));
  study.countries()[0].research_level = 2.0;

  plain.apply_economy_day();
  spend.apply_economy_day();
  study.apply_economy_day();

  GSG_EXPECT(plain.countries()[0].readiness == gsg::EconomyParams::k_default_readiness);
  GSG_EXPECT(spend.countries()[0].readiness > gsg::EconomyParams::k_default_readiness);
  GSG_EXPECT(study.countries()[0].readiness > gsg::EconomyParams::k_default_readiness);
  GSG_EXPECT(study.countries()[0].military_spending ==
             gsg::EconomyParams::k_default_military_spending);
}

GSG_TEST(military_recruitment_stops_at_population_and_budget) {
  auto capped = make_two_region_country(0.0);
  capped.regions()[0].population = 10000.0;
  capped.regions()[1].population = 0.0;
  capped.countries()[0].army_strength = 0.0;
  capped.countries()[0].treasury = 100000.0;
  GSG_EXPECT(capped.set_military_spending("testland", 1.0));
  capped.apply_economy_day();
  // 20% of 10,000 people / 10,000 per point. The uncapped step is larger.
  const double cap = 10000.0 * gsg::EconomyParams::k_max_mobilization /
                     gsg::EconomyParams::k_personnel_per_strength;
  GSG_EXPECT(capped.countries()[0].army_strength == cap);

  auto broke = make_two_region_country(0.0);
  broke.countries()[0].army_strength = 0.0;
  broke.countries()[0].treasury = 0.0;
  broke.countries()[0].tax_rate = 0.0;
  broke.regions()[0].production = 0.0;
  broke.regions()[1].production = 0.0;
  GSG_EXPECT(broke.set_military_spending("testland", 1.0));
  broke.apply_economy_day();
  GSG_EXPECT(broke.countries()[0].army_strength == 0.0);
}

GSG_TEST(military_ai_tracks_spending_player_does_not) {
  auto world = make_two_region_country(0.0);
  gsg::CountryState other;
  other.id = "other";
  other.name = "Other";
  other.iso2 = "OT";
  other.capital_region = "other_a";
  other.treasury = 100.0;
  other.military_spending = gsg::EconomyParams::k_default_military_spending;
  other.army_strength = 0.0;
  other.readiness = gsg::EconomyParams::k_default_readiness;
  gsg::RegionState region;
  region.id = "other_a";
  region.country = "other";
  region.name = "OA";
  region.production = 10.0;
  auto countries = world.countries();
  countries.push_back(other);
  auto regions = world.regions();
  regions.push_back(region);
  world.set_countries(countries);
  world.set_regions(regions);
  world.countries()[0].army_strength = 0.0;
  GSG_EXPECT(world.set_player_country("testland"));

  world.apply_economy_day();

  // Default spending supports 10 per region. The AI steps 0.5 toward that.
  GSG_EXPECT(world.find_country("other")->army_strength == 0.5);
  // The player at default spending does not recruit from zero.
  GSG_EXPECT(world.find_country("testland")->army_strength == 0.0);
}

// A player country whose seeded military slider sits under the default kept
// losing army every day until none was left (China, 1.7% of GDP, lost all 253
// points in about 450 days). Cutting spending now shrinks the army only to
// what the spending supports.
GSG_TEST(military_player_below_default_keeps_the_army_its_spending_supports) {
  for (const double start : {10.0, 30.0}) {
    auto world = make_two_region_country(0.0);
    for (auto& r : world.regions()) r.population = 1.0e6;
    world.countries()[0].treasury = 1.0e6;
    world.countries()[0].army_strength = start;
    GSG_EXPECT(world.set_player_country("testland"));
    GSG_EXPECT(world.set_military_spending("testland", 0.2));
    // Shrinking runs 0.5 x (0.25 - 0.2) x 2 regions = 0.05 a day.
    for (int i = 0; i < 400; ++i) {
      world.apply_economy_day();
      world.countries()[0].treasury = 1.0e6;
    }
    // 0.2 spending supports 40 x 0.2 x 2 regions = 16.
    const double supported = gsg::EconomyParams::k_army_supported_per_region * 0.2 * 2.0;
    const double army = world.find_country("testland")->army_strength;
    if (start < supported) {
      GSG_EXPECT(army == start);
    } else {
      GSG_EXPECT(std::abs(army - supported) < 1e-9);
    }
  }
}
