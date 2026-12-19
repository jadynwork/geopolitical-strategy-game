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

gsg::WorldState make_corr_world(double corruption, double spending, double unrest = 0.0) {
  gsg::WorldState world;
  gsg::CountryState country;
  country.id = "aaa";
  country.name = "Alpha";
  country.iso2 = "AA";
  country.capital_region = "aaa_cap";
  country.treasury = 100.0;
  country.spending_level = spending;
  country.corruption = corruption;

  gsg::RegionState a;
  a.id = "aaa_cap";
  a.country = "aaa";
  a.name = "Cap";
  a.unrest = unrest;
  a.baseline_unrest = unrest;
  a.education = 0.5;
  a.healthcare = 0.5;

  gsg::RegionState b;
  b.id = "aaa_west";
  b.country = "aaa";
  b.name = "West";
  b.unrest = unrest;
  b.baseline_unrest = unrest;
  b.education = 0.5;
  b.healthcare = 0.5;

  world.set_countries({country});
  world.set_regions({a, b});
  return world;
}

} // namespace

GSG_TEST(corruption_defaults_to_0_3) {
  if (const char* env = std::getenv("GSG_DATA_ROOT")) {
    const fs::path root = fs::path(env) / "world" / "example";
    const auto result = gsg::data::load_world((root / "countries.gsd").string(),
                                              (root / "regions.gsd").string());
    GSG_EXPECT(result.ok());
    const auto world = gsg::WorldState::from_world_data(*result.world);
    for (const auto& c : world.countries()) {
      GSG_EXPECT(nearly_equal(c.corruption, gsg::EconomyParams::k_default_corruption));
    }
  }
}

GSG_TEST(corruption_decreases_when_spending_above_default) {
  // S=1.0 → delta = 0.0003 * 0.5 = 0.00015 decrease
  auto world = make_corr_world(0.3, 1.0, 0.0);
  world.apply_corruption_day();
  GSG_EXPECT(nearly_equal(world.countries()[0].corruption, 0.3 - 0.00015));
  GSG_EXPECT(nearly_equal(world.regions()[0].unrest, 0.0));
}

GSG_TEST(corruption_increases_when_spending_below_default) {
  // S=0.0 → delta = 0.0003 * 0.5 = 0.00015 increase
  auto world = make_corr_world(0.3, 0.0, 0.0);
  world.apply_corruption_day();
  GSG_EXPECT(nearly_equal(world.countries()[0].corruption, 0.3 + 0.00015));
  GSG_EXPECT(nearly_equal(world.regions()[0].unrest, 0.0));
}

GSG_TEST(corruption_clamped_to_unit_interval) {
  auto high = make_corr_world(0.9999, 0.0, 0.0);
  high.apply_corruption_day();
  GSG_EXPECT(nearly_equal(high.countries()[0].corruption, 1.0));

  auto low = make_corr_world(0.00005, 1.0, 0.0);
  low.apply_corruption_day();
  GSG_EXPECT(nearly_equal(low.countries()[0].corruption, 0.0));
}

GSG_TEST(corruption_high_raises_unrest_on_owned_regions) {
  auto world = make_corr_world(0.75, 0.5, 0.10);
  world.apply_corruption_day();
  // S=0.5 → corruption unchanged; 0.15 above 0.6 is past the 0.1 ramp →
  // unrest += 0.001 on both owned regions
  GSG_EXPECT(nearly_equal(world.countries()[0].corruption, 0.75));
  GSG_EXPECT(nearly_equal(world.regions()[0].unrest, 0.101));
  GSG_EXPECT(nearly_equal(world.regions()[1].unrest, 0.101));
}

GSG_TEST(corruption_just_over_the_line_adds_a_proportional_share) {
  // D-011: 0.61 is a tenth of the way up the ramp → a tenth of the push.
  auto world = make_corr_world(0.61, 0.5, 0.10);
  world.apply_corruption_day();
  const double push = gsg::EconomyParams::k_corruption_high_unrest * 0.01 /
                      gsg::EconomyParams::k_corruption_unrest_ramp;
  GSG_EXPECT(nearly_equal(world.regions()[0].unrest, 0.10 + push));
  GSG_EXPECT(nearly_equal(world.regions()[1].unrest, 0.10 + push));

  // At the line exactly: nothing.
  auto at_line = make_corr_world(0.60, 0.5, 0.10);
  at_line.apply_corruption_day();
  GSG_EXPECT(nearly_equal(at_line.regions()[0].unrest, 0.10));
}

GSG_TEST(corruption_optional_gsd_field) {
  const fs::path tmp = fs::temp_directory_path() / "gsg_corruption_test";
  fs::create_directories(tmp);
  {
    std::ofstream((tmp / "countries.gsd").string()) << R"(
[country]
id = aaa
name = Alpha
iso2 = AA
capital_region = aaa_cap
corruption = 0.45
)";
    std::ofstream((tmp / "regions.gsd").string()) << R"(
[region]
id = aaa_cap
country = aaa
name = Capital
unrest = 0.0
)";
  }
  const auto result = gsg::data::load_world((tmp / "countries.gsd").string(),
                                            (tmp / "regions.gsd").string());
  GSG_EXPECT(result.ok());
  GSG_EXPECT(result.world->countries[0].corruption.has_value());
  GSG_EXPECT(*result.world->countries[0].corruption == 0.45);

  const auto world = gsg::WorldState::from_world_data(*result.world);
  GSG_EXPECT(nearly_equal(world.countries()[0].corruption, 0.45));

  std::error_code ec;
  fs::remove_all(tmp, ec);
}

GSG_TEST(corruption_older_save_loads_with_default) {
  const std::string v17 = R"(GSGSAVE
version=17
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
region0_food=0x1.9p+6
region0_energy=0x1.9p+6
region0_materials=0x1.9p+6
region0_education=0x1.999999999999ap-2
region0_healthcare=0x1.999999999999ap-2
)";

  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, v17);
  GSG_EXPECT(nearly_equal(restored.world().countries()[0].corruption, 0.3));

  const auto text = gsg::serialize_simulation(restored);
  GSG_EXPECT(text.find("version=50") != std::string::npos);
  GSG_EXPECT(text.find("corruption") != std::string::npos);
}

GSG_TEST(corruption_save_load_preserves_value) {
  gsg::Simulation original{};
  auto world = make_corr_world(0.42, 0.5);
  original.world() = world;

  const auto text = gsg::serialize_simulation(original);
  GSG_EXPECT(text.find("version=50") != std::string::npos);

  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, text);
  GSG_EXPECT(restored == original);
  GSG_EXPECT(nearly_equal(restored.world().countries()[0].corruption, 0.42));
}
