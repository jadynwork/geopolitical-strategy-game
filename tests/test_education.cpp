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

gsg::WorldState make_edu_world(double education, double spending, double infrastructure,
                               double unrest = 0.0) {
  gsg::WorldState world;
  gsg::CountryState country;
  country.id = "aaa";
  country.name = "Alpha";
  country.iso2 = "AA";
  country.capital_region = "aaa_cap";
  country.treasury = 100.0;
  country.spending_level = spending;

  gsg::RegionState region;
  region.id = "aaa_cap";
  region.country = "aaa";
  region.name = "Cap";
  region.unrest = unrest;
  region.baseline_unrest = unrest;
  region.infrastructure = infrastructure;
  region.education = education;

  world.set_countries({country});
  world.set_regions({region});
  return world;
}

} // namespace

GSG_TEST(education_defaults_to_0_4) {
  if (const char* env = std::getenv("GSG_DATA_ROOT")) {
    const fs::path root = fs::path(env) / "world" / "example";
    const auto result = gsg::data::load_world((root / "countries.gsd").string(),
                                              (root / "regions.gsd").string());
    GSG_EXPECT(result.ok());
    const auto world = gsg::WorldState::from_world_data(*result.world);
    for (const auto& r : world.regions()) {
      GSG_EXPECT(nearly_equal(r.education, gsg::EconomyParams::k_default_education));
    }
  }
}

GSG_TEST(education_daily_change_matches_formula) {
  // S=0.5, infra=0.5 → decay 0.00005 + gain 0.0004*0.5*1.0 = 0.0002 → net +0.00015
  auto world = make_edu_world(0.4, 0.5, 0.5, 0.0);
  world.apply_education_day();
  GSG_EXPECT(nearly_equal(world.regions()[0].education, 0.40015));
  GSG_EXPECT(nearly_equal(world.regions()[0].unrest, 0.0)); // above 0.3 threshold
}

GSG_TEST(education_clamped_at_one) {
  auto world = make_edu_world(0.9999, 1.0, 1.0, 0.0);
  // gain = 0.0004 * 1 * (0.5+1) = 0.0006 → would exceed 1
  world.apply_education_day();
  GSG_EXPECT(nearly_equal(world.regions()[0].education, 1.0));
}

GSG_TEST(education_low_raises_unrest) {
  auto world = make_edu_world(0.25, 0.0, 0.5, 0.10);
  // S=0 → decay only; education 0.24995 < 0.3 → unrest += 0.001
  world.apply_education_day();
  GSG_EXPECT(nearly_equal(world.regions()[0].education,
                          0.25 - gsg::EconomyParams::k_education_decay));
  GSG_EXPECT(nearly_equal(world.regions()[0].unrest, 0.101));
}

GSG_TEST(education_decays_when_unfunded) {
  auto world = make_edu_world(0.4, 0.0, 0.5, 0.0);
  constexpr int k_days = 10;
  for (int i = 0; i < k_days; ++i) {
    world.apply_education_day();
  }
  GSG_EXPECT(nearly_equal(
      world.regions()[0].education,
      0.4 - k_days * gsg::EconomyParams::k_education_decay));
}

GSG_TEST(education_spending_offsets_decay) {
  // S=0.125, infra=0.5 → gain = 0.0004*0.125*1.0 = 0.00005 exactly offsets decay
  auto world = make_edu_world(0.4, 0.125, 0.5, 0.0);
  constexpr int k_days = 10;
  for (int i = 0; i < k_days; ++i) {
    world.apply_education_day();
  }
  GSG_EXPECT(nearly_equal(world.regions()[0].education, 0.4));
}

GSG_TEST(education_optional_gsd_field) {
  const fs::path tmp = fs::temp_directory_path() / "gsg_education_test";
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
education = 0.65
)";
  }
  const auto result = gsg::data::load_world((tmp / "countries.gsd").string(),
                                            (tmp / "regions.gsd").string());
  GSG_EXPECT(result.ok());
  GSG_EXPECT(result.world->regions[0].education.has_value());
  GSG_EXPECT(*result.world->regions[0].education == 0.65);

  const auto world = gsg::WorldState::from_world_data(*result.world);
  GSG_EXPECT(nearly_equal(world.regions()[0].education, 0.65));

  std::error_code ec;
  fs::remove_all(tmp, ec);
}

GSG_TEST(education_older_save_loads_with_default) {
  const std::string v15 = R"(GSGSAVE
version=15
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
)";

  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, v15);
  GSG_EXPECT(nearly_equal(restored.world().regions()[0].education, 0.4));

  const auto text = gsg::serialize_simulation(restored);
  GSG_EXPECT(text.find("version=34") != std::string::npos);
  GSG_EXPECT(text.find("education") != std::string::npos);
}

GSG_TEST(education_save_load_preserves_value) {
  gsg::Simulation original{};
  auto world = make_edu_world(0.55, 0.5, 0.5);
  original.world() = world;

  const auto text = gsg::serialize_simulation(original);
  GSG_EXPECT(text.find("version=34") != std::string::npos);

  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, text);
  GSG_EXPECT(restored == original);
  GSG_EXPECT(nearly_equal(restored.world().regions()[0].education, 0.55));
}
