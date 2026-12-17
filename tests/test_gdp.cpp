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

gsg::WorldState make_gdp_world(double gdp, double infrastructure, double education,
                               double unemployment, double unrest) {
  gsg::WorldState world;
  gsg::CountryState country;
  country.id = "aaa";
  country.name = "Alpha";
  country.iso2 = "AA";
  country.capital_region = "aaa_cap";
  country.treasury = 100.0;
  country.debt = 0.0;

  gsg::RegionState region;
  region.id = "aaa_cap";
  region.country = "aaa";
  region.name = "Cap";
  region.unrest = unrest;
  region.baseline_unrest = unrest;
  region.infrastructure = infrastructure;
  region.education = education;
  region.unemployment = unemployment;
  region.healthcare = 0.5;
  region.crime = 0.3;
  region.gdp = gdp;
  region.population = 1000000.0;

  world.set_countries({country});
  world.set_regions({region});
  return world;
}

} // namespace

GSG_TEST(gdp_defaults_to_1000) {
  if (const char* env = std::getenv("GSG_DATA_ROOT")) {
    const fs::path root = fs::path(env) / "world" / "example";
    const auto result = gsg::data::load_world((root / "countries.gsd").string(),
                                              (root / "regions.gsd").string());
    GSG_EXPECT(result.ok());
    const auto world = gsg::WorldState::from_world_data(*result.world);
    for (const auto& r : world.regions()) {
      GSG_EXPECT(nearly_equal(r.gdp, gsg::EconomyParams::k_default_region_gdp));
    }
  }
}

GSG_TEST(gdp_grows_with_positive_drivers) {
  // infra=1, edu=1, unemp=0, unrest=0
  // rate = 0.0001 + 0.00005 = 0.00015
  // gdp 1000 → 1000 + 1000*0.00015 = 1000.15
  auto world = make_gdp_world(1000.0, 1.0, 1.0, 0.0, 0.0);
  const double treasury_before = world.countries()[0].treasury;
  const double population_before = world.regions()[0].population;
  const double crime_before = world.regions()[0].crime;
  const double unemployment_before = world.regions()[0].unemployment;
  world.apply_gdp_day();
  GSG_EXPECT(nearly_equal(world.regions()[0].gdp, 1000.15));
  GSG_EXPECT(nearly_equal(world.countries()[0].treasury, treasury_before));
  GSG_EXPECT(nearly_equal(world.countries()[0].debt, 0.0));
  GSG_EXPECT(nearly_equal(world.regions()[0].population, population_before));
  GSG_EXPECT(nearly_equal(world.regions()[0].crime, crime_before));
  GSG_EXPECT(nearly_equal(world.regions()[0].unemployment, unemployment_before));
}

GSG_TEST(gdp_declines_with_negative_drivers) {
  // infra=0, edu=0, unemp=1, unrest=1
  // rate = -0.0002 - 0.0001 = -0.0003 → 999.7
  // education < 0.5 subtracts 1000 * 0.0002 * 0.5 = 0.1 → 999.6
  // unrest > 0.5 subtracts 1000 * 0.0003 * 0.5 = 0.15 → 999.45
  auto world = make_gdp_world(1000.0, 0.0, 0.0, 1.0, 1.0);
  world.apply_gdp_day();
  GSG_EXPECT(nearly_equal(world.regions()[0].gdp, 999.45));
}

GSG_TEST(gdp_floored_at_zero) {
  // Start at 0 stays 0 even with positive drivers
  auto zero = make_gdp_world(0.0, 1.0, 1.0, 0.0, 0.0);
  zero.apply_gdp_day();
  GSG_EXPECT(nearly_equal(zero.regions()[0].gdp, 0.0));

  // Declining path never goes below 0
  auto tiny = make_gdp_world(0.0001, 0.0, 0.0, 1.0, 1.0);
  tiny.apply_gdp_day();
  GSG_EXPECT(tiny.regions()[0].gdp >= 0.0);
  GSG_EXPECT(tiny.regions()[0].gdp < 0.0001);
}

