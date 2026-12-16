#include "gsg/data/loader.hpp"
#include "gsg/sim/save.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/sim/world_state.hpp"
#include "test_harness.hpp"

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>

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

gsg::WorldState make_one_region(double unrest, double unemployment) {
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
  region.unemployment = unemployment;

  world.set_countries({country});
  world.set_regions({region});
  return world;
}

} // namespace

GSG_TEST(unemployment_defaults_to_five_percent) {
  const auto data = load_example_world();
  const auto world = gsg::WorldState::from_world_data(data);
  GSG_EXPECT(!world.regions().empty());
  for (const auto& r : world.regions()) {
    GSG_EXPECT(r.unemployment == gsg::EconomyParams::k_default_unemployment);
  }
}

GSG_TEST(unemployment_optional_gsd_field) {
  const fs::path tmp = fs::temp_directory_path() / "gsg_unemp_test";
  fs::create_directories(tmp);
  {
    std::ofstream((tmp / "countries.gsd").string()) << R"(
[country]
id = aaa
name = Alpha
iso2 = AA
capital_region = aaa_cap
)";
    std::ofstream((tmp / "regions.gsd").string()) << R"(
[region]
id = aaa_cap
country = aaa
name = Capital
unrest = 0.0
unemployment = 0.12
)";
  }
  const auto result = gsg::data::load_world((tmp / "countries.gsd").string(),
                                            (tmp / "regions.gsd").string());
  GSG_EXPECT(result.ok());
  GSG_EXPECT(result.world->regions[0].unemployment.has_value());
  GSG_EXPECT(*result.world->regions[0].unemployment == 0.12);

  const auto world = gsg::WorldState::from_world_data(*result.world);
  GSG_EXPECT(nearly_equal(world.regions()[0].unemployment, 0.12));

  std::error_code ec;
  fs::remove_all(tmp, ec);
}

GSG_TEST(unemployment_moves_toward_target) {
  // unrest 0.8 → target = 0.05 + 0.25*0.8 = 0.25
  auto rising = make_one_region(0.8, 0.05);
  rising.apply_unemployment_day();
  GSG_EXPECT(nearly_equal(rising.regions()[0].unemployment, 0.052));

  // unemployment above target → steps down
  auto falling = make_one_region(0.0, 0.10); // target = 0.05
  falling.apply_unemployment_day();
  GSG_EXPECT(nearly_equal(falling.regions()[0].unemployment, 0.098));
}

GSG_TEST(unemployment_above_default_raises_unrest) {
  auto world = make_one_region(0.20, 0.15);
  const double unrest_before = world.regions()[0].unrest;
  world.apply_unemployment_day();
  // After drift: target = 0.05+0.25*0.2 = 0.10; unemployment 0.15 → 0.148
  // unrest += 0.002 * (0.148 - 0.05) = 0.000196
  GSG_EXPECT(world.regions()[0].unrest > unrest_before);
  GSG_EXPECT(nearly_equal(world.regions()[0].unemployment, 0.148));
  GSG_EXPECT(nearly_equal(world.regions()[0].unrest, 0.20 + 0.002 * (0.148 - 0.05)));
}

GSG_TEST(unemployment_and_unrest_clamped) {
  auto world = make_one_region(1.0, 1.0);
  // target = clamp(0.05+0.25*1,0,1) = 0.30; unemployment steps down to 0.998
  // unrest += 0.002*(0.998-0.05) but already at 1.0 → stays 1.0
  world.apply_unemployment_day();
  GSG_EXPECT(nearly_equal(world.regions()[0].unemployment, 0.998));
  GSG_EXPECT(nearly_equal(world.regions()[0].unrest, 1.0));

  gsg::data::WorldData data;
  gsg::data::Country c;
  c.id = "aaa";
  c.name = "A";
  c.iso2 = "AA";
  c.capital_region = "aaa_cap";
  data.countries.push_back(c);
  gsg::data::Region r;
  r.id = "aaa_cap";
  r.country = "aaa";
  r.name = "Cap";
  r.unrest = 0.0;
  r.unemployment = 1.5;
  data.regions.push_back(r);
  const auto imported = gsg::WorldState::from_world_data(data);
  GSG_EXPECT(nearly_equal(imported.regions()[0].unemployment, 1.0));
}

GSG_TEST(unemployment_same_seed_matches) {
  const auto data = load_example_world();
  gsg::SimulationConfig cfg{};
  cfg.rng_seed = 0x04E01ULL;

  gsg::Simulation a{cfg};
  gsg::Simulation b{cfg};
  a.load_world_data(data);
  b.load_world_data(data);

  for (int i = 0; i < 22; ++i) {
    a.tick_one_day();
    b.tick_one_day();
  }
  GSG_EXPECT(a == b);
}

GSG_TEST(unemployment_save_load_preserves_value) {
  const auto data = load_example_world();
  gsg::Simulation original{};
  original.load_world_data(data);
  original.world().regions()[0].unemployment = 0.17;

  const auto text = gsg::serialize_simulation(original);
  GSG_EXPECT(text.find("version=19") != std::string::npos);
  GSG_EXPECT(text.find("unemployment") != std::string::npos);

  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, text);
  GSG_EXPECT(restored == original);
  GSG_EXPECT(nearly_equal(restored.world().regions()[0].unemployment, 0.17));
  GSG_EXPECT(restored.world().regions()[1].unemployment ==
             gsg::EconomyParams::k_default_unemployment);
}
