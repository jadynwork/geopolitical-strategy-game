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

gsg::WorldState make_goods_world(double food, double energy, double materials) {
  gsg::WorldState world;
  gsg::CountryState country;
  country.id = "aaa";
  country.name = "Alpha";
  country.iso2 = "AA";
  country.capital_region = "aaa_cap";
  country.treasury = 100.0;
  country.army_strength = 0.0;

  gsg::RegionState region;
  region.id = "aaa_cap";
  region.country = "aaa";
  region.name = "Cap";
  region.population = gsg::EconomyParams::k_default_region_population;
  region.production = 0.0;
  region.gdp = 1000.0;
  region.food = food;
  region.energy = energy;
  region.materials = materials;

  world.set_countries({country});
  world.set_regions({region});
  return world;
}

[[nodiscard]] double reserve_of(double population) {
  return population * gsg::EconomyParams::k_food_consumption_per_population *
         gsg::EconomyParams::k_resource_shortage_coverage_days;
}

} // namespace

GSG_TEST(goods_trade_is_zero_when_stocks_sit_on_the_reserve) {
  const double reserve = reserve_of(gsg::EconomyParams::k_default_region_population);
  auto world = make_goods_world(reserve, reserve, reserve);
  const double treasury = world.countries()[0].treasury;
  world.apply_resource_gdp_penalties_day();

  GSG_EXPECT(nearly_equal(world.countries()[0].goods_exports, 0.0));
  GSG_EXPECT(nearly_equal(world.countries()[0].goods_imports, 0.0));
  GSG_EXPECT(nearly_equal(world.countries()[0].treasury, treasury));
  GSG_EXPECT(nearly_equal(world.countries()[0].debt, 0.0));
  GSG_EXPECT(nearly_equal(world.regions()[0].gdp, 1000.0));
  GSG_EXPECT(nearly_equal(world.regions()[0].agriculture_output +
                              world.regions()[0].industry_output +
                              world.regions()[0].services_output,
                          world.regions()[0].gdp));
  const auto lines = gsg::make_period_contributions(world, "aaa");
  GSG_EXPECT(find_line(lines->treasury, "net_exports") == nullptr);
  GSG_EXPECT(find_line(lines->gdp, "net_exports") == nullptr);
}

GSG_TEST(food_surplus_exports_scale_with_agriculture_output) {
  const double reserve = reserve_of(gsg::EconomyParams::k_default_region_population);
  auto plain = make_goods_world(reserve * 10.0, reserve, reserve);
  auto farming = make_goods_world(reserve * 10.0, reserve, reserve);
  farming.countries()[0].agriculture_spending = 1.0;
  plain.apply_resource_gdp_penalties_day();
  farming.apply_resource_gdp_penalties_day();

  GSG_EXPECT(plain.countries()[0].goods_exports > 0.0);
  GSG_EXPECT(nearly_equal(plain.countries()[0].goods_imports, 0.0));
  GSG_EXPECT(farming.regions()[0].agriculture_output > plain.regions()[0].agriculture_output);
  GSG_EXPECT(farming.countries()[0].goods_exports > plain.countries()[0].goods_exports);

  const double rate = gsg::EconomyParams::k_net_export_rate;
  const double net = plain.countries()[0].goods_exports - plain.countries()[0].goods_imports;
  GSG_EXPECT(nearly_equal(plain.countries()[0].period.gdp_net_exports, rate * net));
  GSG_EXPECT(nearly_equal(plain.countries()[0].period.net_exports, rate * net));
  GSG_EXPECT(nearly_equal(plain.countries()[0].treasury, 100.0 + rate * net));
  GSG_EXPECT(plain.regions()[0].gdp > 1000.0);

  const auto probe = gsg::region_goods_trade(plain.regions()[0], &plain.countries()[0]);
  // Volumes were measured on pre-adjustment output, then GDP was rewritten.
  GSG_EXPECT(probe.exports > 0.0);
}

GSG_TEST(food_shortage_imports_even_when_agriculture_output_is_zero) {
  const double reserve = reserve_of(gsg::EconomyParams::k_default_region_population);
  auto world = make_goods_world(0.0, reserve, reserve);
  const double treasury = world.countries()[0].treasury;
  world.apply_resource_gdp_penalties_day();

  GSG_EXPECT(nearly_equal(world.regions()[0].agriculture_output, 0.0));
  GSG_EXPECT(world.countries()[0].goods_imports > 0.0);
  GSG_EXPECT(nearly_equal(world.countries()[0].goods_exports, 0.0));
  const double rate = gsg::EconomyParams::k_net_export_rate;
  const double net = -world.countries()[0].goods_imports;
  GSG_EXPECT(nearly_equal(world.countries()[0].period.gdp_net_exports, rate * net));
  GSG_EXPECT(nearly_equal(world.countries()[0].treasury, treasury + rate * net));
  GSG_EXPECT(world.regions()[0].gdp < 1000.0);
}

