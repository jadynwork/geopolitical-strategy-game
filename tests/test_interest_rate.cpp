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

gsg::WorldState make_ir_world(double interest_rate, double inflation, double debt,
                              double treasury = 100.0) {
  gsg::WorldState world;
  gsg::CountryState country;
  country.id = "aaa";
  country.name = "Alpha";
  country.iso2 = "AA";
  country.capital_region = "aaa_cap";
  country.treasury = treasury;
  country.debt = debt;
  country.inflation = inflation;
  country.interest_rate = interest_rate;

  gsg::RegionState a;
  a.id = "aaa_cap";
  a.country = "aaa";
  a.name = "Cap";
  a.unrest = 0.0;
  a.baseline_unrest = 0.0;
  a.education = 0.5;
  a.healthcare = 0.5;

  world.set_countries({country});
  world.set_regions({a});
  return world;
}

} // namespace

GSG_TEST(interest_rate_defaults_to_0_04) {
  if (const char* env = std::getenv("GSG_DATA_ROOT")) {
    const fs::path root = fs::path(env) / "world" / "example";
    const auto result = gsg::data::load_world((root / "countries.gsd").string(),
                                              (root / "regions.gsd").string());
    GSG_EXPECT(result.ok());
    const auto world = gsg::WorldState::from_world_data(*result.world);
    for (const auto& c : world.countries()) {
      GSG_EXPECT(nearly_equal(c.interest_rate, gsg::EconomyParams::k_default_interest_rate));
    }
  }
}

GSG_TEST(interest_rate_moves_toward_target_by_at_most_step) {
  // inflation=0.02 → target = clamp(0.02+0.02)=0.04; already there → unchanged
  auto at_target = make_ir_world(0.04, 0.02, 0.0);
  at_target.apply_interest_rate_day();
  GSG_EXPECT(nearly_equal(at_target.countries()[0].interest_rate, 0.04));

  // inflation=0.10 → target=0.12; start 0.04 → +0.0002 → 0.0402
  auto up = make_ir_world(0.04, 0.10, 0.0);
  up.apply_interest_rate_day();
  GSG_EXPECT(nearly_equal(up.countries()[0].interest_rate, 0.0402));

  // inflation=-0.05 → target=clamp(-0.03)=0; start 0.04 → -0.0002 → 0.0398
  auto down = make_ir_world(0.04, -0.05, 0.0);
  down.apply_interest_rate_day();
  GSG_EXPECT(nearly_equal(down.countries()[0].interest_rate, 0.0398));

  // debt/GDP = 1, inflation at baseline → target = 0.04 + 0.02. One step up.
  auto debt_up = make_ir_world(0.04, 0.02, 1000.0);
  debt_up.apply_interest_rate_day();
  GSG_EXPECT(nearly_equal(debt_up.countries()[0].interest_rate, 0.0402));

  // Debt cleared and inflation at baseline: a high rate steps back toward 0.04.
  auto eased = make_ir_world(0.06, 0.02, 0.0);
  eased.apply_interest_rate_day();
  GSG_EXPECT(nearly_equal(eased.countries()[0].interest_rate, 0.0598));
  GSG_EXPECT(nearly_equal(eased.regions()[0].unrest, 0.0));
}

GSG_TEST(interest_rate_clamped_to_unit_interval) {
  // Near target with exact delta: inflation=0.02 → target 0.04; start 0.0401 → 0.04
  auto near = make_ir_world(0.0401, 0.02, 0.0);
  near.apply_interest_rate_day();
  GSG_EXPECT(nearly_equal(near.countries()[0].interest_rate, 0.04));

  // From 1.0 toward 0.04 → 0.9998
  auto from_high = make_ir_world(1.0, 0.02, 0.0);
  from_high.apply_interest_rate_day();
  GSG_EXPECT(nearly_equal(from_high.countries()[0].interest_rate, 0.9998));
  GSG_EXPECT(from_high.countries()[0].interest_rate <= 1.0);

  // From 0.0 toward 0.04 → 0.0002
  auto from_zero = make_ir_world(0.0, 0.02, 0.0);
  from_zero.apply_interest_rate_day();
  GSG_EXPECT(nearly_equal(from_zero.countries()[0].interest_rate, 0.0002));
  GSG_EXPECT(from_zero.countries()[0].interest_rate >= 0.0);
}

GSG_TEST(interest_rate_day_does_not_accrue_debt) {
  // Interest is charged once in economy; this step only drifts the rate.
  auto world = make_ir_world(0.04, 0.02, 365.0, 50.0);
  const double treasury_before = world.countries()[0].treasury;
  const double inflation_before = world.countries()[0].inflation;
  world.apply_interest_rate_day();
  // Taylor rule at inflation 0.02 and gap 0: 0.02 + 0.02 = 0.04. debt/GDP
  // 0.365 is under the safe ratio, so no premium: the rate holds. Debt unchanged.
  GSG_EXPECT(nearly_equal(world.countries()[0].interest_rate, 0.04));
  GSG_EXPECT(nearly_equal(world.countries()[0].debt, 365.0));
  GSG_EXPECT(nearly_equal(world.countries()[0].treasury, treasury_before));
  GSG_EXPECT(nearly_equal(world.countries()[0].inflation, inflation_before));
}

