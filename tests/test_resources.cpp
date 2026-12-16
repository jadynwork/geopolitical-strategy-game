#include "gsg/data/loader.hpp"
#include "gsg/data/types.hpp"
#include "gsg/sim/save.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/sim/world_state.hpp"
#include "test_harness.hpp"

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;

namespace {

[[nodiscard]] bool nearly_equal(double a, double b, double eps = 1e-12) {
  return std::fabs(a - b) < eps;
}

gsg::WorldState make_resource_region(double production, double population, double food,
                                     double energy, double materials, double unrest = 0.0) {
  gsg::WorldState world;
  gsg::CountryState country;
  country.id = "aaa";
  country.name = "Alpha";
  country.iso2 = "AA";
  country.capital_region = "aaa_cap";
  country.treasury = 100.0;

  gsg::RegionState region;
  region.id = "aaa_cap";
  region.country = "aaa";
  region.name = "Cap";
  region.unrest = unrest;
  region.baseline_unrest = unrest;
  region.production = production;
  region.population = population;
  region.food = food;
  region.energy = energy;
  region.materials = materials;

  world.set_countries({country});
  world.set_regions({region});
  return world;
}

} // namespace

GSG_TEST(resources_default_to_100) {
  if (const char* env = std::getenv("GSG_DATA_ROOT")) {
    const fs::path root = fs::path(env) / "world" / "example";
    const auto result = gsg::data::load_world((root / "countries.gsd").string(),
                                              (root / "regions.gsd").string());
    GSG_EXPECT(result.ok());
    const auto world = gsg::WorldState::from_world_data(*result.world);
    for (const auto& r : world.regions()) {
      GSG_EXPECT(nearly_equal(r.food, gsg::EconomyParams::k_default_resource_stock));
      GSG_EXPECT(nearly_equal(r.energy, gsg::EconomyParams::k_default_resource_stock));
      GSG_EXPECT(nearly_equal(r.materials, gsg::EconomyParams::k_default_resource_stock));
    }
  }
}

GSG_TEST(resources_production_adds_to_stocks) {
  // production=10 → +1 each; population=0 → no consumption.
  auto world = make_resource_region(10.0, 0.0, 100.0, 100.0, 100.0);
  world.apply_resources_day();
  GSG_EXPECT(nearly_equal(world.regions()[0].food, 101.0));
  GSG_EXPECT(nearly_equal(world.regions()[0].energy, 101.0));
  GSG_EXPECT(nearly_equal(world.regions()[0].materials, 101.0));
}

GSG_TEST(resources_population_consumes_stocks) {
  // production=0 → no add; population=2_000_000 → -2 each.
  auto world = make_resource_region(0.0, 2000000.0, 50.0, 50.0, 50.0);
  world.apply_resources_day();
  GSG_EXPECT(nearly_equal(world.regions()[0].food, 48.0));
  GSG_EXPECT(nearly_equal(world.regions()[0].energy, 48.0));
  GSG_EXPECT(nearly_equal(world.regions()[0].materials, 48.0));
}

GSG_TEST(resources_stocks_never_below_zero) {
  auto world = make_resource_region(0.0, 5000000.0, 1.0, 0.5, 2.0);
  world.apply_resources_day();
  GSG_EXPECT(nearly_equal(world.regions()[0].food, 0.0));
  GSG_EXPECT(nearly_equal(world.regions()[0].energy, 0.0));
  GSG_EXPECT(nearly_equal(world.regions()[0].materials, 0.0));
}

GSG_TEST(resources_empty_stock_raises_unrest_once) {
  // One empty stock → +0.002 once.
  auto one = make_resource_region(0.0, 0.0, 0.0, 10.0, 10.0, 0.10);
  one.apply_resources_day();
  GSG_EXPECT(nearly_equal(one.regions()[0].unrest, 0.102));

  // All three empty → still only +0.002 once.
  auto all = make_resource_region(0.0, 0.0, 0.0, 0.0, 0.0, 0.10);
  all.apply_resources_day();
  GSG_EXPECT(nearly_equal(all.regions()[0].unrest, 0.102));

  // No empty stocks → unrest unchanged.
  auto full = make_resource_region(0.0, 0.0, 1.0, 1.0, 1.0, 0.10);
  full.apply_resources_day();
  GSG_EXPECT(nearly_equal(full.regions()[0].unrest, 0.10));
}

