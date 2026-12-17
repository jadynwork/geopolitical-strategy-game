#include "gsg/sim/report.hpp"
#include "gsg/sim/world_state.hpp"
#include "test_harness.hpp"

#include <cmath>
#include <string>

namespace {

[[nodiscard]] bool nearly_equal(double a, double b, double eps = 1e-9) {
  return std::fabs(a - b) < eps;
}

[[nodiscard]] const gsg::ContributionLine* find_line(
    const std::vector<gsg::ContributionLine>& lines, const char* key) {
  for (const auto& line : lines) {
    if (line.key == key) {
      return &line;
    }
  }
  return nullptr;
}

gsg::WorldState make_world() {
  gsg::WorldState world;
  gsg::CountryState country;
  country.id = "aaa";
  country.name = "Alpha";
  country.iso2 = "AA";
  country.capital_region = "aaa_cap";
  country.treasury = 100.0;
  country.army_strength = gsg::EconomyParams::k_placeholder_initial_army_strength;

  gsg::RegionState region;
  region.id = "aaa_cap";
  region.country = "aaa";
  region.name = "Cap";
  region.unrest = 0.0;
  region.baseline_unrest = 0.0;
  region.production = gsg::EconomyParams::k_placeholder_region_production;
  region.infrastructure = gsg::EconomyParams::k_default_infrastructure;
  region.population = gsg::EconomyParams::k_default_region_population;
  region.gdp = gsg::EconomyParams::k_default_region_gdp;
  region.education = 0.5;
  region.healthcare = 0.5;
  region.unemployment = gsg::EconomyParams::k_default_unemployment;
  region.crime = gsg::EconomyParams::k_default_crime;

  world.set_countries({country});
  world.set_regions({region});
  return world;
}

} // namespace

GSG_TEST(trend_growth_is_zero_at_default_sliders) {
  auto economy = make_world();
  economy.apply_economy_day();
  // Default policy posts a surplus. The trend uses the gap from that surplus,
  // so the surplus itself does not add growth.
  GSG_EXPECT(nearly_equal(economy.countries()[0].period.fiscal_gap, 0.0));
  GSG_EXPECT(economy.countries()[0].period.budget_balance > 0.0);
  economy.apply_gdp_day();

  GSG_EXPECT(nearly_equal(economy.countries()[0].period.gdp_trend, 0.0));
  const auto lines = gsg::make_period_contributions(economy, "aaa");
  GSG_EXPECT(find_line(lines->gdp, "trend") == nullptr);
}

GSG_TEST(trend_growth_rises_with_research_education_and_infrastructure) {
  auto world = make_world();
  world.countries()[0].research_spending = 1.0;
  world.countries()[0].education_investment = 1.0;
  world.countries()[0].infrastructure_investment = 1.0;
  world.apply_gdp_day();

  const double expected =
      gsg::EconomyParams::k_default_region_gdp * gsg::EconomyParams::k_gdp_trend_investment;
  const auto lines = gsg::make_period_contributions(world, "aaa");
  const auto* trend = find_line(lines->gdp, "trend");
  GSG_EXPECT(trend != nullptr);
  GSG_EXPECT(nearly_equal(trend->amount, expected));
  GSG_EXPECT(expected <
             gsg::EconomyParams::k_default_region_gdp * gsg::EconomyParams::k_gdp_trend_cap);
}

GSG_TEST(financed_research_reduces_the_trend_but_stays_deterministic) {
  auto left = make_world();
  auto right = make_world();
  left.countries()[0].research_spending = 1.0;
  right.countries()[0].research_spending = 1.0;
  left.apply_economy_day();
  right.apply_economy_day();
  GSG_EXPECT(left.countries()[0].period.fiscal_gap < 0.0);
  GSG_EXPECT(nearly_equal(left.countries()[0].period.fiscal_gap,
                          right.countries()[0].period.fiscal_gap));

  const double investment = 1.0 / 3.0;
  const double fiscal =
      left.countries()[0].period.fiscal_gap / gsg::EconomyParams::k_default_region_gdp;
  const double rate = gsg::EconomyParams::k_gdp_trend_investment * investment +
                      gsg::EconomyParams::k_gdp_trend_fiscal * fiscal;
  GSG_EXPECT(rate < 0.0);
  GSG_EXPECT(rate > -gsg::EconomyParams::k_gdp_trend_cap);

  left.apply_gdp_day();
  right.apply_gdp_day();
  const double expected = gsg::EconomyParams::k_default_region_gdp * rate;
  const auto lines = gsg::make_period_contributions(left, "aaa");
  GSG_EXPECT(nearly_equal(find_line(lines->gdp, "trend")->amount, expected));
  GSG_EXPECT(nearly_equal(left.regions()[0].gdp, right.regions()[0].gdp));
}

GSG_TEST(surplus_raises_trend_and_deficit_lowers_it_within_the_cap) {
  auto surplus = make_world();
  auto deficit = make_world();
  surplus.countries()[0].tax_rate = 1.0;
  deficit.countries()[0].tax_rate = 0.0;
  surplus.apply_economy_day();
  deficit.apply_economy_day();
  GSG_EXPECT(surplus.countries()[0].period.fiscal_gap > 0.0);
  GSG_EXPECT(deficit.countries()[0].period.fiscal_gap < 0.0);

  surplus.apply_gdp_day();
  deficit.apply_gdp_day();
  const double cap =
      gsg::EconomyParams::k_default_region_gdp * gsg::EconomyParams::k_gdp_trend_cap;
  const auto surplus_lines = gsg::make_period_contributions(surplus, "aaa");
  const auto deficit_lines = gsg::make_period_contributions(deficit, "aaa");
  GSG_EXPECT(nearly_equal(find_line(surplus_lines->gdp, "trend")->amount, cap));
  GSG_EXPECT(nearly_equal(find_line(deficit_lines->gdp, "trend")->amount, -cap));
}

GSG_TEST(debt_load_lowers_trend_growth_and_the_cap_holds) {
  auto mild = make_world();
  auto heavy = make_world();
  mild.countries()[0].debt = gsg::EconomyParams::k_default_region_gdp;
  heavy.countries()[0].debt = gsg::EconomyParams::k_default_region_gdp * 100.0;
  mild.apply_gdp_day();
  heavy.apply_gdp_day();

  // Debt/GDP 1.0: only the part above the sustainable ratio counts (D-005).
  const double mild_rate = -gsg::EconomyParams::k_gdp_trend_debt *
                           (1.0 - gsg::EconomyParams::k_debt_sustainable_ratio);
  const auto mild_lines = gsg::make_period_contributions(mild, "aaa");
  const auto heavy_lines = gsg::make_period_contributions(heavy, "aaa");
  GSG_EXPECT(nearly_equal(find_line(mild_lines->gdp, "trend")->amount,
                          gsg::EconomyParams::k_default_region_gdp * mild_rate));
  GSG_EXPECT(find_line(mild_lines->gdp, "debt")->amount < 0.0);
  GSG_EXPECT(nearly_equal(find_line(heavy_lines->gdp, "trend")->amount,
                          -gsg::EconomyParams::k_default_region_gdp *
                              gsg::EconomyParams::k_gdp_trend_cap));
  GSG_EXPECT(heavy.regions()[0].gdp >= 0.0);
  GSG_EXPECT(mild.regions()[0].gdp > heavy.regions()[0].gdp);
}