GSG_TEST(unpaid_goods_imports_become_debt) {
  const double reserve = reserve_of(gsg::EconomyParams::k_default_region_population);
  auto world = make_goods_world(0.0, reserve, reserve);
  world.countries()[0].treasury = 0.0;
  world.apply_resource_gdp_penalties_day();

  const double bill =
      gsg::EconomyParams::k_net_export_rate * world.countries()[0].goods_imports;
  GSG_EXPECT(bill > 0.0);
  GSG_EXPECT(nearly_equal(world.countries()[0].treasury, 0.0));
  GSG_EXPECT(nearly_equal(world.countries()[0].debt, bill));
  GSG_EXPECT(nearly_equal(world.countries()[0].period.net_exports_borrowing, bill));
  const auto lines = gsg::make_period_contributions(world, "AA");
  const auto* borrowed = find_line(lines->debt, "net_exports");
  GSG_EXPECT(borrowed != nullptr);
  GSG_EXPECT(nearly_equal(borrowed->amount, bill));
}

GSG_TEST(rebelling_region_does_not_trade_goods) {
  const double reserve = reserve_of(gsg::EconomyParams::k_default_region_population);
  auto world = make_goods_world(reserve * 10.0, reserve, reserve);
  world.regions()[0].rebelling = true;
  const double treasury = world.countries()[0].treasury;
  world.apply_resource_gdp_penalties_day();
  GSG_EXPECT(nearly_equal(world.countries()[0].goods_exports, 0.0));
  GSG_EXPECT(nearly_equal(world.countries()[0].goods_imports, 0.0));
  GSG_EXPECT(nearly_equal(world.countries()[0].treasury, treasury));
}

GSG_TEST(goods_trade_same_inputs_match) {
  const double reserve = reserve_of(gsg::EconomyParams::k_default_region_population);
  auto left = make_goods_world(reserve * 4.0, reserve * 0.25, reserve);
  auto right = make_goods_world(reserve * 4.0, reserve * 0.25, reserve);
  left.countries()[0].energy_spending = 0.5;
  right.countries()[0].energy_spending = 0.5;
  left.apply_resource_gdp_penalties_day();
  right.apply_resource_gdp_penalties_day();
  GSG_EXPECT(nearly_equal(left.countries()[0].goods_exports, right.countries()[0].goods_exports));
  GSG_EXPECT(nearly_equal(left.countries()[0].goods_imports, right.countries()[0].goods_imports));
  GSG_EXPECT(nearly_equal(left.regions()[0].gdp, right.regions()[0].gdp));
  GSG_EXPECT(nearly_equal(left.countries()[0].treasury, right.countries()[0].treasury));
}

GSG_TEST(goods_trade_is_not_saved) {
  const double reserve = reserve_of(gsg::EconomyParams::k_default_region_population);
  gsg::Simulation original{};
  original.world() = make_goods_world(reserve * 10.0, reserve, reserve);
  original.world().apply_resource_gdp_penalties_day();
  GSG_EXPECT(original.world().countries()[0].goods_exports > 0.0);

  const auto text = gsg::serialize_simulation(original);
  GSG_EXPECT(text.find("version=45") != std::string::npos);
  GSG_EXPECT(text.find("goods_exports") == std::string::npos);
  GSG_EXPECT(text.find("goods_imports") == std::string::npos);
  GSG_EXPECT(text.find("net_exports") == std::string::npos);

  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, text);
  GSG_EXPECT(restored == original);
  GSG_EXPECT(nearly_equal(restored.world().regions()[0].gdp,
                          original.world().regions()[0].gdp));
  GSG_EXPECT(nearly_equal(restored.world().countries()[0].treasury,
                          original.world().countries()[0].treasury));
  GSG_EXPECT(nearly_equal(restored.world().countries()[0].goods_exports, 0.0));
  GSG_EXPECT(nearly_equal(restored.world().countries()[0].goods_imports, 0.0));
}

GSG_TEST(goods_trade_report_shows_the_balance) {
  const double reserve = reserve_of(gsg::EconomyParams::k_default_region_population);
  auto world = make_goods_world(reserve * 10.0, reserve, reserve);
  world.apply_resource_gdp_penalties_day();
  const auto report =
      gsg::make_country_report(world, gsg::CalendarDate{2026, 1, 1}, "AA");
  GSG_EXPECT(report.has_value());
  GSG_EXPECT(nearly_equal(report->goods_exports, world.countries()[0].goods_exports));
  GSG_EXPECT(nearly_equal(report->goods_imports, world.countries()[0].goods_imports));
  GSG_EXPECT(nearly_equal(report->net_exports, report->goods_exports - report->goods_imports));
  GSG_EXPECT(report->net_exports > 0.0);
  const auto text = gsg::format_country_report(*report);
  GSG_EXPECT(text.find("goods_exports=") != std::string::npos);
  GSG_EXPECT(text.find("goods_imports=") != std::string::npos);
  GSG_EXPECT(text.find("net_exports=") != std::string::npos);
  GSG_EXPECT(text.find("trade_balance=") != std::string::npos);
}
