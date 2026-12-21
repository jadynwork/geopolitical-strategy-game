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
  a.crime = 0.3;

  gsg::RegionState b;
  b.id = "test_b";
  b.country = "testland";
  b.name = "B";
  b.unrest = 0.0;
  b.baseline_unrest = 0.0;
  b.production = 10.0;
  b.infrastructure = 0.5;
  b.crime = 0.3;

  world.set_countries({country});
  world.set_regions({a, b});
  return world;
}

} // namespace

GSG_TEST(police_defaults_to_zero) {
  const auto data = load_example_world();
  const auto world = gsg::WorldState::from_world_data(data);
  for (const auto& c : world.countries()) {
    GSG_EXPECT(c.policing_spending == gsg::EconomyParams::k_default_policing_spending);
  }
}

GSG_TEST(police_cli_setter_clamps_level) {
  auto world = make_two_region_country();
  GSG_EXPECT(world.set_policing_spending("testland", 0.4));
  GSG_EXPECT(nearly_equal(world.countries()[0].policing_spending, 0.4));
  GSG_EXPECT(world.set_policing_spending("testland", 1.5));
  GSG_EXPECT(nearly_equal(world.countries()[0].policing_spending, 1.0));
  GSG_EXPECT(world.set_policing_spending("testland", -0.2));
  GSG_EXPECT(nearly_equal(world.countries()[0].policing_spending, 0.0));
  GSG_EXPECT(!world.set_policing_spending("missing", 0.5));
}

GSG_TEST(police_daily_cost_and_crime_reduction) {
  auto none = make_two_region_country();
  auto full = make_two_region_country();
  GSG_EXPECT(full.set_policing_spending("testland", 1.0));

  none.apply_economy_day();
  full.apply_economy_day();

  // policing_cost = 3 * 1 * 2 = 6; same income otherwise.
  GSG_EXPECT(full.countries()[0].treasury < none.countries()[0].treasury);
  GSG_EXPECT(nearly_equal(none.countries()[0].treasury - full.countries()[0].treasury, 6.0));

  // reduction = 0.002 * 1 = 0.002 per owned region (crime day drift not run here)
  GSG_EXPECT(nearly_equal(full.regions()[0].crime, 0.298));
  GSG_EXPECT(nearly_equal(full.regions()[1].crime, 0.298));
  GSG_EXPECT(nearly_equal(none.regions()[0].crime, 0.3));
}

GSG_TEST(police_lowers_owned_region_unrest) {
  auto world = make_two_region_country();
  world.regions()[0].unrest = 0.50;
  world.regions()[1].unrest = 0.40;
  GSG_EXPECT(world.set_policing_spending("testland", 1.0));
  world.apply_economy_day();
  // Default tax/spend leave tax_pressure and spend_relief at 0; St default 0.
  GSG_EXPECT(nearly_equal(world.regions()[0].unrest,
                          0.50 - gsg::EconomyParams::k_placeholder_policing_unrest_reduction));
  GSG_EXPECT(nearly_equal(world.regions()[1].unrest,
                          0.40 - gsg::EconomyParams::k_placeholder_policing_unrest_reduction));
}

GSG_TEST(police_zero_does_not_reduce_unrest) {
  auto world = make_two_region_country();
  world.regions()[0].unrest = 0.50;
  world.regions()[1].unrest = 0.40;
  GSG_EXPECT(nearly_equal(world.countries()[0].policing_spending, 0.0));
  world.apply_economy_day();
  GSG_EXPECT(nearly_equal(world.regions()[0].unrest, 0.50));
  GSG_EXPECT(nearly_equal(world.regions()[1].unrest, 0.40));
}

