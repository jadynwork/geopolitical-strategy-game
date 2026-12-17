#include "gsg/sim/save.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/sim/world_state.hpp"
#include "test_harness.hpp"

#include <cmath>
#include <string>

namespace {

[[nodiscard]] bool nearly_equal(double a, double b, double eps = 1e-12) {
  return std::fabs(a - b) < eps;
}

/// Isolates repayment: zero costs/income after interest so payment is easy to check.
gsg::WorldState make_repay_world(double treasury, double debt, double repay) {
  gsg::WorldState world;
  gsg::CountryState country;
  country.id = "aaa";
  country.name = "Alpha";
  country.iso2 = "AA";
  country.capital_region = "aaa_cap";
  country.treasury = treasury;
  country.debt = debt;
  country.debt_repayment = repay;
  country.spending_level = 0.0;
  country.tax_rate = 0.0;
  country.military_spending = 0.0;
  country.army_strength = 0.0;
  country.infrastructure_investment = 0.0;

  gsg::RegionState region;
  region.id = "aaa_cap";
  region.country = "aaa";
  region.name = "Cap";
  region.unrest = 0.0;
  region.baseline_unrest = 0.0;
  region.production = 0.0;

  world.set_countries({country});
  world.set_regions({region});
  return world;
}

} // namespace

GSG_TEST(repay_defaults_to_zero) {
  gsg::CountryState c;
  GSG_EXPECT(c.debt_repayment == gsg::EconomyParams::k_default_debt_repayment);
}

GSG_TEST(repay_cli_setter_clamps_level) {
  auto world = make_repay_world(100.0, 50.0, 0.0);
  GSG_EXPECT(world.set_debt_repayment("aaa", 0.4));
  GSG_EXPECT(nearly_equal(world.countries()[0].debt_repayment, 0.4));
  GSG_EXPECT(world.set_debt_repayment("aaa", 1.5));
  GSG_EXPECT(nearly_equal(world.countries()[0].debt_repayment, 1.0));
  GSG_EXPECT(world.set_debt_repayment("aaa", -0.2));
  GSG_EXPECT(nearly_equal(world.countries()[0].debt_repayment, 0.0));
  GSG_EXPECT(!world.set_debt_repayment("missing", 0.5));
}

GSG_TEST(repay_reduces_debt_and_treasury) {
  // costs=2 → treasury=98, debt=50; interest=0.005; payment=min(50,treasury,5)=5.
  auto world = make_repay_world(100.0, 50.0, 0.5);
  world.apply_economy_day();

  const double interest = 50.0 * (gsg::EconomyParams::k_default_interest_rate / gsg::EconomyParams::k_interest_rate_days_per_year);
  GSG_EXPECT(nearly_equal(world.countries()[0].debt, 45.0));
  GSG_EXPECT(nearly_equal(world.countries()[0].treasury, 98.0 - interest - 5.0));
}

GSG_TEST(repay_stops_at_zero_debt) {
  // debt=3, R=1 → cap=10, but payment limited by debt.
  auto world = make_repay_world(100.0, 3.0, 1.0);
  world.apply_economy_day();
  // costs=2 → treasury=98; debt=3; interest=0.0003; treasury≈97.9997
  // payment = min(3, treasury, 10) = 3
  GSG_EXPECT(nearly_equal(world.countries()[0].debt, 0.0));
  const double interest = 3.0 * (gsg::EconomyParams::k_default_interest_rate / gsg::EconomyParams::k_interest_rate_days_per_year);
  GSG_EXPECT(nearly_equal(world.countries()[0].treasury, 98.0 - interest - 3.0));
}

GSG_TEST(repay_limited_by_treasury) {
  // Small treasury after costs, large debt and high R.
  auto world = make_repay_world(3.0, 100.0, 1.0);
  world.apply_economy_day();
  // costs=2 → treasury=1; debt=100; interest = 100 * rate/365
  // pay interest from treasury, then payment = remaining treasury
  const double interest =
      100.0 * (gsg::EconomyParams::k_default_interest_rate /
               gsg::EconomyParams::k_interest_rate_days_per_year);
  const double after_interest = 1.0 - interest;
  GSG_EXPECT(nearly_equal(world.countries()[0].treasury, 0.0));
  GSG_EXPECT(nearly_equal(world.countries()[0].debt, 100.0 - after_interest));
}

GSG_TEST(repay_older_save_loads_with_zero_repayment) {
  const std::string v13 = R"(GSGSAVE
version=13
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
country0_debt=0x1.9p+5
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
  gsg::deserialize_simulation(restored, v13);
  GSG_EXPECT(nearly_equal(restored.world().countries()[0].debt, 50.0));
  GSG_EXPECT(nearly_equal(restored.world().countries()[0].debt_repayment, 0.0));

  const auto text = gsg::serialize_simulation(restored);
  GSG_EXPECT(text.find("version=44") != std::string::npos);
  GSG_EXPECT(text.find("debt_repayment") != std::string::npos);
}

GSG_TEST(repay_save_load_preserves_level) {
  gsg::Simulation original{};
  auto world = make_repay_world(80.0, 40.0, 0.0);
  GSG_EXPECT(world.set_debt_repayment("aaa", 0.35));
  original.world() = world;

  const auto text = gsg::serialize_simulation(original);
  GSG_EXPECT(text.find("version=44") != std::string::npos);

  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, text);
  GSG_EXPECT(restored == original);
  GSG_EXPECT(nearly_equal(restored.world().countries()[0].debt_repayment, 0.35));
}
