#include "gsg/sim/report.hpp"
#include "gsg/sim/save.hpp"
#include "gsg/sim/simulation.hpp"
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

gsg::WorldState make_revenue_world() {
  gsg::WorldState world;
  gsg::CountryState country;
  country.id = "aaa";
  country.name = "Alpha";
  country.iso2 = "AA";
  country.capital_region = "aaa_cap";
  country.treasury = 100.0;
  country.army_strength = 10.0;

  gsg::RegionState region;
  region.id = "aaa_cap";
  region.country = "aaa";
  region.name = "Cap";
  region.unrest = 0.0;
  region.baseline_unrest = 0.0;
  region.production = 10.0;
  region.infrastructure = gsg::EconomyParams::k_default_infrastructure;
  region.population = gsg::EconomyParams::k_default_region_population;
  region.gdp = gsg::EconomyParams::k_default_region_gdp;
  region.unemployment = gsg::EconomyParams::k_default_unemployment;

  world.set_countries({country});
  world.set_regions({region});
  return world;
}

} // namespace

GSG_TEST(revenue_at_the_anchor_sums_to_statutory_tax) {
  auto world = make_revenue_world();
  const double before = world.countries()[0].treasury;
  world.apply_economy_day();
  const auto& period = world.countries()[0].period;

  // Reference region, tax 0.5, unrest 0: statutory income is 10.
  GSG_EXPECT(nearly_equal(period.tax_income, 10.0));
  GSG_EXPECT(nearly_equal(period.income_tax, 5.0));
  GSG_EXPECT(nearly_equal(period.production_tax, 2.5));
  GSG_EXPECT(nearly_equal(period.consumption_tax, 2.5));
  GSG_EXPECT(nearly_equal(period.income_tax + period.production_tax + period.consumption_tax,
                          period.tax_income));
  GSG_EXPECT(nearly_equal(period.tax_base_loss, 0.0));
  // costs = upkeep 2 + public 1.5 + military 1 + army 1 = 5.5; interest 0.
  GSG_EXPECT(nearly_equal(period.budget_balance, 4.5));
  GSG_EXPECT(nearly_equal(world.countries()[0].treasury, before + period.budget_balance));

  const auto lines = gsg::make_period_contributions(world, "aaa");
  GSG_EXPECT(find_line(lines->treasury, "tax_base") == nullptr);
  GSG_EXPECT(nearly_equal(find_line(lines->treasury, "tax")->amount, 10.0));
}

GSG_TEST(unemployment_above_default_cuts_only_income_tax) {
  auto calm = make_revenue_world();
  auto idle = make_revenue_world();
  idle.regions()[0].unemployment = 1.0;
  calm.apply_economy_day();
  idle.apply_economy_day();

  const auto& base = calm.countries()[0].period;
  const auto& hit = idle.countries()[0].period;
  const double gap = 1.0 - gsg::EconomyParams::k_default_unemployment;
  const double yield = 1.0 - gsg::EconomyParams::k_revenue_unemployment_yield * gap;
  GSG_EXPECT(nearly_equal(hit.income_tax, base.income_tax * yield));
  GSG_EXPECT(nearly_equal(hit.production_tax, base.production_tax));
  GSG_EXPECT(nearly_equal(hit.consumption_tax, base.consumption_tax));
  GSG_EXPECT(nearly_equal(hit.tax_base_loss, base.income_tax - hit.income_tax));
  GSG_EXPECT(nearly_equal(hit.tax_income, base.tax_income));
  GSG_EXPECT(nearly_equal(calm.countries()[0].treasury - idle.countries()[0].treasury,
                          hit.tax_base_loss));
  GSG_EXPECT(hit.budget_balance < base.budget_balance);

  const auto lines = gsg::make_period_contributions(idle, "AA");
  const auto* loss = find_line(lines->treasury, "tax_base");
  GSG_EXPECT(loss != nullptr);
  GSG_EXPECT(nearly_equal(loss->amount, -hit.tax_base_loss));
}

GSG_TEST(unemployment_at_or_below_default_does_not_cut_tax) {
  auto at_default = make_revenue_world();
  auto below = make_revenue_world();
  below.regions()[0].unemployment = 0.0;
  at_default.apply_economy_day();
  below.apply_economy_day();
  GSG_EXPECT(nearly_equal(at_default.countries()[0].period.tax_base_loss, 0.0));
  GSG_EXPECT(nearly_equal(below.countries()[0].period.tax_base_loss, 0.0));
  GSG_EXPECT(nearly_equal(at_default.countries()[0].treasury, below.countries()[0].treasury));
  GSG_EXPECT(nearly_equal(at_default.countries()[0].period.income_tax,
                          below.countries()[0].period.income_tax));
}