GSG_TEST(interest_charged_once_via_economy_not_rate_day) {
  // Isolate: no regions → no other costs. debt=365, rate=0.04 → interest=0.04 once.
  gsg::WorldState world;
  gsg::CountryState country;
  country.id = "debtor";
  country.name = "Debtor";
  country.iso2 = "DB";
  country.capital_region = "none";
  country.treasury = 0.0;
  country.debt = 365.0;
  country.interest_rate = 0.04;
  country.inflation = 0.02;
  country.army_strength = 0.0;
  world.set_countries({country});
  world.set_regions({});

  world.apply_economy_day();
  GSG_EXPECT(nearly_equal(world.countries()[0].last_debt_interest, 0.04));
  GSG_EXPECT(nearly_equal(world.countries()[0].debt, 365.04));

  world.apply_interest_rate_day();
  GSG_EXPECT(nearly_equal(world.countries()[0].debt, 365.04));
  // No GDP, so the ratio uses the 1000 scale: 365.04/1000, under the safe
  // ratio. The Taylor rate is 0.04, so the rate holds.
  GSG_EXPECT(nearly_equal(world.countries()[0].interest_rate, 0.04));
}

GSG_TEST(interest_rate_no_interest_when_debt_is_zero) {
  auto world = make_ir_world(0.04, 0.10, 0.0, 50.0);
  const double treasury_before = world.countries()[0].treasury;
  world.apply_interest_rate_day();
  GSG_EXPECT(nearly_equal(world.countries()[0].debt, 0.0));
  GSG_EXPECT(nearly_equal(world.countries()[0].treasury, treasury_before));
  GSG_EXPECT(nearly_equal(world.countries()[0].interest_rate, 0.0402));
}

GSG_TEST(interest_rate_optional_gsd_field) {
  const fs::path tmp = fs::temp_directory_path() / "gsg_interest_rate_test";
  fs::create_directories(tmp);
  {
    std::ofstream((tmp / "countries.gsd").string()) << R"(
[country]
id = aaa
name = Alpha
iso2 = AA
capital_region = aaa_cap
interest_rate = 0.055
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
  GSG_EXPECT(result.world->countries[0].interest_rate.has_value());
  GSG_EXPECT(*result.world->countries[0].interest_rate == 0.055);

  const auto world = gsg::WorldState::from_world_data(*result.world);
  GSG_EXPECT(nearly_equal(world.countries()[0].interest_rate, 0.055));

  std::error_code ec;
  fs::remove_all(tmp, ec);
}

GSG_TEST(interest_rate_older_save_loads_with_default) {
  const std::string v20 = R"(GSGSAVE
version=20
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
  gsg::deserialize_simulation(restored, v20);
  GSG_EXPECT(nearly_equal(restored.world().countries()[0].interest_rate, 0.04));

  const auto text = gsg::serialize_simulation(restored);
  GSG_EXPECT(text.find("version=45") != std::string::npos);
  GSG_EXPECT(text.find("interest_rate") != std::string::npos);
}

GSG_TEST(interest_rate_save_load_preserves_value) {
  gsg::Simulation original{};
  auto world = make_ir_world(0.065, 0.03, 10.0);
  original.world() = world;

  const auto text = gsg::serialize_simulation(original);
  GSG_EXPECT(text.find("version=45") != std::string::npos);

  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, text);
  GSG_EXPECT(restored == original);
  GSG_EXPECT(nearly_equal(restored.world().countries()[0].interest_rate, 0.065));
}

GSG_TEST(interest_rate_adds_risk_premium_above_safe_debt_ratio) {
  // debt/GDP 2.0 (GDP 1000) is 1.1 above the safe ratio 0.9:
  // premium = 0.03 * 1.1 = 0.033 → target 0.073; one day moves one step up.
  auto world = make_ir_world(0.04, 0.02, 2000.0, 50.0);
  world.apply_interest_rate_day();
  GSG_EXPECT(nearly_equal(world.countries()[0].interest_rate,
                          0.04 + gsg::EconomyParams::k_interest_rate_adjust_step));
  for (int day = 0; day < 400; ++day) {
    world.apply_interest_rate_day();
  }
  GSG_EXPECT(nearly_equal(world.countries()[0].interest_rate, 0.04 + 0.033));
  GSG_EXPECT(nearly_equal(world.countries()[0].macro_explain.risk_premium, 0.033));
}

GSG_TEST(interest_rate_follows_taylor_rule_on_inflation) {
  // Inflation 0.06, gap 0: 0.02 + 0.06 + 0.5 * (0.06 - 0.02) = 0.10.
  auto world = make_ir_world(0.04, 0.06, 0.0, 50.0);
  for (int day = 0; day < 400; ++day) {
    world.apply_interest_rate_day();
  }
  GSG_EXPECT(nearly_equal(world.countries()[0].interest_rate, 0.10));
}