GSG_TEST(gdp_high_inflation_reduces_gdp) {
  // edu=0.5 avoids education penalty; base rate = 0.00005*0.5 = 0.000025 → +0.025
  // inflation=0.12 → penalty = 0.0005 * 0.10 = 0.00005 → -0.05
  // gdp 1000 → 1000.025 - 0.05 = 999.975; inflation itself unchanged
  auto world = make_gdp_world(1000.0, 0.0, 0.5, 0.0, 0.0);
  world.countries()[0].inflation = 0.12;
  world.apply_gdp_day();
  GSG_EXPECT(nearly_equal(world.regions()[0].gdp, 999.975));
  GSG_EXPECT(nearly_equal(world.countries()[0].inflation, 0.12));
}

GSG_TEST(gdp_inflation_at_or_below_default_leaves_penalty_off) {
  // edu=0.5 → base +0.025 only; inflation == 0.02 → no inflation penalty
  auto at_default = make_gdp_world(1000.0, 0.0, 0.5, 0.0, 0.0);
  at_default.countries()[0].inflation = 0.02;
  at_default.apply_gdp_day();
  GSG_EXPECT(nearly_equal(at_default.regions()[0].gdp, 1000.025));

  // inflation below 0.02 → no inflation penalty either
  auto below = make_gdp_world(1000.0, 0.0, 0.5, 0.0, 0.0);
  below.countries()[0].inflation = 0.0;
  below.apply_gdp_day();
  GSG_EXPECT(nearly_equal(below.regions()[0].gdp, 1000.025));
  GSG_EXPECT(nearly_equal(below.countries()[0].inflation, 0.0));
}

GSG_TEST(gdp_inflation_penalty_floored_at_zero) {
  // gdp already 0 stays 0 under high inflation
  auto zero = make_gdp_world(0.0, 0.0, 0.5, 0.0, 0.0);
  zero.countries()[0].inflation = 1.0;
  zero.apply_gdp_day();
  GSG_EXPECT(nearly_equal(zero.regions()[0].gdp, 0.0));

  // Positive GDP with inflation penalty stays >= 0
  auto tiny = make_gdp_world(0.0001, 0.0, 0.5, 0.0, 0.0);
  tiny.countries()[0].inflation = 1.0;
  tiny.apply_gdp_day();
  GSG_EXPECT(tiny.regions()[0].gdp >= 0.0);
  GSG_EXPECT(tiny.regions()[0].gdp < 0.0001);
}

GSG_TEST(gdp_high_corruption_reduces_gdp) {
  // edu=0.5 → base +0.025; corruption=0.8 → penalty = 0.0002 * 0.5 = 0.0001 → -0.1
  // gdp 1000 → 1000.025 - 0.1 = 999.925; corruption itself unchanged
  auto world = make_gdp_world(1000.0, 0.0, 0.5, 0.0, 0.0);
  world.countries()[0].corruption = 0.8;
  world.apply_gdp_day();
  GSG_EXPECT(nearly_equal(world.regions()[0].gdp, 999.925));
  GSG_EXPECT(nearly_equal(world.countries()[0].corruption, 0.8));
}

GSG_TEST(gdp_corruption_at_or_below_default_leaves_penalty_off) {
  // edu=0.5 → base +0.025; corruption == 0.3 → no corruption penalty
  auto at_default = make_gdp_world(1000.0, 0.0, 0.5, 0.0, 0.0);
  at_default.countries()[0].corruption = 0.3;
  at_default.apply_gdp_day();
  GSG_EXPECT(nearly_equal(at_default.regions()[0].gdp, 1000.025));

  // corruption below 0.3 → no corruption penalty either
  auto below = make_gdp_world(1000.0, 0.0, 0.5, 0.0, 0.0);
  below.countries()[0].corruption = 0.0;
  below.apply_gdp_day();
  GSG_EXPECT(nearly_equal(below.regions()[0].gdp, 1000.025));
  GSG_EXPECT(nearly_equal(below.countries()[0].corruption, 0.0));
}

