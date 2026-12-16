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
  GSG_EXPECT(text.find("version=41") != std::string::npos);
  GSG_EXPECT(text.find("unemployment") != std::string::npos);

  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, text);
  GSG_EXPECT(restored == original);
  GSG_EXPECT(nearly_equal(restored.world().regions()[0].unemployment, 0.17));
  GSG_EXPECT(restored.world().regions()[1].unemployment ==
             gsg::EconomyParams::k_default_unemployment);
}

GSG_TEST(unemployment_rises_after_a_gdp_fall_and_stays_capped) {
  auto fallen = make_one_region(0.0, 0.05);
  auto held = make_one_region(0.0, 0.05);
  fallen.regions()[0].gdp_drop = 0.40; // above the cap; still one step
  fallen.apply_unemployment_day();
  held.apply_unemployment_day();
  GSG_EXPECT(fallen.regions()[0].unemployment > held.regions()[0].unemployment);
  GSG_EXPECT(nearly_equal(fallen.regions()[0].unemployment,
                          0.05 + gsg::EconomyParams::k_unemployment_adjust_step));
  GSG_EXPECT(nearly_equal(held.regions()[0].unemployment, 0.05));

  auto declining = make_one_region(1.0, 1.0);
  declining.regions()[0].infrastructure = 0.0;
  declining.regions()[0].education = 0.0;
  declining.regions()[0].healthcare = 0.5;
  declining.regions()[0].crime = gsg::EconomyParams::k_default_crime;
  const double before = declining.regions()[0].unemployment;
  declining.apply_gdp_day();
  GSG_EXPECT(declining.regions()[0].gdp < 1000.0);
  GSG_EXPECT(declining.regions()[0].gdp_drop > 0.0);
  GSG_EXPECT(nearly_equal(declining.regions()[0].unemployment, before));
}

GSG_TEST(shortage_cuts_output_and_raises_unemployment) {
  auto stocked = make_one_region(0.0, 0.05);
  auto scarce = make_one_region(0.0, 0.05);
  stocked.regions()[0].production = 10.0;
  scarce.regions()[0].production = 10.0;
  stocked.regions()[0].food = 1000.0;
  stocked.regions()[0].energy = 1000.0;
  stocked.regions()[0].materials = 1000.0;
  scarce.regions()[0].food = 50.0;
  scarce.regions()[0].energy = 100.0;
  scarce.regions()[0].materials = 100.0;

  stocked.apply_resources_day();
  scarce.apply_resources_day();
  GSG_EXPECT(nearly_equal(stocked.regions()[0].food, 1000.0));
  GSG_EXPECT(scarce.regions()[0].food < 50.0);

  auto calm = make_one_region(0.0, 0.05);
  auto empty = make_one_region(0.0, 0.05);
  empty.regions()[0].food = 0.0;
  empty.regions()[0].energy = 0.0;
  empty.regions()[0].materials = 0.0;
  calm.apply_unemployment_day();
  empty.apply_unemployment_day();
  GSG_EXPECT(nearly_equal(calm.regions()[0].unemployment, 0.05));
  GSG_EXPECT(nearly_equal(empty.regions()[0].unemployment,
                          0.05 + gsg::EconomyParams::k_unemployment_adjust_step));
}

