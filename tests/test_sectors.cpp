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

gsg::WorldState make_sector_world() {
  gsg::WorldState world;
  gsg::CountryState country;
  country.id = "aaa";
  country.name = "Alpha";
  country.iso2 = "AA";
  country.capital_region = "aaa_cap";
  country.treasury = 100.0;

  gsg::RegionState region;
  region.id = "aaa_cap";
  region.country = "aaa";
  region.name = "Cap";
  region.unrest = 0.0;
  region.baseline_unrest = 0.0;
  region.infrastructure = 0.0;
  region.education = 0.5;
  region.healthcare = 0.5;
  region.unemployment = 0.0;
  region.crime = gsg::EconomyParams::k_default_crime;
  region.population = gsg::EconomyParams::k_default_region_population;
  region.food = 100.0;
  region.energy = 100.0;
  region.materials = 100.0;
  region.gdp = 1000.0;

  world.set_countries({country});
  world.set_regions({region});
  return world;
}

} // namespace

GSG_TEST(sector_output_defaults_split_gdp_without_changing_it) {
  auto world = make_sector_world();
  world.apply_gdp_day();
  const auto& region = world.regions()[0];
  // education 0.5 is the only non-zero driver: 1000 * 0.00005 * 0.5 = 0.025
  GSG_EXPECT(nearly_equal(region.gdp, 1000.025));
  GSG_EXPECT(nearly_equal(region.agriculture_output,
                          region.gdp * gsg::EconomyParams::k_sector_agriculture_share));
  GSG_EXPECT(nearly_equal(region.industry_output,
                          region.gdp * gsg::EconomyParams::k_sector_industry_share));
  GSG_EXPECT(nearly_equal(region.services_output,
                          region.gdp * gsg::EconomyParams::k_sector_services_share));
  GSG_EXPECT(nearly_equal(
      region.agriculture_output + region.industry_output + region.services_output,
      region.gdp));
  const auto lines = gsg::make_period_contributions(world, "aaa");
  GSG_EXPECT(find_line(lines->gdp, "sectors") == nullptr);
}

GSG_TEST(agriculture_spending_raises_agriculture_output_and_gdp) {
  auto baseline = make_sector_world();
  auto farming = make_sector_world();
  farming.countries()[0].agriculture_spending = 1.0;
  baseline.apply_gdp_day();
  farming.apply_gdp_day();

  const double sector_delta =
      1000.0 * gsg::EconomyParams::k_gdp_sector_rate *
      (gsg::EconomyParams::k_sector_agriculture_share *
       gsg::EconomyParams::k_sector_spend_weight);
  const double program_delta =
      1000.0 * gsg::EconomyParams::k_gdp_program_rate * (1.0 / 5.0);
  GSG_EXPECT(nearly_equal(farming.regions()[0].gdp - baseline.regions()[0].gdp,
                          sector_delta + program_delta));
  GSG_EXPECT(farming.regions()[0].agriculture_output >
             baseline.regions()[0].agriculture_output);
  GSG_EXPECT(farming.regions()[0].agriculture_output / farming.regions()[0].gdp >
             gsg::EconomyParams::k_sector_agriculture_share);

  const auto lines = gsg::make_period_contributions(farming, "aaa");
  const auto* sectors = find_line(lines->gdp, "sectors");
  GSG_EXPECT(sectors != nullptr);
  GSG_EXPECT(nearly_equal(sectors->amount, sector_delta));
}

GSG_TEST(empty_food_shifts_output_to_other_sectors_without_a_level_change) {
  auto stocked = make_sector_world();
  auto hungry = make_sector_world();
  hungry.regions()[0].food = 0.0;
  stocked.apply_gdp_day();
  hungry.apply_gdp_day();

  GSG_EXPECT(nearly_equal(hungry.regions()[0].gdp, stocked.regions()[0].gdp));
  GSG_EXPECT(nearly_equal(hungry.regions()[0].agriculture_output, 0.0));
  GSG_EXPECT(hungry.regions()[0].services_output > stocked.regions()[0].services_output);
  GSG_EXPECT(hungry.regions()[0].industry_output > stocked.regions()[0].industry_output);
  GSG_EXPECT(nearly_equal(hungry.regions()[0].agriculture_output +
                              hungry.regions()[0].industry_output +
                              hungry.regions()[0].services_output,
                          hungry.regions()[0].gdp));
}

