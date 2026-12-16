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

gsg::WorldState make_country(double gdp, double population, double treasury = 100.0) {
  gsg::WorldState world;
  gsg::CountryState country;
  country.id = "aaa";
  country.name = "Alpha";
  country.iso2 = "AA";
  country.capital_region = "aaa_cap";
  country.treasury = treasury;
  country.army_strength = 0.0;

  gsg::RegionState region;
  region.id = "aaa_cap";
  region.country = "aaa";
  region.name = "Cap";
  region.unrest = 0.0;
  region.baseline_unrest = 0.0;
  region.production = 10.0;
  region.infrastructure = gsg::EconomyParams::k_default_infrastructure;
  region.population = population;
  region.gdp = gdp;
  region.education = 0.5;
  region.healthcare = 0.5;
  region.unemployment = 0.0;
  region.crime = gsg::EconomyParams::k_default_crime;

  world.set_countries({country});
  world.set_regions({region});
  return world;
}

} // namespace

GSG_TEST(period_contributions_empty_before_a_day) {
  auto world = make_country(1000.0, gsg::EconomyParams::k_default_region_population);
  const auto lines = gsg::make_period_contributions(world, "aaa");
  GSG_EXPECT(lines.has_value());
  GSG_EXPECT(lines->treasury.empty());
  GSG_EXPECT(lines->debt.empty());
  GSG_EXPECT(lines->gdp.empty());
  GSG_EXPECT(!gsg::make_period_contributions(world, "ZZ"));
}

GSG_TEST(period_contributions_match_treasury_change) {
  auto world = make_country(1000.0, gsg::EconomyParams::k_default_region_population);
  const double before = world.countries()[0].treasury;
  world.apply_economy_day();
  const auto lines = gsg::make_period_contributions(world, "AA");
  GSG_EXPECT(lines.has_value());
  double sum = 0.0;
  for (const auto& line : lines->treasury) {
    sum += line.amount;
  }
  GSG_EXPECT(nearly_equal(sum, world.countries()[0].treasury - before));
  const auto* tax = find_line(lines->treasury, "tax");
  const auto* upkeep = find_line(lines->treasury, "upkeep");
  const auto* army = find_line(lines->treasury, "army_upkeep");
  GSG_EXPECT(tax != nullptr);
  GSG_EXPECT(tax->amount > 0.0);
  GSG_EXPECT(upkeep != nullptr);
  GSG_EXPECT(upkeep->amount < 0.0);
  GSG_EXPECT(army == nullptr);
  GSG_EXPECT(lines->debt.empty());
}

GSG_TEST(larger_gdp_raises_budget_with_income) {
  auto small = make_country(1000.0, gsg::EconomyParams::k_default_region_population);
  auto large = make_country(2000.0, gsg::EconomyParams::k_default_region_population);
  small.apply_economy_day();
  large.apply_economy_day();
  const auto small_lines = gsg::make_period_contributions(small, "aaa");
  const auto large_lines = gsg::make_period_contributions(large, "aaa");
  const auto* small_tax = find_line(small_lines->treasury, "tax");
  const auto* large_tax = find_line(large_lines->treasury, "tax");
  const auto* small_spend = find_line(small_lines->treasury, "public_spending");
  const auto* large_spend = find_line(large_lines->treasury, "public_spending");
  GSG_EXPECT(large_tax->amount > small_tax->amount);
  GSG_EXPECT(large_spend->amount < small_spend->amount);
  GSG_EXPECT(nearly_equal(large_tax->amount, small_tax->amount * 2.0));
  GSG_EXPECT(nearly_equal(large_spend->amount, small_spend->amount * 2.0));
}

GSG_TEST(larger_population_scales_budget) {
  auto small = make_country(1000.0, 500000.0);
  auto large = make_country(1000.0, 2000000.0);
  small.apply_economy_day();
  large.apply_economy_day();
  const auto small_lines = gsg::make_period_contributions(small, "aaa");
  const auto large_lines = gsg::make_period_contributions(large, "aaa");
  const auto* small_upkeep = find_line(small_lines->treasury, "upkeep");
  const auto* large_upkeep = find_line(large_lines->treasury, "upkeep");
  GSG_EXPECT(std::fabs(large_upkeep->amount) > std::fabs(small_upkeep->amount));
}