GSG_TEST(gdp_corruption_penalty_floored_at_zero) {
  // gdp already 0 stays 0 under high corruption
  auto zero = make_gdp_world(0.0, 0.0, 0.5, 0.0, 0.0);
  zero.countries()[0].corruption = 1.0;
  zero.apply_gdp_day();
  GSG_EXPECT(nearly_equal(zero.regions()[0].gdp, 0.0));

  // Positive GDP with corruption penalty stays >= 0
  auto tiny = make_gdp_world(0.0001, 0.0, 0.5, 0.0, 0.0);
  tiny.countries()[0].corruption = 1.0;
  tiny.apply_gdp_day();
  GSG_EXPECT(tiny.regions()[0].gdp >= 0.0);
  GSG_EXPECT(tiny.regions()[0].gdp < 0.0001);
}

GSG_TEST(gdp_low_healthcare_reduces_gdp) {
  // edu=0.5 → base +0.025; healthcare=0.0 → penalty = 0.0002 * 0.5 = 0.0001 → -0.1
  // gdp 1000 → 1000.025 - 0.1 = 999.925; healthcare itself unchanged
  auto world = make_gdp_world(1000.0, 0.0, 0.5, 0.0, 0.0);
  world.regions()[0].healthcare = 0.0;
  world.apply_gdp_day();
  GSG_EXPECT(nearly_equal(world.regions()[0].gdp, 999.925));
  GSG_EXPECT(nearly_equal(world.regions()[0].healthcare, 0.0));
}

GSG_TEST(gdp_healthcare_at_or_above_threshold_leaves_penalty_off) {
  // edu=0.5 and healthcare=0.5 → base +0.025 only
  auto at_threshold = make_gdp_world(1000.0, 0.0, 0.5, 0.0, 0.0);
  GSG_EXPECT(nearly_equal(at_threshold.regions()[0].healthcare, 0.5));
  at_threshold.apply_gdp_day();
  GSG_EXPECT(nearly_equal(at_threshold.regions()[0].gdp, 1000.025));

  // healthcare above 0.5 → no healthcare penalty either
  auto above = make_gdp_world(1000.0, 0.0, 0.5, 0.0, 0.0);
  above.regions()[0].healthcare = 1.0;
  above.apply_gdp_day();
  GSG_EXPECT(nearly_equal(above.regions()[0].gdp, 1000.025));
  GSG_EXPECT(nearly_equal(above.regions()[0].healthcare, 1.0));
}

GSG_TEST(gdp_healthcare_penalty_floored_at_zero) {
  // gdp already 0 stays 0 under low healthcare
  auto zero = make_gdp_world(0.0, 0.0, 0.5, 0.0, 0.0);
  zero.regions()[0].healthcare = 0.0;
  zero.apply_gdp_day();
  GSG_EXPECT(nearly_equal(zero.regions()[0].gdp, 0.0));

  // Positive GDP with healthcare penalty stays >= 0
  auto tiny = make_gdp_world(0.0001, 0.0, 0.5, 0.0, 0.0);
  tiny.regions()[0].healthcare = 0.0;
  tiny.apply_gdp_day();
  GSG_EXPECT(tiny.regions()[0].gdp >= 0.0);
  GSG_EXPECT(tiny.regions()[0].gdp < 0.0001);
}

GSG_TEST(gdp_low_education_reduces_gdp) {
  // infra=0, unemp=0, unrest=0; education=0 → base rate=0
  // education penalty = 0.0002 * 0.5 = 0.0001 → gdp 1000 - 0.1 = 999.9
  // education itself unchanged
  auto world = make_gdp_world(1000.0, 0.0, 0.0, 0.0, 0.0);
  world.apply_gdp_day();
  GSG_EXPECT(nearly_equal(world.regions()[0].gdp, 999.9));
  GSG_EXPECT(nearly_equal(world.regions()[0].education, 0.0));
}

