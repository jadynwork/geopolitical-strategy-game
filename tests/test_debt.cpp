#include "gsg/data/loader.hpp"
#include "gsg/data/types.hpp"
#include "gsg/sim/report.hpp"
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

} // namespace

GSG_TEST(debt_deficit_becomes_debt) {
  gsg::WorldState world;
  gsg::CountryState country;
  country.id = "broke";
  country.name = "Broke";
  country.iso2 = "BR";
  country.capital_region = "broke_a";
  country.treasury = 1.0;
  country.debt = 0.0;

  gsg::RegionState a;
  a.id = "broke_a";
  a.country = "broke";
  a.name = "A";
  a.unrest = 0.0;
  a.production = 0.0;
  country.army_strength = 0.0;

  world.set_countries({country});
  world.set_regions({a});
  world.apply_economy_day();

  // income=0; upkeep=2; public=1.5; military=1; army_upkeep=0 → costs=4.5
  // available=1; unpaid=3.5 → debt starts 3.5, then interest on 3.5 unpaid from empty treasury
  const double unpaid = 3.5;
  const double interest = unpaid * (gsg::EconomyParams::k_default_interest_rate /
                                    gsg::EconomyParams::k_interest_rate_days_per_year);
  GSG_EXPECT(nearly_equal(world.countries()[0].treasury, 0.0));
  GSG_EXPECT(nearly_equal(world.countries()[0].debt, unpaid + interest));
}

GSG_TEST(debt_interest_paid_from_treasury) {
  gsg::WorldState world;
  gsg::CountryState country;
  country.id = "solvent";
  country.name = "Solvent";
  country.iso2 = "SO";
  country.capital_region = "solvent_a";
  country.treasury = 100.0;
  country.debt = 1000.0;

  gsg::RegionState a;
  a.id = "solvent_a";
  a.country = "solvent";
  a.name = "A";
  a.unrest = 0.0;
  a.production = 10.0;

  world.set_countries({country});
  world.set_regions({a});
  world.apply_economy_day();

  // income=10; costs=5.5; interest paid from treasury.
  // surplus = 4.5 - interest pays debt; the prior treasury of 100 stays.
  const double interest =
      1000.0 * (gsg::EconomyParams::k_default_interest_rate /
                gsg::EconomyParams::k_interest_rate_days_per_year);
  const double surplus = 4.5 - interest;
  GSG_EXPECT(nearly_equal(world.countries()[0].treasury, 100.0));
  GSG_EXPECT(nearly_equal(world.countries()[0].debt, 1000.0 - surplus));
  GSG_EXPECT(nearly_equal(world.countries()[0].last_debt_interest, interest));
  GSG_EXPECT(nearly_equal(world.countries()[0].period.debt_repayment, surplus));
}

GSG_TEST(debt_unpaid_interest_added_to_debt) {
  gsg::WorldState world;
  gsg::CountryState country;
  country.id = "strapped";
  country.name = "Strapped";
  country.iso2 = "ST";
  country.capital_region = "strapped_a";
  country.treasury = 0.0;
  country.debt = 1000.0;
  country.spending_level = 0.0;
  country.military_spending = 0.0;
  country.tax_rate = 0.0;
  country.army_strength = 0.0;

  gsg::RegionState a;
  a.id = "strapped_a";
  a.country = "strapped";
  a.name = "A";
  a.unrest = 0.0;
  a.production = 0.0;

  world.set_countries({country});
  world.set_regions({a});
  world.apply_economy_day();

  // tax=0 → income=0; spend=0; military=0; army=0; upkeep=2 → unpaid 2 → debt=1002
  // interest = 1002 * rate/365 unpaid from empty treasury → debt += interest
  const double after_deficit = 1002.0;
  const double interest = after_deficit * (gsg::EconomyParams::k_default_interest_rate /
                                           gsg::EconomyParams::k_interest_rate_days_per_year);
  GSG_EXPECT(nearly_equal(world.countries()[0].treasury, 0.0));
  GSG_EXPECT(nearly_equal(world.countries()[0].debt, after_deficit + interest));
}

GSG_TEST(debt_optional_gsd_seeds_live_state) {
  gsg::data::WorldData data;
  gsg::data::Country c;
  c.id = "aaa";
  c.name = "A";
  c.iso2 = "AA";
  c.capital_region = "aaa_cap";
  c.debt = 42.5;
  data.countries.push_back(c);
  gsg::data::Region r;
  r.id = "aaa_cap";
  r.country = "aaa";
  r.name = "Cap";
  r.unrest = 0.1;
  data.regions.push_back(r);

  const auto world = gsg::WorldState::from_world_data(data);
  GSG_EXPECT(nearly_equal(world.countries()[0].debt, 42.5));
}