GSG_TEST(police_can_end_rebellion_via_existing_unrest_threshold) {
  // Existing end path: unrest < 0.40 clears rebelling. No second end rule.
  auto world = make_two_region_country();
  world.regions()[0].unrest = 0.401;
  world.regions()[0].rebelling = true;
  world.regions()[1].unrest = 0.20;
  world.regions()[1].rebelling = false;
  GSG_EXPECT(world.set_policing_spending("testland", 1.0));
  world.apply_economy_day();
  GSG_EXPECT(nearly_equal(world.regions()[0].unrest,
                          0.401 - gsg::EconomyParams::k_placeholder_policing_unrest_reduction));
  GSG_EXPECT(world.regions()[0].unrest < gsg::EconomyParams::k_rebellion_end_unrest);
  world.apply_rebellion_day();
  GSG_EXPECT(!world.regions()[0].rebelling);
}

GSG_TEST(police_crime_clamped_at_zero) {
  auto world = make_two_region_country();
  world.regions()[0].crime = 0.001;
  world.regions()[1].crime = 0.0;
  GSG_EXPECT(world.set_policing_spending("testland", 1.0));
  world.apply_economy_day();
  GSG_EXPECT(nearly_equal(world.regions()[0].crime, 0.0));
  GSG_EXPECT(nearly_equal(world.regions()[1].crime, 0.0));
}

GSG_TEST(police_unpaid_cost_raises_debt) {
  auto with_police = make_two_region_country();
  auto without = make_two_region_country();
  with_police.countries()[0].treasury = 0.0;
  without.countries()[0].treasury = 0.0;
  with_police.regions()[0].production = 0.0;
  with_police.regions()[1].production = 0.0;
  without.regions()[0].production = 0.0;
  without.regions()[1].production = 0.0;
  GSG_EXPECT(with_police.set_policing_spending("testland", 1.0));
  with_police.apply_economy_day();
  without.apply_economy_day();
  GSG_EXPECT(nearly_equal(with_police.countries()[0].treasury, 0.0));
  const double expected_extra =
      6.0 * (1.0 + (gsg::EconomyParams::k_default_interest_rate / gsg::EconomyParams::k_interest_rate_days_per_year));
  GSG_EXPECT(nearly_equal(
      with_police.countries()[0].debt - without.countries()[0].debt, expected_extra));
}

GSG_TEST(police_same_seed_and_decisions_match) {
  const auto data = load_example_world();
  gsg::SimulationConfig cfg{};
  cfg.rng_seed = 0x1A7E01ULL;

  gsg::Simulation a{cfg};
  gsg::Simulation b{cfg};
  a.load_world_data(data);
  b.load_world_data(data);
  GSG_EXPECT(a.world().set_policing_spending("usa", 0.7));
  GSG_EXPECT(b.world().set_policing_spending("usa", 0.7));

  for (int i = 0; i < 18; ++i) {
    a.tick_one_day();
    b.tick_one_day();
  }
  GSG_EXPECT(a == b);
  GSG_EXPECT(a.world().find_country("usa")->policing_spending == 0.7);
  GSG_EXPECT(a.world().find_country("can")->policing_spending ==
             gsg::EconomyParams::k_default_policing_spending);
}

GSG_TEST(police_save_load_preserves_level) {
  const auto data = load_example_world();
  gsg::Simulation original{};
  original.load_world_data(data);
  GSG_EXPECT(original.world().set_policing_spending("gbr", 0.55));

  const auto text = gsg::serialize_simulation(original);
  GSG_EXPECT(text.find("version=52") != std::string::npos);
  GSG_EXPECT(text.find("policing_spending") != std::string::npos);

  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, text);
  GSG_EXPECT(restored == original);
  GSG_EXPECT(restored.world().find_country("gbr")->policing_spending == 0.55);
  GSG_EXPECT(restored.world().find_country("usa")->policing_spending ==
             gsg::EconomyParams::k_default_policing_spending);
}

GSG_TEST(police_older_save_loads_with_default) {
  // Handwritten v26 save has anti_corruption_spending but no policing_spending.
  const std::string v26 = R"(GSGSAVE
version=26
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
country0_healthcare_investment=0x0p+0
country0_anti_corruption_spending=0x0p+0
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
  gsg::deserialize_simulation(sim, v26);
  GSG_EXPECT(nearly_equal(sim.world().countries()[0].policing_spending,
                          gsg::EconomyParams::k_default_policing_spending));
}
