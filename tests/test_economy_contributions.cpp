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

GSG_TEST(population_alone_does_not_scale_the_budget) {
  auto small = make_country(1000.0, 500000.0);
  auto large = make_country(1000.0, 2000000.0);
  small.apply_economy_day();
  large.apply_economy_day();
  const auto small_lines = gsg::make_period_contributions(small, "aaa");
  const auto large_lines = gsg::make_period_contributions(large, "aaa");
  const auto* small_upkeep = find_line(small_lines->treasury, "upkeep");
  const auto* large_upkeep = find_line(large_lines->treasury, "upkeep");
  const auto* small_tax = find_line(small_lines->treasury, "tax");
  const auto* large_tax = find_line(large_lines->treasury, "tax");
  GSG_EXPECT(nearly_equal(small_upkeep->amount, large_upkeep->amount));
  GSG_EXPECT(nearly_equal(small_tax->amount, large_tax->amount));
}

GSG_TEST(real_magnitudes_keep_income_and_costs_in_proportion) {
  // Tens of millions of people and trillions of GDP. Not a specific country.
  constexpr double k_pop = 5.0e7;
  constexpr double k_gdp = 2.0e12;
  auto world = make_country(k_gdp, k_pop);
  world.countries()[0].army_strength = 10.0;
  auto same_gdp_small_pop = make_country(k_gdp, 1.0e6);
  same_gdp_small_pop.countries()[0].army_strength = 10.0;

  world.apply_economy_day();
  same_gdp_small_pop.apply_economy_day();

  const auto lines = gsg::make_period_contributions(world, "aaa");
  const auto* tax = find_line(lines->treasury, "tax");
  GSG_EXPECT(tax != nullptr);
  double costs = 0.0;
  for (const auto& line : lines->treasury) {
    if (line.amount < 0.0) {
      costs += -line.amount;
    }
  }
  GSG_EXPECT(tax->amount > 0.0);
  GSG_EXPECT(costs > 0.0);
  // Default policy stays near the reference surplus (income about 10, costs about 5.5).
  GSG_EXPECT(costs < tax->amount);
  GSG_EXPECT(tax->amount < costs * 4.0);
  GSG_EXPECT(world.countries()[0].debt == 0.0);
  GSG_EXPECT(world.countries()[0].treasury > 100.0);

  const auto other = gsg::make_period_contributions(same_gdp_small_pop, "aaa");
  GSG_EXPECT(nearly_equal(find_line(other->treasury, "tax")->amount, tax->amount));
  GSG_EXPECT(nearly_equal(find_line(other->treasury, "upkeep")->amount,
                          find_line(lines->treasury, "upkeep")->amount));

  // gdp_scale = 2e12 / 1000 = 2e9. Reference one-region income at unrest 0 is 10.
  GSG_EXPECT(nearly_equal(tax->amount, 10.0 * (k_gdp / 1000.0)));
}

GSG_TEST(resource_spending_scales_with_population_and_production) {
  auto fed = make_country(1000.0, 5.0e7);
  auto idle = make_country(1000.0, 5.0e7);
  auto weak = make_country(1000.0, 5.0e7);
  fed.countries()[0].agriculture_spending = 1.0;
  fed.countries()[0].energy_spending = 1.0;
  fed.countries()[0].materials_spending = 1.0;
  weak.countries()[0].agriculture_spending = 1.0;
  weak.regions()[0].production = 0.0;
  const double food_before = fed.regions()[0].food;
  fed.apply_economy_day();
  idle.apply_economy_day();
  weak.apply_economy_day();

  const double daily =
      5.0e7 * gsg::EconomyParams::k_food_consumption_per_population;
  const double reference =
      gsg::EconomyParams::k_default_region_population *
      gsg::EconomyParams::k_food_consumption_per_population;
  const double expected = daily / reference; // prod factor 1 at reference infra
  GSG_EXPECT(nearly_equal(fed.regions()[0].food - food_before, expected));
  GSG_EXPECT(nearly_equal(fed.regions()[0].energy - idle.regions()[0].energy, expected));
  GSG_EXPECT(nearly_equal(fed.regions()[0].materials - idle.regions()[0].materials, expected));
  GSG_EXPECT(nearly_equal(weak.regions()[0].food, food_before));
  GSG_EXPECT(expected > 1.0);
}

GSG_TEST(shortage_cuts_gdp_and_is_recorded) {
  auto short_world = make_country(2.0e12, 5.0e7);
  auto stocked = make_country(2.0e12, 5.0e7);
  short_world.regions()[0].energy = 0.0;
  short_world.regions()[0].materials = 0.0;
  short_world.regions()[0].food = 0.0;
  short_world.regions()[0].production = 0.0;
  const double reserve =
      5.0e7 * gsg::EconomyParams::k_food_consumption_per_population *
      gsg::EconomyParams::k_resource_shortage_coverage_days;
  stocked.regions()[0].energy = reserve * 10.0;
  stocked.regions()[0].materials = reserve * 10.0;
  stocked.regions()[0].food = reserve * 10.0;
  stocked.countries()[0].agriculture_spending = 1.0;
  stocked.countries()[0].energy_spending = 1.0;
  stocked.countries()[0].materials_spending = 1.0;

  short_world.apply_resources_day();
  stocked.apply_economy_day();
  stocked.apply_resources_day();

  GSG_EXPECT(short_world.regions()[0].unrest > stocked.regions()[0].unrest);
  GSG_EXPECT(short_world.regions()[0].gdp < stocked.regions()[0].gdp);
  const auto lines = gsg::make_period_contributions(short_world, "aaa");
  const auto* energy = find_line(lines->gdp, "energy");
  const auto* materials = find_line(lines->gdp, "materials");
  GSG_EXPECT(energy != nullptr && energy->amount < 0.0);
  GSG_EXPECT(materials != nullptr && materials->amount < 0.0);
}