GSG_TEST(debt_older_save_loads_with_zero_debt) {
  // Minimal v12 save (no country debt field). Keys use country0_field form.
  const std::string v12 = R"(GSGSAVE
version=12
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
  gsg::deserialize_simulation(restored, v12);
  GSG_EXPECT(restored.world().country_count() == 1);
  GSG_EXPECT(nearly_equal(restored.world().countries()[0].debt, 0.0));
  GSG_EXPECT(nearly_equal(restored.world().countries()[0].treasury, 100.0));

  const auto text = gsg::serialize_simulation(restored);
  GSG_EXPECT(text.find("version=50") != std::string::npos);
  GSG_EXPECT(text.find("debt") != std::string::npos);
}

GSG_TEST(debt_nonzero_grows_by_daily_interest_without_repayment) {
  // Isolate daily interest: no owned regions → no upkeep/spend costs.
  // With empty treasury, unpaid interest is added to debt (repayment default 0).
  gsg::WorldState world;
  gsg::CountryState country;
  country.id = "debtor";
  country.name = "Debtor";
  country.iso2 = "DB";
  country.capital_region = "none";
  country.treasury = 0.0;
  country.debt = 1000.0;
  country.debt_repayment = 0.0;
  country.army_strength = 0.0;
  world.set_countries({country});
  world.set_regions({});

  world.apply_economy_day();
  const double interest = 1000.0 * (gsg::EconomyParams::k_default_interest_rate / gsg::EconomyParams::k_interest_rate_days_per_year);
  GSG_EXPECT(nearly_equal(world.countries()[0].last_debt_interest, interest));
  GSG_EXPECT(nearly_equal(world.countries()[0].debt, 1000.0 + interest));
}

GSG_TEST(debt_zero_stays_zero_and_interest_is_zero) {
  gsg::WorldState world;
  gsg::CountryState country;
  country.id = "clear";
  country.name = "Clear";
  country.iso2 = "CL";
  country.capital_region = "none";
  country.treasury = 50.0;
  country.debt = 0.0;
  world.set_countries({country});
  world.set_regions({});

  world.apply_economy_day();
  GSG_EXPECT(nearly_equal(world.countries()[0].debt, 0.0));
  GSG_EXPECT(nearly_equal(world.countries()[0].last_debt_interest, 0.0));
}

GSG_TEST(report_includes_debt_interest) {
  gsg::WorldState world;
  gsg::CountryState country;
  country.id = "aaa";
  country.name = "Alpha";
  country.iso2 = "AA";
  country.capital_region = "none";
  country.treasury = 0.0;
  country.debt = 500.0;
  country.army_strength = 0.0;
  world.set_countries({country});
  world.set_regions({});
  world.apply_economy_day();

  const double interest = 500.0 * (gsg::EconomyParams::k_default_interest_rate / gsg::EconomyParams::k_interest_rate_days_per_year);
  const auto report = gsg::make_country_report(world, gsg::CalendarDate{2026, 1, 2}, "AA");
  GSG_EXPECT(report.has_value());
  GSG_EXPECT(nearly_equal(report->debt_interest, interest));
  const auto text = gsg::format_country_report(*report);
  GSG_EXPECT(text.find("debt_interest=") != std::string::npos);
}

GSG_TEST(debt_save_load_preserves_value) {
  gsg::Simulation original{};
  gsg::WorldState world;
  gsg::CountryState country;
  country.id = "aaa";
  country.name = "Alpha";
  country.iso2 = "AA";
  country.capital_region = "aaa_cap";
  country.treasury = 50.0;
  country.debt = 123.25;
  gsg::RegionState region;
  region.id = "aaa_cap";
  region.country = "aaa";
  region.name = "Cap";
  region.unrest = 0.1;
  region.baseline_unrest = 0.1;
  world.set_countries({country});
  world.set_regions({region});
  original.world() = world;

  const auto text = gsg::serialize_simulation(original);
  GSG_EXPECT(text.find("version=50") != std::string::npos);

  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, text);
  GSG_EXPECT(restored == original);
  GSG_EXPECT(nearly_equal(restored.world().countries()[0].debt, 123.25));
}