GSG_TEST(gdp_education_at_or_above_threshold_leaves_penalty_off) {
  // education == 0.5 → no education penalty; base rate = 0.000025 → +0.025
  auto at_threshold = make_gdp_world(1000.0, 0.0, 0.5, 0.0, 0.0);
  at_threshold.apply_gdp_day();
  GSG_EXPECT(nearly_equal(at_threshold.regions()[0].gdp, 1000.025));
  GSG_EXPECT(nearly_equal(at_threshold.regions()[0].education, 0.5));

  // education above 0.5 → no education penalty; base rate = 0.00005 → +0.05
  auto above = make_gdp_world(1000.0, 0.0, 1.0, 0.0, 0.0);
  above.apply_gdp_day();
  GSG_EXPECT(nearly_equal(above.regions()[0].gdp, 1000.05));
  GSG_EXPECT(nearly_equal(above.regions()[0].education, 1.0));
}

GSG_TEST(gdp_education_penalty_floored_at_zero) {
  // gdp already 0 stays 0 under low education
  auto zero = make_gdp_world(0.0, 0.0, 0.0, 0.0, 0.0);
  zero.apply_gdp_day();
  GSG_EXPECT(nearly_equal(zero.regions()[0].gdp, 0.0));

  // Positive GDP with education penalty stays >= 0
  auto tiny = make_gdp_world(0.0001, 0.0, 0.0, 0.0, 0.0);
  tiny.apply_gdp_day();
  GSG_EXPECT(tiny.regions()[0].gdp >= 0.0);
  GSG_EXPECT(tiny.regions()[0].gdp < 0.0001);
}

GSG_TEST(gdp_high_crime_reduces_gdp) {
  // edu=0.5 → base +0.025; crime=1.0 → penalty = 0.0002 * 0.7 = 0.00014 → -0.14
  // gdp 1000 → 1000.025 - 0.14 = 999.885; crime itself unchanged
  auto world = make_gdp_world(1000.0, 0.0, 0.5, 0.0, 0.0);
  world.regions()[0].crime = 1.0;
  world.apply_gdp_day();
  GSG_EXPECT(nearly_equal(world.regions()[0].gdp, 999.885));
  GSG_EXPECT(nearly_equal(world.regions()[0].crime, 1.0));
}

GSG_TEST(gdp_empty_energy_reduces_gdp) {
  // Growth in apply_gdp_day; empty-energy penalty after resources step (same rate).
  // edu=0.5 → +0.025 → 1000.025; then empty rate 0.0002 on that gdp.
  auto world = make_gdp_world(1000.0, 0.0, 0.5, 0.0, 0.0);
  world.regions()[0].energy = 0.0;
  world.apply_gdp_day();
  GSG_EXPECT(nearly_equal(world.regions()[0].gdp, 1000.025));
  world.apply_resource_gdp_penalties_day();
  const double grown = 1000.025;
  const double after_empty =
      grown - grown * gsg::EconomyParams::k_gdp_energy_empty_penalty_rate;
  const double reserve = gsg::EconomyParams::k_default_region_population *
                         gsg::EconomyParams::k_energy_consumption_per_population;
  const double price = gsg::domestic_price_factor(0.0, reserve);
  const double priced =
      after_empty + after_empty * gsg::EconomyParams::k_gdp_domestic_price_rate * (1.0 - price);
  GSG_EXPECT(nearly_equal(world.regions()[0].gdp,
                          priced + world.countries()[0].period.gdp_net_exports));
  GSG_EXPECT(world.countries()[0].period.gdp_net_exports < 0.0);
  GSG_EXPECT(nearly_equal(world.countries()[0].domestic_energy_price, price));
  GSG_EXPECT(nearly_equal(world.regions()[0].energy, 0.0));
  GSG_EXPECT(nearly_equal(world.regions()[0].unrest, 0.0));
}

GSG_TEST(gdp_positive_energy_leaves_empty_penalty_off) {
  // edu=0.5 → base +0.025; default energy 100 → no empty-energy penalty
  auto world = make_gdp_world(1000.0, 0.0, 0.5, 0.0, 0.0);
  GSG_EXPECT(world.regions()[0].energy > 0.0);
  world.apply_gdp_day();
  world.apply_resource_gdp_penalties_day();
  GSG_EXPECT(nearly_equal(world.regions()[0].gdp, 1000.025));
}