GSG_TEST(resources_optional_gsd_fields) {
  const fs::path tmp = fs::temp_directory_path() / "gsg_resources_test";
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
food = 12
energy = 34
materials = 56
)";
  }
  const auto result = gsg::data::load_world((tmp / "countries.gsd").string(),
                                            (tmp / "regions.gsd").string());
  GSG_EXPECT(result.ok());
  GSG_EXPECT(result.world->regions[0].food.has_value());
  GSG_EXPECT(*result.world->regions[0].food == 12.0);
  GSG_EXPECT(*result.world->regions[0].energy == 34.0);
  GSG_EXPECT(*result.world->regions[0].materials == 56.0);

  const auto world = gsg::WorldState::from_world_data(*result.world);
  GSG_EXPECT(nearly_equal(world.regions()[0].food, 12.0));
  GSG_EXPECT(nearly_equal(world.regions()[0].energy, 34.0));
  GSG_EXPECT(nearly_equal(world.regions()[0].materials, 56.0));

  std::error_code ec;
  fs::remove_all(tmp, ec);
}

GSG_TEST(resources_older_save_loads_with_default_stocks) {
  // Minimal v14 save (no food/energy/materials fields).
  const std::string v14 = R"(GSGSAVE
version=14
start_year=2000
start_month=1
start_day=1
current_year=2000
current_month=1
current_day=1
day_index=0
paused=0
speed=1
rng_state=1
country_count=1
country0_id=aaa
country0_name=Alpha
country0_iso2=AA
country0_capital_region=aaa_cap
country0_treasury=0x1.9p+6
country0_debt=0x0p+0
country0_debt_repayment=0x0p+0
country0_spending_level=0x1p-1
country0_tax_rate=0x1p-1
country0_military_spending=0x1p-2
country0_army_strength=0x1.4p+3
country0_infrastructure_investment=0x0p+0
region_count=1
region0_id=aaa_cap
region0_country=aaa
region0_name=Cap
region0_unrest=0x1.999999999999ap-4
region0_baseline_unrest=0x1.999999999999ap-4
region0_production=0x1.4p+3
region0_high_unrest_days=0
region0_rebelling=0
region0_population=0x1.e848p+19
region0_infrastructure=0x1p-1
region0_unemployment=0x1.999999999999ap-5
)";

  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, v14);
  GSG_EXPECT(nearly_equal(restored.world().regions()[0].food, 100.0));
  GSG_EXPECT(nearly_equal(restored.world().regions()[0].energy, 100.0));
  GSG_EXPECT(nearly_equal(restored.world().regions()[0].materials, 100.0));

  const auto text = gsg::serialize_simulation(restored);
  GSG_EXPECT(text.find("version=23") != std::string::npos);
  GSG_EXPECT(text.find("food") != std::string::npos);
  GSG_EXPECT(text.find("energy") != std::string::npos);
  GSG_EXPECT(text.find("materials") != std::string::npos);
}

GSG_TEST(resources_save_load_preserves_stocks) {
  gsg::Simulation original{};
  auto world = make_resource_region(10.0, 1000000.0, 11.0, 22.0, 33.0);
  original.world() = world;

  const auto text = gsg::serialize_simulation(original);
  GSG_EXPECT(text.find("version=23") != std::string::npos);

  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, text);
  GSG_EXPECT(restored == original);
  GSG_EXPECT(nearly_equal(restored.world().regions()[0].food, 11.0));
  GSG_EXPECT(nearly_equal(restored.world().regions()[0].energy, 22.0));
  GSG_EXPECT(nearly_equal(restored.world().regions()[0].materials, 33.0));
}
