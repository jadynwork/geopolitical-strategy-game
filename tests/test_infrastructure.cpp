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

gsg::WorldState make_one_region(double unrest, double infrastructure) {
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
  region.infrastructure = infrastructure;

  world.set_countries({country});
  world.set_regions({region});
  return world;
}

} // namespace

GSG_TEST(infrastructure_defaults_to_half) {
  const auto data = load_example_world();
  const auto world = gsg::WorldState::from_world_data(data);
  GSG_EXPECT(!world.regions().empty());
  for (const auto& r : world.regions()) {
    GSG_EXPECT(r.infrastructure == gsg::EconomyParams::k_default_infrastructure);
  }
}

GSG_TEST(infrastructure_optional_gsd_field) {
  const fs::path tmp = fs::temp_directory_path() / "gsg_infra_test";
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
infrastructure = 0.75
)";
  }
  const auto result = gsg::data::load_world((tmp / "countries.gsd").string(),
                                            (tmp / "regions.gsd").string());
  GSG_EXPECT(result.ok());
  GSG_EXPECT(result.world->regions[0].infrastructure.has_value());
  GSG_EXPECT(*result.world->regions[0].infrastructure == 0.75);

  const auto world = gsg::WorldState::from_world_data(*result.world);
  GSG_EXPECT(nearly_equal(world.regions()[0].infrastructure, 0.75));

  std::error_code ec;
  fs::remove_all(tmp, ec);
}

GSG_TEST(infrastructure_multiplies_production_for_income) {
  auto low = make_one_region(0.0, 0.0);   // multiplier 0.5
  auto mid = make_one_region(0.0, 0.5);   // multiplier 1.0 (prior behavior)
  auto high = make_one_region(0.0, 1.0);  // multiplier 1.5

  low.apply_economy_day();
  mid.apply_economy_day();
  high.apply_economy_day();

  // income only differs by infrastructure; mid matches pre-infrastructure income.
  // production 10, unrest 0 → base mid = 10; low = 5; high = 15
  GSG_EXPECT(low.countries()[0].treasury < mid.countries()[0].treasury);
  GSG_EXPECT(high.countries()[0].treasury > mid.countries()[0].treasury);

  // mid: income 10, costs 2+1.5+1+army_upkeep1 = 5.5 → treasury 104.5
  GSG_EXPECT(nearly_equal(mid.countries()[0].treasury, 104.5));
  GSG_EXPECT(nearly_equal(low.countries()[0].treasury, 99.5));
  GSG_EXPECT(nearly_equal(high.countries()[0].treasury, 109.5));
}

GSG_TEST(infrastructure_clamped_from_world_data) {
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
  r.infrastructure = 1.5; // out of range; sim clamps on import
  data.regions.push_back(r);

  const auto world = gsg::WorldState::from_world_data(data);
  GSG_EXPECT(nearly_equal(world.regions()[0].infrastructure, 1.0));
}

GSG_TEST(infrastructure_same_seed_matches) {
  const auto data = load_example_world();
  gsg::SimulationConfig cfg{};
  cfg.rng_seed = 0x1AF01ULL;

  gsg::Simulation a{cfg};
  gsg::Simulation b{cfg};
  a.load_world_data(data);
  b.load_world_data(data);
  a.world().regions()[0].infrastructure = 0.9;
  b.world().regions()[0].infrastructure = 0.9;

  for (int i = 0; i < 20; ++i) {
    a.tick_one_day();
    b.tick_one_day();
  }
  GSG_EXPECT(a == b);
}

GSG_TEST(infrastructure_decays_without_investment) {
  auto world = make_one_region(0.0, 0.5);
  GSG_EXPECT(nearly_equal(world.countries()[0].infrastructure_investment, 0.0));
  constexpr int k_days = 10;
  for (int i = 0; i < k_days; ++i) {
    world.apply_economy_day();
  }
  GSG_EXPECT(nearly_equal(
      world.regions()[0].infrastructure,
      0.5 - k_days * gsg::EconomyParams::k_placeholder_infra_decay));
}

GSG_TEST(infrastructure_investment_offsets_decay) {
  auto decaying = make_one_region(0.0, 0.5);
  auto investing = make_one_region(0.0, 0.5);
  // gain * I offsets decay, so infrastructure stays at the start value.
  const double offset = gsg::EconomyParams::k_placeholder_infra_decay /
                        gsg::EconomyParams::k_placeholder_infra_invest_gain;
  GSG_EXPECT(investing.set_infrastructure_investment("testland", offset));
  constexpr int k_days = 10;
  for (int i = 0; i < k_days; ++i) {
    decaying.apply_economy_day();
    investing.apply_economy_day();
  }
  GSG_EXPECT(nearly_equal(
      decaying.regions()[0].infrastructure,
      0.5 - k_days * gsg::EconomyParams::k_placeholder_infra_decay));
  GSG_EXPECT(nearly_equal(investing.regions()[0].infrastructure, 0.5));
}

GSG_TEST(infrastructure_save_load_preserves_value) {
  const auto data = load_example_world();
  gsg::Simulation original{};
  original.load_world_data(data);
  original.world().regions()[0].infrastructure = 0.35;

  const auto text = gsg::serialize_simulation(original);
  GSG_EXPECT(text.find("version=45") != std::string::npos);
  GSG_EXPECT(text.find("infrastructure") != std::string::npos);

  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, text);
  GSG_EXPECT(restored == original);
  GSG_EXPECT(nearly_equal(restored.world().regions()[0].infrastructure, 0.35));
  GSG_EXPECT(restored.world().regions()[1].infrastructure ==
             gsg::EconomyParams::k_default_infrastructure);
}