GSG_TEST(gdp_empty_materials_reduces_gdp) {
  // Growth then empty-materials penalty (same rates; deferred to resources step).
  auto world = make_gdp_world(1000.0, 0.0, 0.5, 0.0, 0.0);
  world.regions()[0].materials = 0.0;
  world.apply_gdp_day();
  GSG_EXPECT(nearly_equal(world.regions()[0].gdp, 1000.025));
  world.apply_resource_gdp_penalties_day();
  const double grown = 1000.025;
  const double after_empty =
      grown - grown * gsg::EconomyParams::k_gdp_materials_empty_penalty_rate;
  const double reserve = gsg::EconomyParams::k_default_region_population *
                         gsg::EconomyParams::k_materials_consumption_per_population;
  const double price = gsg::domestic_price_factor(0.0, reserve);
  const double priced =
      after_empty + after_empty * gsg::EconomyParams::k_gdp_domestic_price_rate * (1.0 - price);
  GSG_EXPECT(nearly_equal(world.regions()[0].gdp,
                          priced + world.countries()[0].period.gdp_net_exports));
  GSG_EXPECT(world.countries()[0].period.gdp_net_exports < 0.0);
  GSG_EXPECT(nearly_equal(world.countries()[0].domestic_materials_price, price));
  GSG_EXPECT(nearly_equal(world.regions()[0].materials, 0.0));
  GSG_EXPECT(nearly_equal(world.regions()[0].unrest, 0.0));
}

GSG_TEST(gdp_positive_materials_leaves_empty_penalty_off) {
  // edu=0.5 → base +0.025; default materials 100 → no empty-materials penalty
  auto world = make_gdp_world(1000.0, 0.0, 0.5, 0.0, 0.0);
  GSG_EXPECT(world.regions()[0].materials > 0.0);
  world.apply_gdp_day();
  world.apply_resource_gdp_penalties_day();
  GSG_EXPECT(nearly_equal(world.regions()[0].gdp, 1000.025));
}

GSG_TEST(gdp_crime_at_or_below_default_leaves_penalty_off) {
  // edu=0.5 → base +0.025; default crime 0.3 → previous GDP change unchanged
  auto at_default = make_gdp_world(1000.0, 0.0, 0.5, 0.0, 0.0);
  GSG_EXPECT(nearly_equal(at_default.regions()[0].crime,
                          gsg::EconomyParams::k_default_crime));
  at_default.apply_gdp_day();
  GSG_EXPECT(nearly_equal(at_default.regions()[0].gdp, 1000.025));
  GSG_EXPECT(nearly_equal(at_default.regions()[0].crime,
                          gsg::EconomyParams::k_default_crime));

  // crime below default → no crime penalty either
  auto below = make_gdp_world(1000.0, 0.0, 0.5, 0.0, 0.0);
  below.regions()[0].crime = 0.2;
  below.apply_gdp_day();
  GSG_EXPECT(nearly_equal(below.regions()[0].gdp, 1000.025));
}

GSG_TEST(gdp_crime_above_default_lowers_gdp_vs_default) {
  // Same drivers; only crime differs. Higher crime → lower GDP.
  auto baseline = make_gdp_world(1000.0, 0.0, 0.5, 0.0, 0.0);
  auto high = make_gdp_world(1000.0, 0.0, 0.5, 0.0, 0.0);
  high.regions()[0].crime = 0.6;
  baseline.apply_gdp_day();
  high.apply_gdp_day();
  GSG_EXPECT(high.regions()[0].gdp < baseline.regions()[0].gdp);
  // crime=0.6 → penalty 0.0002 * 0.3 = 0.00006 → -0.06 → 1000.025 - 0.06
  GSG_EXPECT(nearly_equal(high.regions()[0].gdp, 999.965));
  GSG_EXPECT(nearly_equal(baseline.regions()[0].gdp, 1000.025));
}

GSG_TEST(gdp_crime_penalty_floored_at_zero) {
  // gdp already 0 stays 0 under high crime
  auto zero = make_gdp_world(0.0, 0.0, 0.5, 0.0, 0.0);
  zero.regions()[0].crime = 1.0;
  zero.apply_gdp_day();
  GSG_EXPECT(nearly_equal(zero.regions()[0].gdp, 0.0));

  // Positive GDP with crime penalty stays >= 0
  auto tiny = make_gdp_world(0.0001, 0.0, 0.5, 0.0, 0.0);
  tiny.regions()[0].crime = 1.0;
  tiny.apply_gdp_day();
  GSG_EXPECT(tiny.regions()[0].gdp >= 0.0);
  GSG_EXPECT(tiny.regions()[0].gdp < 0.0001);
}