GSG_TEST(borrowing_is_a_debt_contribution) {
  auto world = make_country(1000.0, gsg::EconomyParams::k_default_region_population, 0.0);
  world.countries()[0].tax_rate = 0.0;
  world.regions()[0].production = 0.0;
  world.apply_economy_day();
  GSG_EXPECT(nearly_equal(world.countries()[0].treasury, 0.0));
  GSG_EXPECT(world.countries()[0].debt > 0.0);
  const auto lines = gsg::make_period_contributions(world, "aaa");
  const auto* borrowing = find_line(lines->debt, "borrowing");
  const auto* interest = find_line(lines->debt, "interest");
  GSG_EXPECT(borrowing != nullptr);
  GSG_EXPECT(interest != nullptr);
  GSG_EXPECT(nearly_equal(borrowing->amount + interest->amount, world.countries()[0].debt));
  double treasury_sum = 0.0;
  for (const auto& line : lines->treasury) {
    treasury_sum += line.amount;
  }
  GSG_EXPECT(nearly_equal(treasury_sum, 0.0));
}

GSG_TEST(higher_tax_reduces_gdp_versus_lower_tax) {
  auto low = make_country(1000.0, gsg::EconomyParams::k_default_region_population);
  auto high = make_country(1000.0, gsg::EconomyParams::k_default_region_population);
  low.countries()[0].tax_rate = 0.25;
  high.countries()[0].tax_rate = 0.75;
  low.apply_gdp_day();
  high.apply_gdp_day();
  GSG_EXPECT(high.regions()[0].gdp < low.regions()[0].gdp);
  const auto lines = gsg::make_period_contributions(high, "aaa");
  const auto* tax = find_line(lines->gdp, "tax");
  GSG_EXPECT(tax != nullptr);
  GSG_EXPECT(tax->amount < 0.0);
  const auto low_lines = gsg::make_period_contributions(low, "aaa");
  GSG_EXPECT(find_line(low_lines->gdp, "tax") == nullptr);
}

GSG_TEST(debt_and_spending_move_gdp) {
  auto calm = make_country(1000.0, gsg::EconomyParams::k_default_region_population);
  auto indebted = make_country(1000.0, gsg::EconomyParams::k_default_region_population);
  indebted.countries()[0].debt = 1000.0;
  auto spending = make_country(1000.0, gsg::EconomyParams::k_default_region_population);
  spending.countries()[0].spending_level = 1.0;
  spending.countries()[0].education_investment = 1.0;
  calm.apply_gdp_day();
  indebted.apply_gdp_day();
  spending.apply_gdp_day();
  GSG_EXPECT(indebted.regions()[0].gdp < calm.regions()[0].gdp);
  GSG_EXPECT(spending.regions()[0].gdp > calm.regions()[0].gdp);
  const auto debt_lines = gsg::make_period_contributions(indebted, "aaa");
  const auto spend_lines = gsg::make_period_contributions(spending, "aaa");
  GSG_EXPECT(find_line(debt_lines->gdp, "debt")->amount < 0.0);
  GSG_EXPECT(find_line(spend_lines->gdp, "public_spending")->amount > 0.0);
  GSG_EXPECT(find_line(spend_lines->gdp, "programs")->amount > 0.0);
}

GSG_TEST(period_contributions_are_deterministic) {
  auto a = make_country(1500.0, 1250000.0);
  auto b = make_country(1500.0, 1250000.0);
  a.countries()[0].tax_rate = 0.7;
  b.countries()[0].tax_rate = 0.7;
  a.apply_economy_day();
  b.apply_economy_day();
  a.apply_gdp_day();
  b.apply_gdp_day();
  const auto left = gsg::make_period_contributions(a, "aaa");
  const auto right = gsg::make_period_contributions(b, "aaa");
  GSG_EXPECT(left->treasury.size() == right->treasury.size());
  GSG_EXPECT(left->gdp.size() == right->gdp.size());
  for (std::size_t i = 0; i < left->treasury.size(); ++i) {
    GSG_EXPECT(left->treasury[i].key == right->treasury[i].key);
    GSG_EXPECT(nearly_equal(left->treasury[i].amount, right->treasury[i].amount));
  }
  for (std::size_t i = 0; i < left->gdp.size(); ++i) {
    GSG_EXPECT(left->gdp[i].key == right->gdp[i].key);
    GSG_EXPECT(nearly_equal(left->gdp[i].amount, right->gdp[i].amount));
  }
  GSG_EXPECT(nearly_equal(a.regions()[0].gdp, b.regions()[0].gdp));
  GSG_EXPECT(nearly_equal(a.countries()[0].treasury, b.countries()[0].treasury));
}