GSG_TEST(domestic_prices_above_one_cut_only_consumption_tax) {
  auto calm = make_revenue_world();
  auto dear = make_revenue_world();
  dear.countries()[0].domestic_food_price = 2.0;
  dear.countries()[0].domestic_energy_price = 2.0;
  dear.countries()[0].domestic_materials_price = 2.0;
  auto cheap = make_revenue_world();
  cheap.countries()[0].domestic_food_price = 0.5;
  cheap.countries()[0].domestic_energy_price = 0.5;
  cheap.countries()[0].domestic_materials_price = 0.5;

  calm.apply_economy_day();
  dear.apply_economy_day();
  cheap.apply_economy_day();

  const auto& base = calm.countries()[0].period;
  const auto& hit = dear.countries()[0].period;
  const double yield = 1.0 - gsg::EconomyParams::k_revenue_price_yield * 1.0;
  GSG_EXPECT(nearly_equal(hit.consumption_tax, base.consumption_tax * yield));
  GSG_EXPECT(nearly_equal(hit.income_tax, base.income_tax));
  GSG_EXPECT(nearly_equal(hit.production_tax, base.production_tax));
  GSG_EXPECT(nearly_equal(hit.tax_base_loss, base.consumption_tax - hit.consumption_tax));
  GSG_EXPECT(nearly_equal(calm.countries()[0].treasury - dear.countries()[0].treasury,
                          hit.tax_base_loss));
  GSG_EXPECT(nearly_equal(cheap.countries()[0].period.tax_base_loss, 0.0));
  GSG_EXPECT(nearly_equal(cheap.countries()[0].treasury, calm.countries()[0].treasury));
}

GSG_TEST(budget_balance_counts_interest_charged_not_repayment) {
  auto world = make_revenue_world();
  world.countries()[0].treasury = 0.0;
  world.countries()[0].army_strength = 0.0;
  world.regions()[0].production = 0.0;
  world.apply_economy_day();
  const auto& country = world.countries()[0];
  GSG_EXPECT(country.period.budget_balance < 0.0);
  GSG_EXPECT(nearly_equal(country.period.budget_balance,
                          -country.period.upkeep - country.period.public_spending -
                              country.period.military_spending - country.last_debt_interest));
  GSG_EXPECT(country.last_debt_interest > 0.0);
  GSG_EXPECT(nearly_equal(country.treasury, 0.0));
}

GSG_TEST(revenue_same_inputs_match) {
  auto left = make_revenue_world();
  auto right = make_revenue_world();
  left.regions()[0].unemployment = 0.2;
  right.regions()[0].unemployment = 0.2;
  left.countries()[0].domestic_food_price = 1.4;
  right.countries()[0].domestic_food_price = 1.4;
  left.apply_economy_day();
  right.apply_economy_day();
  GSG_EXPECT(nearly_equal(left.countries()[0].period.income_tax,
                          right.countries()[0].period.income_tax));
  GSG_EXPECT(nearly_equal(left.countries()[0].period.consumption_tax,
                          right.countries()[0].period.consumption_tax));
  GSG_EXPECT(nearly_equal(left.countries()[0].period.budget_balance,
                          right.countries()[0].period.budget_balance));
  GSG_EXPECT(nearly_equal(left.countries()[0].treasury, right.countries()[0].treasury));
}

GSG_TEST(revenue_is_not_saved) {
  gsg::Simulation original{};
  original.world() = make_revenue_world();
  original.world().regions()[0].unemployment = 0.4;
  original.world().apply_economy_day();
  GSG_EXPECT(original.world().countries()[0].period.tax_base_loss > 0.0);
  GSG_EXPECT(original.world().countries()[0].period.budget_balance != 0.0);

  const auto text = gsg::serialize_simulation(original);
  GSG_EXPECT(text.find("version=52") != std::string::npos);
  GSG_EXPECT(text.find("income_tax") == std::string::npos);
  GSG_EXPECT(text.find("production_tax") == std::string::npos);
  GSG_EXPECT(text.find("consumption_tax") == std::string::npos);
  GSG_EXPECT(text.find("budget_balance") == std::string::npos);
  GSG_EXPECT(text.find("tax_base") == std::string::npos);

  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, text);
  GSG_EXPECT(restored == original);
  GSG_EXPECT(nearly_equal(restored.world().countries()[0].treasury,
                          original.world().countries()[0].treasury));
  GSG_EXPECT(nearly_equal(restored.world().countries()[0].period.income_tax, 0.0));
  GSG_EXPECT(nearly_equal(restored.world().countries()[0].period.budget_balance, 0.0));
}

GSG_TEST(revenue_report_shows_the_split_and_balance) {
  auto world = make_revenue_world();
  world.regions()[0].unemployment = 0.25;
  world.apply_economy_day();
  const auto report = gsg::make_country_report(world, gsg::CalendarDate{2026, 1, 1}, "AA");
  GSG_EXPECT(report.has_value());
  const auto& period = world.countries()[0].period;
  GSG_EXPECT(nearly_equal(report->income_tax, period.income_tax));
  GSG_EXPECT(nearly_equal(report->production_tax, period.production_tax));
  GSG_EXPECT(nearly_equal(report->consumption_tax, period.consumption_tax));
  GSG_EXPECT(nearly_equal(report->budget_balance, period.budget_balance));
  GSG_EXPECT(report->income_tax > 0.0);
  GSG_EXPECT(report->income_tax < report->production_tax + report->consumption_tax);
  const auto text = gsg::format_country_report(*report);
  GSG_EXPECT(text.find("income_tax=") != std::string::npos);
  GSG_EXPECT(text.find("production_tax=") != std::string::npos);
  GSG_EXPECT(text.find("consumption_tax=") != std::string::npos);
  GSG_EXPECT(text.find("budget_balance=") != std::string::npos);
}