GSG_TEST(war_and_rebellion_raise_unemployment_without_a_new_rebellion_rule) {
  gsg::CountryState alpha;
  alpha.id = "aaa";
  alpha.name = "Alpha";
  alpha.iso2 = "AA";
  alpha.capital_region = "aaa_cap";
  gsg::CountryState beta;
  beta.id = "bbb";
  beta.name = "Beta";
  beta.iso2 = "BB";
  beta.capital_region = "bbb_cap";
  gsg::RegionState a;
  a.id = "aaa_cap";
  a.country = "aaa";
  a.name = "A";
  a.unemployment = 0.05;
  gsg::RegionState b = a;
  b.id = "bbb_cap";
  b.country = "bbb";
  b.name = "B";

  gsg::WorldState peace;
  peace.set_countries({alpha, beta});
  peace.set_regions({a, b});
  gsg::WorldState wartime;
  wartime.set_countries({alpha, beta});
  wartime.set_regions({a, b});
  GSG_EXPECT(wartime.set_war("aaa", "bbb", true));
  peace.apply_unemployment_day();
  wartime.apply_unemployment_day();
  GSG_EXPECT(nearly_equal(peace.regions()[0].unemployment, 0.05));
  GSG_EXPECT(nearly_equal(wartime.regions()[0].unemployment,
                          0.05 + gsg::EconomyParams::k_unemployment_adjust_step));

  auto calm = make_one_region(0.0, 0.05);
  auto rebel = make_one_region(0.0, 0.05);
  rebel.regions()[0].rebelling = true;
  gsg::RegionState sibling = rebel.regions()[0];
  sibling.id = "sibling";
  sibling.name = "Sib";
  sibling.rebelling = false;
  sibling.unemployment = 0.05;
  rebel.regions().push_back(sibling);
  calm.apply_unemployment_day();
  rebel.apply_unemployment_day();
  GSG_EXPECT(nearly_equal(calm.regions()[0].unemployment, 0.05));
  GSG_EXPECT(nearly_equal(rebel.regions()[0].unemployment,
                          0.05 + gsg::EconomyParams::k_unemployment_adjust_step));
  GSG_EXPECT(nearly_equal(rebel.regions()[1].unemployment,
                          0.05 + gsg::EconomyParams::k_unemployment_adjust_step));

  auto not_yet = make_one_region(0.0, 1.0);
  not_yet.apply_unemployment_day();
  not_yet.apply_rebellion_day();
  GSG_EXPECT(not_yet.regions()[0].unrest > 0.0);
  GSG_EXPECT(!not_yet.regions()[0].rebelling);

  auto timed = make_one_region(0.80, 0.05);
  timed.regions()[0].high_unrest_days = 29;
  timed.apply_unemployment_day();
  GSG_EXPECT(timed.regions()[0].unrest >= gsg::EconomyParams::k_rebellion_unrest_threshold);
  timed.apply_rebellion_day();
  GSG_EXPECT(timed.regions()[0].rebelling);
  GSG_EXPECT(timed.regions()[0].high_unrest_days == 30);
}

GSG_TEST(education_investment_and_spending_lower_unemployment) {
  auto baseline = make_one_region(0.0, 0.05);
  auto educated = make_one_region(0.0, 0.05);
  auto invested = make_one_region(0.0, 0.05);
  auto spending = make_one_region(0.0, 0.05);
  educated.regions()[0].education = 1.0;
  invested.countries()[0].infrastructure_investment = 1.0;
  spending.countries()[0].spending_level = 1.0;
  baseline.apply_unemployment_day();
  educated.apply_unemployment_day();
  invested.apply_unemployment_day();
  spending.apply_unemployment_day();
  GSG_EXPECT(nearly_equal(baseline.regions()[0].unemployment, 0.05));
  GSG_EXPECT(nearly_equal(educated.regions()[0].unemployment,
                          0.05 - gsg::EconomyParams::k_unemployment_adjust_step));
  GSG_EXPECT(nearly_equal(invested.regions()[0].unemployment,
                          0.05 - gsg::EconomyParams::k_unemployment_adjust_step));
  GSG_EXPECT(nearly_equal(spending.regions()[0].unemployment,
                          0.05 - gsg::EconomyParams::k_unemployment_adjust_step));
  GSG_EXPECT(educated.regions()[0].unemployment >= 0.0);
}

GSG_TEST(higher_unemployment_lowers_approval) {
  auto calm = make_one_region(0.0, gsg::EconomyParams::k_default_unemployment);
  auto jobless = make_one_region(0.0, 0.25);
  calm.countries()[0].approval = 0.5;
  jobless.countries()[0].approval = 0.5;
  calm.apply_approval_day();
  jobless.apply_approval_day();
  GSG_EXPECT(nearly_equal(calm.countries()[0].approval, 0.5));
  GSG_EXPECT(jobless.countries()[0].approval < calm.countries()[0].approval);
  GSG_EXPECT(nearly_equal(jobless.countries()[0].approval,
                          0.5 - gsg::EconomyParams::k_approval_adjust_step));
}

GSG_TEST(unemployment_gdp_drop_is_not_saved) {
  auto world = make_one_region(0.0, 0.22);
  world.regions()[0].gdp_drop = 0.4;
  gsg::Simulation original;
  original.world() = world;
  const auto text = gsg::serialize_simulation(original);
  GSG_EXPECT(text.find("version=41") != std::string::npos);
  gsg::Simulation restored;
  gsg::deserialize_simulation(restored, text);
  GSG_EXPECT(nearly_equal(restored.world().regions()[0].unemployment, 0.22));
  GSG_EXPECT(nearly_equal(restored.world().regions()[0].gdp_drop, 0.0));
}