GSG_TEST(gdp_high_unrest_extra_penalty_reduces_gdp) {
  // edu=0.5 → base edu +0.025; unrest=1 → base unrest -0.1; net base -0.075
  // unrest > 0.5 extra penalty = 0.0003 * 0.5 → -0.15
  // gdp 1000 → 1000 - 0.075 - 0.15 = 999.775; unrest itself unchanged
  auto world = make_gdp_world(1000.0, 0.0, 0.5, 0.0, 1.0);
  world.apply_gdp_day();
  GSG_EXPECT(nearly_equal(world.regions()[0].gdp, 999.775));
  GSG_EXPECT(nearly_equal(world.regions()[0].unrest, 1.0));
}

GSG_TEST(gdp_unrest_at_or_below_threshold_leaves_extra_penalty_off) {
  // unrest == 0.5 → no extra penalty; base rate = 0.000025 - 0.00005 = -0.000025
  auto at_threshold = make_gdp_world(1000.0, 0.0, 0.5, 0.0, 0.5);
  at_threshold.apply_gdp_day();
  GSG_EXPECT(nearly_equal(at_threshold.regions()[0].gdp, 999.975));
  GSG_EXPECT(nearly_equal(at_threshold.regions()[0].unrest, 0.5));

  // unrest below 0.5 → no extra penalty; base rate = 0.000025
  auto below = make_gdp_world(1000.0, 0.0, 0.5, 0.0, 0.0);
  below.apply_gdp_day();
  GSG_EXPECT(nearly_equal(below.regions()[0].gdp, 1000.025));
  GSG_EXPECT(nearly_equal(below.regions()[0].unrest, 0.0));
}

GSG_TEST(gdp_unrest_extra_penalty_floored_at_zero) {
  // gdp already 0 stays 0 under high unrest
  auto zero = make_gdp_world(0.0, 0.0, 0.5, 0.0, 1.0);
  zero.apply_gdp_day();
  GSG_EXPECT(nearly_equal(zero.regions()[0].gdp, 0.0));

  // Positive GDP with unrest extra penalty stays >= 0
  auto tiny = make_gdp_world(0.0001, 0.0, 0.5, 0.0, 1.0);
  tiny.apply_gdp_day();
  GSG_EXPECT(tiny.regions()[0].gdp >= 0.0);
  GSG_EXPECT(tiny.regions()[0].gdp < 0.0001);
}

GSG_TEST(gdp_optional_gsd_field) {
  const fs::path tmp = fs::temp_directory_path() / "gsg_gdp_test";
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
gdp = 2500
)";
  }
  const auto result = gsg::data::load_world((tmp / "countries.gsd").string(),
                                            (tmp / "regions.gsd").string());
  GSG_EXPECT(result.ok());
  GSG_EXPECT(result.world->regions[0].gdp.has_value());
  GSG_EXPECT(*result.world->regions[0].gdp == 2500.0);

  const auto world = gsg::WorldState::from_world_data(*result.world);
  GSG_EXPECT(nearly_equal(world.regions()[0].gdp, 2500.0));

  // Negative seed is clamped to 0 on load into live state
  {
    std::ofstream((tmp / "regions.gsd").string()) << R"(
[region]
id = aaa_cap
country = aaa
name = Capital
unrest = 0.0
gdp = -5
)";
  }
  const auto bad = gsg::data::load_world((tmp / "countries.gsd").string(),
                                         (tmp / "regions.gsd").string());
  GSG_EXPECT(!bad.ok());

  std::error_code ec;
  fs::remove_all(tmp, ec);
}