GSG_TEST(industry_and_services_spending_move_their_shares) {
  auto industry = make_sector_world();
  industry.countries()[0].energy_spending = 1.0;
  industry.countries()[0].materials_spending = 1.0;
  auto services = make_sector_world();
  services.countries()[0].education_investment = 1.0;
  services.countries()[0].healthcare_investment = 1.0;
  services.countries()[0].research_spending = 1.0;
  industry.apply_gdp_day();
  services.apply_gdp_day();

  GSG_EXPECT(industry.regions()[0].industry_output / industry.regions()[0].gdp >
             gsg::EconomyParams::k_sector_industry_share);
  GSG_EXPECT(services.regions()[0].services_output / services.regions()[0].gdp >
             gsg::EconomyParams::k_sector_services_share);
  GSG_EXPECT(industry.regions()[0].gdp > 1000.025);
  GSG_EXPECT(services.regions()[0].gdp > 1000.025);
}

GSG_TEST(sector_output_same_inputs_match) {
  auto left = make_sector_world();
  auto right = make_sector_world();
  left.countries()[0].agriculture_spending = 0.4;
  right.countries()[0].agriculture_spending = 0.4;
  left.regions()[0].energy = 40.0;
  right.regions()[0].energy = 40.0;
  left.apply_gdp_day();
  right.apply_gdp_day();
  GSG_EXPECT(nearly_equal(left.regions()[0].agriculture_output,
                          right.regions()[0].agriculture_output));
  GSG_EXPECT(nearly_equal(left.regions()[0].industry_output,
                          right.regions()[0].industry_output));
  GSG_EXPECT(nearly_equal(left.regions()[0].services_output,
                          right.regions()[0].services_output));
  GSG_EXPECT(nearly_equal(left.regions()[0].gdp, right.regions()[0].gdp));
}

GSG_TEST(sector_output_is_not_saved) {
  gsg::Simulation original{};
  original.world() = make_sector_world();
  original.world().apply_gdp_day();
  GSG_EXPECT(original.world().regions()[0].agriculture_output > 0.0);

  const auto text = gsg::serialize_simulation(original);
  GSG_EXPECT(text.find("version=43") != std::string::npos);
  GSG_EXPECT(text.find("agriculture_output") == std::string::npos);
  GSG_EXPECT(text.find("industry_output") == std::string::npos);
  GSG_EXPECT(text.find("services_output") == std::string::npos);

  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, text);
  GSG_EXPECT(restored == original);
  GSG_EXPECT(nearly_equal(restored.world().regions()[0].gdp,
                          original.world().regions()[0].gdp));
  GSG_EXPECT(nearly_equal(restored.world().regions()[0].agriculture_output, 0.0));
  GSG_EXPECT(nearly_equal(restored.world().regions()[0].industry_output, 0.0));
  GSG_EXPECT(nearly_equal(restored.world().regions()[0].services_output, 0.0));
}

GSG_TEST(sector_report_sums_owned_regions) {
  auto world = make_sector_world();
  world.apply_gdp_day();
  const auto report = gsg::make_country_report(
      world, gsg::CalendarDate{2026, 1, 1}, "AA");
  GSG_EXPECT(report.has_value());
  GSG_EXPECT(nearly_equal(report->agriculture_output,
                          world.regions()[0].agriculture_output));
  GSG_EXPECT(nearly_equal(report->industry_output, world.regions()[0].industry_output));
  GSG_EXPECT(nearly_equal(report->services_output, world.regions()[0].services_output));
  const auto text = gsg::format_country_report(*report);
  GSG_EXPECT(text.find("agriculture_output=") != std::string::npos);
  GSG_EXPECT(text.find("industry_output=") != std::string::npos);
  GSG_EXPECT(text.find("services_output=") != std::string::npos);
}
