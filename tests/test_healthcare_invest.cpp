#include "gsg/data/loader.hpp"
#include "gsg/sim/save.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/sim/world_state.hpp"
#include "test_harness.hpp"

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <string>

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

gsg::WorldState make_two_region_country() {
  gsg::WorldState world;
  gsg::CountryState country;
  country.id = "testland";
  country.name = "Testland";
  country.iso2 = "TL";
  country.capital_region = "test_a";
  country.treasury = 100.0;

  gsg::RegionState a;
  a.id = "test_a";
  a.country = "testland";
  a.name = "A";
  a.unrest = 0.0;
  a.baseline_unrest = 0.0;
  a.production = 10.0;
  a.infrastructure = 0.5;
  a.healthcare = 0.4;

  gsg::RegionState b;
  b.id = "test_b";
  b.country = "testland";
  b.name = "B";
  b.unrest = 0.0;
  b.baseline_unrest = 0.0;
  b.production = 10.0;
  b.infrastructure = 0.5;
  b.healthcare = 0.4;

  world.set_countries({country});
  world.set_regions({a, b});
  return world;
}

} // namespace

GSG_TEST(healthcare_invest_defaults_to_zero) {
  const auto data = load_example_world();
  const auto world = gsg::WorldState::from_world_data(data);
  for (const auto& c : world.countries()) {
    GSG_EXPECT(c.healthcare_investment ==
               gsg::EconomyParams::k_default_healthcare_investment);
  }
}

GSG_TEST(healthcare_invest_cli_setter_clamps_level) {
  auto world = make_two_region_country();
  GSG_EXPECT(world.set_healthcare_investment("testland", 0.4));
  GSG_EXPECT(nearly_equal(world.countries()[0].healthcare_investment, 0.4));
  GSG_EXPECT(world.set_healthcare_investment("testland", 1.5));
  GSG_EXPECT(nearly_equal(world.countries()[0].healthcare_investment, 1.0));
  GSG_EXPECT(world.set_healthcare_investment("testland", -0.2));
  GSG_EXPECT(nearly_equal(world.countries()[0].healthcare_investment, 0.0));
  GSG_EXPECT(!world.set_healthcare_investment("missing", 0.5));
}

GSG_TEST(healthcare_invest_daily_cost_and_healthcare_gain) {
  auto none = make_two_region_country();
  auto full = make_two_region_country();
  GSG_EXPECT(full.set_healthcare_investment("testland", 1.0));

  none.apply_economy_day();
  full.apply_economy_day();

  // healthcare_invest_cost = 3 * 1 * 2 = 6; same income otherwise.
  GSG_EXPECT(full.countries()[0].treasury < none.countries()[0].treasury);
  GSG_EXPECT(nearly_equal(none.countries()[0].treasury - full.countries()[0].treasury, 6.0));

  // gain = 0.002 * 1 = 0.002 per region (on top of spending-based healthcare day,
  // which is not run here)
  GSG_EXPECT(nearly_equal(full.regions()[0].healthcare, 0.402));
  GSG_EXPECT(nearly_equal(full.regions()[1].healthcare, 0.402));
  GSG_EXPECT(nearly_equal(none.regions()[0].healthcare, 0.4));
}

GSG_TEST(healthcare_invest_healthcare_clamped_at_one) {
  auto world = make_two_region_country();
  world.regions()[0].healthcare = 0.999;
  world.regions()[1].healthcare = 1.0;
  GSG_EXPECT(world.set_healthcare_investment("testland", 1.0));
  world.apply_economy_day();
  GSG_EXPECT(nearly_equal(world.regions()[0].healthcare, 1.0));
  GSG_EXPECT(nearly_equal(world.regions()[1].healthcare, 1.0));
}

GSG_TEST(healthcare_invest_same_seed_and_decisions_match) {
  const auto data = load_example_world();
  gsg::SimulationConfig cfg{};
  cfg.rng_seed = 0x1A7E01ULL;

  gsg::Simulation a{cfg};
  gsg::Simulation b{cfg};
  a.load_world_data(data);
  b.load_world_data(data);
  GSG_EXPECT(a.world().set_healthcare_investment("usa", 0.7));
  GSG_EXPECT(b.world().set_healthcare_investment("usa", 0.7));

  for (int i = 0; i < 18; ++i) {
    a.tick_one_day();
    b.tick_one_day();
  }
  GSG_EXPECT(a == b);
  GSG_EXPECT(a.world().find_country("usa")->healthcare_investment == 0.7);
  GSG_EXPECT(a.world().find_country("can")->healthcare_investment ==
             gsg::EconomyParams::k_default_healthcare_investment);
}

GSG_TEST(healthcare_invest_save_load_preserves_level) {
  const auto data = load_example_world();
  gsg::Simulation original{};
  original.load_world_data(data);
  GSG_EXPECT(original.world().set_healthcare_investment("gbr", 0.55));

  const auto text = gsg::serialize_simulation(original);
  GSG_EXPECT(text.find("version=32") != std::string::npos);
  GSG_EXPECT(text.find("healthcare_investment") != std::string::npos);

  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, text);
  GSG_EXPECT(restored == original);
  GSG_EXPECT(restored.world().find_country("gbr")->healthcare_investment == 0.55);
  GSG_EXPECT(restored.world().find_country("usa")->healthcare_investment ==
             gsg::EconomyParams::k_default_healthcare_investment);
}

GSG_TEST(healthcare_invest_older_save_loads_with_default) {
  // Handwritten v24 save has education_investment but no healthcare_investment.
  const std::string v24 = R"(GSGSAVE
version=24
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
country0_education_investment=0x0p+0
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
region0_crime=0x1.3333333333333p-2
region0_gdp=0x1.f4p+9
)";
  gsg::Simulation sim{};
  gsg::deserialize_simulation(sim, v24);
  GSG_EXPECT(nearly_equal(sim.world().countries()[0].healthcare_investment,
                          gsg::EconomyParams::k_default_healthcare_investment));
}
