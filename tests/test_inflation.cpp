#include "gsg/data/loader.hpp"
#include "gsg/sim/report.hpp"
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

gsg::WorldState make_inflation_world(double inflation, double spending, double debt,
                                     double unrest = 0.0) {
  gsg::WorldState world;
  gsg::CountryState country;
  country.id = "aaa";
  country.name = "Alpha";
  country.iso2 = "AA";
  country.capital_region = "aaa_cap";
  country.treasury = 100.0;
  country.spending_level = spending;
  country.debt = debt;
  country.inflation = inflation;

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

GSG_TEST(inflation_defaults_to_0_02) {
  if (const char* env = std::getenv("GSG_DATA_ROOT")) {
    const fs::path root = fs::path(env) / "world" / "example";
    const auto result = gsg::data::load_world((root / "countries.gsd").string(),
                                              (root / "regions.gsd").string());
    GSG_EXPECT(result.ok());
    const auto world = gsg::WorldState::from_world_data(*result.world);
    for (const auto& c : world.countries()) {
      GSG_EXPECT(nearly_equal(c.inflation, gsg::EconomyParams::k_default_inflation));
    }
  }
}

GSG_TEST(inflation_moves_toward_target_by_at_most_step) {
  // debt=0, S=0.5 → target = 0.02; already there → unchanged
  auto at_target = make_inflation_world(0.02, 0.5, 0.0);
  at_target.apply_inflation_day();
  GSG_EXPECT(nearly_equal(at_target.countries()[0].inflation, 0.02));

  // Debt does not raise inflation directly (economy stage 1): it works
  // through the risk premium on the interest rate. debt=1000 on GDP 2000
  // leaves the Phillips target at 0.02 → unchanged.
  auto debt_up = make_inflation_world(0.02, 0.5, 1000.0);
  debt_up.apply_inflation_day();
  GSG_EXPECT(nearly_equal(debt_up.countries()[0].inflation, 0.02));

  // debt=0, S=1.0 → target = 0.02 + 0.02*0.5 = 0.03
  // start 0.02 → +0.0002 → 0.0202
  auto spend_up = make_inflation_world(0.02, 1.0, 0.0);
  spend_up.apply_inflation_day();
  GSG_EXPECT(nearly_equal(spend_up.countries()[0].inflation, 0.0202));

  // S below 0.5 does not lower the target (max(0, S-0.5)=0); start high → step down
  // debt=0, S=0 → target = 0.02; start 0.05 → -0.0002 → 0.0498
  auto down = make_inflation_world(0.05, 0.0, 0.0);
  down.apply_inflation_day();
  GSG_EXPECT(nearly_equal(down.countries()[0].inflation, 0.0498));
}

GSG_TEST(inflation_clamped_to_allowed_range) {
  // Near min: start -0.0499 with target 0.02 → +0.0002 → -0.0497
  auto from_min = make_inflation_world(-0.0499, 0.5, 0.0);
  from_min.apply_inflation_day();
  GSG_EXPECT(nearly_equal(from_min.countries()[0].inflation, -0.0497));
  GSG_EXPECT(from_min.countries()[0].inflation >= gsg::EconomyParams::k_inflation_min);

  // At max: start 1.0 with target 0.02 → -0.0002 → 0.9998
  auto from_max = make_inflation_world(1.0, 0.5, 0.0);
  from_max.apply_inflation_day();
  GSG_EXPECT(nearly_equal(from_max.countries()[0].inflation, 0.9998));
  GSG_EXPECT(from_max.countries()[0].inflation <= gsg::EconomyParams::k_inflation_max);

  // Exact step when near target: start 0.0201, target 0.02 → 0.02
  auto near = make_inflation_world(0.0201, 0.5, 0.0);
  near.apply_inflation_day();
  GSG_EXPECT(nearly_equal(near.countries()[0].inflation, 0.02));
}

GSG_TEST(inflation_high_raises_unrest_on_owned_regions) {
  // Keep inflation above 0.10 after the daily move:
  // start 0.101, debt=0, S=0.5 → target 0.02 → move to 0.1008 (> 0.10)
  auto world = make_inflation_world(0.101, 0.5, 0.0, 0.10);
  world.apply_inflation_day();
  GSG_EXPECT(nearly_equal(world.countries()[0].inflation, 0.1008));
  GSG_EXPECT(nearly_equal(world.regions()[0].unrest, 0.101));
  GSG_EXPECT(nearly_equal(world.regions()[1].unrest, 0.101));
}

GSG_TEST(inflation_optional_gsd_field) {
  const fs::path tmp = fs::temp_directory_path() / "gsg_inflation_test";
  fs::create_directories(tmp);
  {
    std::ofstream((tmp / "countries.gsd").string()) << R"(
[country]
id = aaa
name = Alpha
iso2 = AA
capital_region = aaa_cap
inflation = 0.07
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
  GSG_EXPECT(result.world->countries[0].inflation.has_value());
  GSG_EXPECT(*result.world->countries[0].inflation == 0.07);

  const auto world = gsg::WorldState::from_world_data(*result.world);
  GSG_EXPECT(nearly_equal(world.countries()[0].inflation, 0.07));

  std::error_code ec;
  fs::remove_all(tmp, ec);
}

GSG_TEST(inflation_older_save_loads_with_default) {
  const std::string v19 = R"(GSGSAVE
version=19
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
  gsg::deserialize_simulation(restored, v19);
  GSG_EXPECT(nearly_equal(restored.world().countries()[0].inflation, 0.02));

  const auto text = gsg::serialize_simulation(restored);
  GSG_EXPECT(text.find("version=48") != std::string::npos);
  GSG_EXPECT(text.find("inflation") != std::string::npos);
}

GSG_TEST(inflation_save_load_preserves_value) {
  gsg::Simulation original{};
  auto world = make_inflation_world(0.08, 0.5, 0.0);
  original.world() = world;

  const auto text = gsg::serialize_simulation(original);
  GSG_EXPECT(text.find("version=48") != std::string::npos);

  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, text);
  GSG_EXPECT(restored == original);
  GSG_EXPECT(nearly_equal(restored.world().countries()[0].inflation, 0.08));
}

GSG_TEST(inflation_rises_with_domestic_prices_and_eases_toward_baseline) {
  auto hot = make_inflation_world(0.02, 0.5, 0.0);
  auto cool = make_inflation_world(0.02, 0.5, 0.0);
  auto eased = make_inflation_world(0.05, 0.5, 0.0);
  auto still_hot = make_inflation_world(0.05, 0.5, 0.0);
  hot.countries()[0].domestic_food_price = 2.0;
  hot.countries()[0].domestic_energy_price = 2.0;
  hot.countries()[0].domestic_materials_price = 2.0;
  eased.countries()[0].domestic_food_price = 0.6;
  eased.countries()[0].domestic_energy_price = 0.6;
  eased.countries()[0].domestic_materials_price = 0.6;
  still_hot.countries()[0].domestic_food_price = 2.0;
  still_hot.countries()[0].domestic_energy_price = 2.0;
  still_hot.countries()[0].domestic_materials_price = 2.0;

  hot.apply_inflation_day();
  cool.apply_inflation_day();
  eased.apply_inflation_day();
  still_hot.apply_inflation_day();

  GSG_EXPECT(nearly_equal(cool.countries()[0].inflation, 0.02));
  GSG_EXPECT(nearly_equal(hot.countries()[0].inflation,
                          0.02 + gsg::EconomyParams::k_inflation_adjust_step));
  GSG_EXPECT(nearly_equal(eased.countries()[0].inflation,
                          0.05 - gsg::EconomyParams::k_inflation_adjust_step));
  GSG_EXPECT(still_hot.countries()[0].inflation > 0.05);
  GSG_EXPECT(eased.countries()[0].inflation < cool.countries()[0].inflation + 0.04);
}

GSG_TEST(inflation_follows_prices_computed_on_the_resource_day) {
  auto world = make_inflation_world(0.02, 0.5, 0.0);
  for (auto& region : world.regions()) {
    region.production = 0.0;
    region.food = 0.0;
    region.energy = 0.0;
    region.materials = 0.0;
  }
  world.apply_inflation_day();
  GSG_EXPECT(nearly_equal(world.countries()[0].inflation, 0.02));

  world.apply_resources_day();
  GSG_EXPECT(world.countries()[0].domestic_food_price > 1.0);
  GSG_EXPECT(world.countries()[0].domestic_energy_price > 1.0);
  GSG_EXPECT(world.countries()[0].domestic_materials_price > 1.0);
  world.apply_inflation_day();
  GSG_EXPECT(nearly_equal(world.countries()[0].inflation,
                          0.02 + gsg::EconomyParams::k_inflation_adjust_step));
}

GSG_TEST(high_inflation_cuts_purchasing_power_and_approval) {
  auto calm = make_inflation_world(gsg::EconomyParams::k_default_inflation, 0.5, 0.0);
  auto high = make_inflation_world(0.22, 0.5, 0.0);
  calm.countries()[0].approval = 0.5;
  high.countries()[0].approval = 0.5;
  calm.apply_economy_day();
  high.apply_economy_day();
  GSG_EXPECT(high.countries()[0].treasury < calm.countries()[0].treasury);
  GSG_EXPECT(nearly_equal(calm.countries()[0].treasury - high.countries()[0].treasury,
                          high.countries()[0].period.purchasing_power));
  const auto lines = gsg::make_period_contributions(high, "AA");
  GSG_EXPECT(lines.has_value());
  const gsg::ContributionLine* loss = nullptr;
  for (const auto& line : lines->treasury) {
    if (line.key == "purchasing_power") {
      loss = &line;
    }
  }
  GSG_EXPECT(loss != nullptr && loss->amount < 0.0);
  GSG_EXPECT(nearly_equal(loss->amount, -high.countries()[0].period.purchasing_power));

  calm.apply_approval_day();
  high.apply_approval_day();
  GSG_EXPECT(nearly_equal(calm.countries()[0].approval, 0.5));
  GSG_EXPECT(nearly_equal(high.countries()[0].approval,
                          0.5 - gsg::EconomyParams::k_approval_adjust_step));
  // Economy and approval do not add a second unrest path. The existing
  // inflation-day rule is what raises unrest once the rate is above 0.10.
  GSG_EXPECT(nearly_equal(high.regions()[0].unrest, 0.0));
}
