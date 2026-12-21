#include "gsg/data/loader.hpp"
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

gsg::WorldState make_crime_world(double crime, double unemployment, double unrest = 0.0) {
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
  region.unemployment = unemployment;
  region.crime = crime;
  region.education = 0.5;
  region.healthcare = 0.5;

  world.set_countries({country});
  world.set_regions({region});
  return world;
}

} // namespace

GSG_TEST(crime_defaults_to_0_3) {
  if (const char* env = std::getenv("GSG_DATA_ROOT")) {
    const fs::path root = fs::path(env) / "world" / "example";
    const auto result = gsg::data::load_world((root / "countries.gsd").string(),
                                              (root / "regions.gsd").string());
    GSG_EXPECT(result.ok());
    const auto world = gsg::WorldState::from_world_data(*result.world);
    for (const auto& r : world.regions()) {
      GSG_EXPECT(nearly_equal(r.crime, gsg::EconomyParams::k_default_crime));
    }
  }
}

GSG_TEST(crime_moves_toward_target_by_at_most_step) {
  // unemployment=0.2 → target = 0.2 + 0.5*0.2 = 0.3; already there → unchanged
  auto at_target = make_crime_world(0.3, 0.2);
  at_target.apply_crime_day();
  GSG_EXPECT(nearly_equal(at_target.regions()[0].crime, 0.3));
  GSG_EXPECT(nearly_equal(at_target.regions()[0].unemployment, 0.2));

  // unemployment=0.6 → target = 0.2 + 0.3 = 0.5; start 0.3 → +0.0003 → 0.3003
  auto up = make_crime_world(0.3, 0.6);
  up.apply_crime_day();
  GSG_EXPECT(nearly_equal(up.regions()[0].crime, 0.3003));
  GSG_EXPECT(nearly_equal(up.regions()[0].unemployment, 0.6));

  // unemployment=0 → target = 0.2; start 0.3 → -0.0003 → 0.2997
  auto down = make_crime_world(0.3, 0.0);
  down.apply_crime_day();
  GSG_EXPECT(nearly_equal(down.regions()[0].crime, 0.2997));
}

GSG_TEST(crime_clamped_to_unit_interval) {
  // Near target: unemployment=0.2 → target 0.3; start 0.3002 → exact 0.3
  auto near = make_crime_world(0.3002, 0.2);
  near.apply_crime_day();
  GSG_EXPECT(nearly_equal(near.regions()[0].crime, 0.3));

  // From 1.0 toward 0.3 → 0.9997
  auto from_high = make_crime_world(1.0, 0.2);
  from_high.apply_crime_day();
  GSG_EXPECT(nearly_equal(from_high.countries()[0].treasury, 100.0)); // untouched
  GSG_EXPECT(nearly_equal(from_high.regions()[0].crime, 0.9997));
  GSG_EXPECT(from_high.regions()[0].crime <= 1.0);

  // From 0.0 toward 0.3 → 0.0003
  auto from_zero = make_crime_world(0.0, 0.2);
  from_zero.apply_crime_day();
  GSG_EXPECT(nearly_equal(from_zero.regions()[0].crime, 0.0003));
  GSG_EXPECT(from_zero.regions()[0].crime >= 0.0);
}

GSG_TEST(crime_high_raises_unrest) {
  // Keep crime above 0.6 after the daily move:
  // unemployment=0.2 → target 0.3; start 0.6001 → move to 0.5998 (< 0.6) — bad
  // start 0.601, unemployment=0.2 → target 0.3 → 0.6007 (> 0.6)
  auto world = make_crime_world(0.601, 0.2, 0.10);
  const double unemployment_before = world.regions()[0].unemployment;
  world.apply_crime_day();
  GSG_EXPECT(nearly_equal(world.regions()[0].crime, 0.6007));
  GSG_EXPECT(nearly_equal(world.regions()[0].unrest, 0.101));
  GSG_EXPECT(nearly_equal(world.regions()[0].unemployment, unemployment_before));
}

GSG_TEST(crime_optional_gsd_field) {
  const fs::path tmp = fs::temp_directory_path() / "gsg_crime_test";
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
crime = 0.48
)";
  }
  const auto result = gsg::data::load_world((tmp / "countries.gsd").string(),
                                            (tmp / "regions.gsd").string());
  GSG_EXPECT(result.ok());
  GSG_EXPECT(result.world->regions[0].crime.has_value());
  GSG_EXPECT(*result.world->regions[0].crime == 0.48);

  const auto world = gsg::WorldState::from_world_data(*result.world);
  GSG_EXPECT(nearly_equal(world.regions()[0].crime, 0.48));

  std::error_code ec;
  fs::remove_all(tmp, ec);
}

GSG_TEST(crime_older_save_loads_with_default) {
  const std::string v21 = R"(GSGSAVE
version=21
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
country0_corruption=0x1.3333333333333p-2
country0_approval=0x1p-1
country0_inflation=0x1.47ae147ae147bp-6
country0_interest_rate=0x1.47ae147ae147bp-5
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
region0_food=0x1.9p+6
region0_energy=0x1.9p+6
region0_materials=0x1.9p+6
region0_education=0x1.999999999999ap-2
region0_healthcare=0x1.999999999999ap-2
)";

  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, v21);
  GSG_EXPECT(nearly_equal(restored.world().regions()[0].crime, 0.3));

  const auto text = gsg::serialize_simulation(restored);
  GSG_EXPECT(text.find("version=50") != std::string::npos);
  GSG_EXPECT(text.find("crime") != std::string::npos);
}

GSG_TEST(crime_save_load_preserves_value) {
  gsg::Simulation original{};
  auto world = make_crime_world(0.44, 0.15);
  original.world() = world;

  const auto text = gsg::serialize_simulation(original);
  GSG_EXPECT(text.find("version=50") != std::string::npos);

  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, text);
  GSG_EXPECT(restored == original);
  GSG_EXPECT(nearly_equal(restored.world().regions()[0].crime, 0.44));
}