GSG_TEST(debt_and_empty_treasury_reduce_stability) {
  auto healthy = make_country(1000.0, gsg::EconomyParams::k_default_region_population);
  auto indebted = make_country(1000.0, gsg::EconomyParams::k_default_region_population);
  auto broke = make_country(1000.0, gsg::EconomyParams::k_default_region_population);
  healthy.regions()[0].unrest = 0.0;
  healthy.regions()[0].baseline_unrest = 0.0;
  indebted.regions()[0].unrest = 0.0;
  indebted.regions()[0].baseline_unrest = 0.0;
  indebted.countries()[0].debt = 2000.0; // debt/GDP = 2
  broke.regions()[0].unrest = 0.0;
  broke.regions()[0].baseline_unrest = 0.0;
  broke.countries()[0].treasury = 0.0;

  healthy.apply_stability_day();
  indebted.apply_stability_day();
  broke.apply_stability_day();
  healthy.apply_approval_day();
  indebted.apply_approval_day();
  broke.apply_approval_day();

  GSG_EXPECT(indebted.regions()[0].unrest > healthy.regions()[0].unrest);
  GSG_EXPECT(broke.regions()[0].unrest > healthy.regions()[0].unrest);
  GSG_EXPECT(indebted.countries()[0].approval < healthy.countries()[0].approval);
  GSG_EXPECT(broke.countries()[0].approval < healthy.countries()[0].approval);

  // Sustained debt pressure crosses the existing rebellion threshold. Debt
  // unrest now scales with the risk premium (debt/GDP 2 → 0.033), so it is a
  // slow push. At the premium cap (debt/GDP 10 → premium 0.15) it is at most
  // 0.0015 a day, which beats the daily stable recovery (0.001 a day) only by
  // 0.0005 a day, so the climb to the threshold takes about twelve days.
  indebted.countries()[0].debt = 10000.0;
  indebted.regions()[0].unrest = 0.745;
  indebted.regions()[0].baseline_unrest = 0.70;
  for (int day = 0; day < 12; ++day) {
    indebted.apply_stability_day();
    indebted.apply_rebellion_day();
  }
  GSG_EXPECT(indebted.regions()[0].unrest >= gsg::EconomyParams::k_rebellion_unrest_threshold);
  GSG_EXPECT(indebted.regions()[0].high_unrest_days > 0);
  GSG_EXPECT(!indebted.regions()[0].rebelling);

  // Debt reaches GDP through the risk premium: debt/GDP 2 raises the rate
  // above neutral, and the real rate gap cuts growth.
  indebted.apply_interest_rate_day();
  indebted.apply_gdp_day();
  const auto lines = gsg::make_period_contributions(indebted, "aaa");
  const auto* debt = find_line(lines->gdp, "debt");
  const auto* unrest = find_line(lines->gdp, "unrest");
  GSG_EXPECT(debt != nullptr && debt->amount < 0.0);
  GSG_EXPECT(unrest != nullptr && unrest->amount < 0.0);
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
  indebted.countries()[0].debt = 2000.0; // debt/GDP 2 → risk premium
  auto spending = make_country(1000.0, gsg::EconomyParams::k_default_region_population);
  spending.countries()[0].spending_level = 1.0;
  spending.countries()[0].education_investment = 1.0;
  calm.apply_interest_rate_day();
  indebted.apply_interest_rate_day();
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

GSG_TEST(calibrated_empty_treasury_recovers_unrest_toward_baseline) {
  // Economy stage 4: an empty treasury unsettles people only through the risk
  // premium. A calibrated country with no premium therefore recovers toward
  // its baseline. An uncalibrated country keeps the original rule: the raise
  // applies and nothing recovers while broke.
  auto calibrated = make_country(1000.0, gsg::EconomyParams::k_default_region_population);
  auto uncalibrated = make_country(1000.0, gsg::EconomyParams::k_default_region_population);
  for (auto* world : {&calibrated, &uncalibrated}) {
    world->regions()[0].unrest = 0.50;
    world->regions()[0].baseline_unrest = 0.10;
    world->countries()[0].treasury = 0.0;
    world->countries()[0].debt = 0.0;
  }
  calibrated.countries()[0].macro.revenue_scale = 1.0;

  calibrated.apply_stability_day();
  uncalibrated.apply_stability_day();

  GSG_EXPECT(calibrated.regions()[0].unrest < 0.50);
  GSG_EXPECT(uncalibrated.regions()[0].unrest > 0.50);
}