GSG_TEST(gdp_older_save_loads_with_default) {
  const std::string v22 = R"(GSGSAVE
version=22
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
region0_crime=0x1.3333333333333p-2
)";

  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, v22);
  GSG_EXPECT(nearly_equal(restored.world().regions()[0].gdp, 1000.0));

  const auto text = gsg::serialize_simulation(restored);
  GSG_EXPECT(text.find("version=44") != std::string::npos);
  GSG_EXPECT(text.find("gdp") != std::string::npos);
}

GSG_TEST(gdp_save_load_preserves_value) {
  gsg::Simulation original{};
  auto world = make_gdp_world(1750.0, 0.5, 0.4, 0.05, 0.1);
  original.world() = world;

  const auto text = gsg::serialize_simulation(original);
  GSG_EXPECT(text.find("version=44") != std::string::npos);

  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, text);
  GSG_EXPECT(restored == original);
  GSG_EXPECT(nearly_equal(restored.world().regions()[0].gdp, 1750.0));
}

namespace {

gsg::WorldState make_income_gdp_world(double gdp_a, double gdp_b) {
  gsg::WorldState world;
  gsg::CountryState country;
  country.id = "testland";
  country.name = "Testland";
  country.iso2 = "TL";
  country.capital_region = "test_a";
  country.treasury = 100.0;
  country.spending_level = gsg::EconomyParams::k_default_spending_level;
  country.tax_rate = gsg::EconomyParams::k_default_tax_rate;

  gsg::RegionState a;
  a.id = "test_a";
  a.country = "testland";
  a.name = "A";
  a.unrest = 0.10;
  a.baseline_unrest = 0.10;
  a.production = 10.0;
  a.gdp = gdp_a;

  gsg::RegionState b;
  b.id = "test_b";
  b.country = "testland";
  b.name = "B";
  b.unrest = 0.20;
  b.baseline_unrest = 0.20;
  b.production = 10.0;
  b.gdp = gdp_b;

  world.set_countries({country});
  world.set_regions({a, b});
  return world;
}

} // namespace

GSG_TEST(gdp_default_income_matches_prior_behavior) {
  // Same setup as economy_one_day_matches_documented_formula with default GDP:
  // base/income = 17; costs = 9 + army_upkeep 1 = 10; treasury = 107
  auto world = make_income_gdp_world(1000.0, 1000.0);
  world.apply_economy_day();
  GSG_EXPECT(nearly_equal(world.countries()[0].treasury, 107.0));
  GSG_EXPECT(nearly_equal(world.regions()[0].gdp, 1000.0));
  GSG_EXPECT(nearly_equal(world.regions()[1].gdp, 1000.0));
}

GSG_TEST(gdp_higher_raises_tax_income) {
  // national_gdp = 4000; scale = 2 → income = 34, costs = 20
  // treasury = 100 + 34 - 20 = 114
  auto world = make_income_gdp_world(2000.0, 2000.0);
  world.apply_economy_day();
  GSG_EXPECT(nearly_equal(world.countries()[0].treasury, 114.0));
  GSG_EXPECT(nearly_equal(world.regions()[0].gdp, 2000.0));
}

GSG_TEST(gdp_lower_lowers_tax_income) {
  // national_gdp = 1000; scale = 0.5 → income = 8.5, costs = 5
  // treasury = 100 + 8.5 - 5 = 103.5
  auto world = make_income_gdp_world(500.0, 500.0);
  world.apply_economy_day();
  GSG_EXPECT(nearly_equal(world.countries()[0].treasury, 103.5));
  GSG_EXPECT(nearly_equal(world.regions()[0].gdp, 500.0));
}

GSG_TEST(gdp_no_owned_regions_leaves_income_unchanged) {
  gsg::WorldState world;
  gsg::CountryState country;
  country.id = "empty";
  country.name = "Empty";
  country.iso2 = "EM";
  country.capital_region = "missing";
  country.treasury = 100.0;
  country.debt = 0.0;
  country.army_strength = 0.0;
  world.set_countries({country});
  world.set_regions({});

  world.apply_economy_day();
  // owned=0 → income stays 0 (no GDP scale); army 0 → costs 0 → treasury unchanged
  GSG_EXPECT(nearly_equal(world.countries()[0].treasury, 100.0));
  GSG_EXPECT(nearly_equal(world.countries()[0].debt, 0.0));
}
