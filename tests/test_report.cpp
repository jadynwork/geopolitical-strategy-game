#include "gsg/data/loader.hpp"
#include "gsg/sim/report.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/sim/world_state.hpp"
#include "test_harness.hpp"

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <string>

namespace fs = std::filesystem;

namespace {

[[nodiscard]] bool nearly_equal(double a, double b) {
  return std::fabs(a - b) < 1e-12;
}

fs::path example_world_dir() {
  if (const char* env = std::getenv("GSG_DATA_ROOT")) {
    return fs::path(env) / "world" / "example";
  }
  return fs::path("data") / "world" / "example";
}

gsg::data::WorldData load_example_world() {
  const fs::path root = example_world_dir();
  const auto result = gsg::data::load_world((root / "countries.gsd").string(),
                                            (root / "regions.gsd").string());
  GSG_EXPECT(result.ok());
  return *result.world;
}

} // namespace

GSG_TEST(report_includes_required_fields_for_known_country) {
  const auto data = load_example_world();
  gsg::Simulation sim{};
  sim.load_world_data(data);
  for (int i = 0; i < 5; ++i) {
    sim.tick_one_day();
  }

  const auto report =
      gsg::make_country_report(sim.world(), sim.clock().current_date(), "US");
  GSG_EXPECT(report.has_value());
  GSG_EXPECT(report->id == "usa");
  GSG_EXPECT(report->iso2 == "US");
  GSG_EXPECT(report->date == sim.clock().current_date());

  const auto text = gsg::format_country_report(*report);
  GSG_EXPECT(text.find("date=") != std::string::npos);
  GSG_EXPECT(text.find("treasury=") != std::string::npos);
  GSG_EXPECT(text.find("debt=") != std::string::npos);
  GSG_EXPECT(text.find("debt_interest=") != std::string::npos);
  GSG_EXPECT(text.find("trade_balance=") != std::string::npos);
  GSG_EXPECT(text.find("food_exported=") != std::string::npos);
  GSG_EXPECT(text.find("food_imported=") != std::string::npos);
  GSG_EXPECT(text.find("energy_exported=") != std::string::npos);
  GSG_EXPECT(text.find("energy_imported=") != std::string::npos);
  GSG_EXPECT(text.find("materials_exported=") != std::string::npos);
  GSG_EXPECT(text.find("materials_imported=") != std::string::npos);
  GSG_EXPECT(text.find("hostile_partners=") != std::string::npos);
  GSG_EXPECT(text.find("friendly_partners=") != std::string::npos);
  GSG_EXPECT(text.find("allies=") != std::string::npos);
  GSG_EXPECT(text.find("aid_sent=") != std::string::npos);
  GSG_EXPECT(text.find("aid_received=") != std::string::npos);
  GSG_EXPECT(text.find("sanctioning=") != std::string::npos);
  GSG_EXPECT(text.find("sanctioned_by=") != std::string::npos);
  GSG_EXPECT(text.find("wars=") != std::string::npos);
  GSG_EXPECT(text.find("gdp=") != std::string::npos);
  GSG_EXPECT(text.find("population=") != std::string::npos);
  GSG_EXPECT(text.find("food=") != std::string::npos);
  GSG_EXPECT(text.find("energy=") != std::string::npos);
  GSG_EXPECT(text.find("materials=") != std::string::npos);
  GSG_EXPECT(text.find("unrest=") != std::string::npos);
  GSG_EXPECT(text.find("rebelling_regions=") != std::string::npos);
  GSG_EXPECT(text.find("rebelling_gdp_lost=") != std::string::npos);
  GSG_EXPECT(text.find("seceded_from=") != std::string::npos);
  GSG_EXPECT(text.find("breakaway_countries=") != std::string::npos);
  GSG_EXPECT(text.find("unemployment=") != std::string::npos);
  GSG_EXPECT(text.find("education=") != std::string::npos);
  GSG_EXPECT(text.find("healthcare=") != std::string::npos);
  GSG_EXPECT(text.find("approval=") != std::string::npos);
  GSG_EXPECT(text.find("corruption=") != std::string::npos);
  GSG_EXPECT(text.find("military=") != std::string::npos);
  GSG_EXPECT(text.find("army_strength=") != std::string::npos);
  GSG_EXPECT(text.find("army_tied_down=") != std::string::npos);
  GSG_EXPECT(text.find("stability_spending=") != std::string::npos);
  GSG_EXPECT(text.find("spending_level=") != std::string::npos);
  GSG_EXPECT(text.find("tax_rate=") != std::string::npos);
  GSG_EXPECT(text.find("agriculture_spending=") != std::string::npos);
  GSG_EXPECT(text.find("energy_spending=") != std::string::npos);
  GSG_EXPECT(text.find("materials_spending=") != std::string::npos);

  // Also accept country id (case-insensitive).
  const auto by_id =
      gsg::make_country_report(sim.world(), sim.clock().current_date(), "USA");
  GSG_EXPECT(by_id.has_value());
  GSG_EXPECT(by_id->id == "usa");
}

GSG_TEST(report_unknown_iso_fails) {
  const auto data = load_example_world();
  gsg::Simulation sim{};
  sim.load_world_data(data);

  GSG_EXPECT(gsg::find_country_iso(sim.world(), "ZZ") == nullptr);
  GSG_EXPECT(
      !gsg::make_country_report(sim.world(), sim.clock().current_date(), "ZZ").has_value());
  GSG_EXPECT(
      !gsg::make_country_report(sim.world(), sim.clock().current_date(), "not-a-country")
           .has_value());
}

GSG_TEST(report_aggregates_owned_regions) {
  gsg::WorldState world;
  gsg::CountryState country;
  country.id = "aaa";
  country.name = "Alpha";
  country.iso2 = "AA";
  country.capital_region = "a1";
  country.treasury = 42.0;
  country.debt = 7.0;
  country.approval = 0.6;
  country.corruption = 0.25;
  country.military_spending = 0.3;
  country.army_strength = 12.0;
  country.stability_spending = 0.15;
  country.spending_level = 0.55;
  country.tax_rate = 0.45;

  gsg::RegionState a;
  a.id = "a1";
  a.country = "aaa";
  a.name = "One";
  a.gdp = 100.0;
  a.population = 10.0;
  a.food = 1.0;
  a.energy = 2.0;
  a.materials = 3.0;
  a.unrest = 0.2;
  a.unemployment = 0.1;
  a.education = 0.4;
  a.healthcare = 0.5;

  gsg::RegionState b;
  b.id = "a2";
  b.country = "aaa";
  b.name = "Two";
  b.gdp = 50.0;
  b.population = 5.0;
  b.food = 4.0;
  b.energy = 5.0;
  b.materials = 6.0;
  b.unrest = 0.4;
  b.unemployment = 0.2;
  b.education = 0.6;
  b.healthcare = 0.7;

  gsg::RegionState other;
  other.id = "x1";
  other.country = "xxx";
  other.name = "Other";
  other.gdp = 999.0;
  other.population = 999.0;
  other.food = 999.0;
  other.energy = 999.0;
  other.materials = 999.0;
  other.unrest = 1.0;

  world.set_countries({country});
  world.set_regions({a, b, other});

  const auto report = gsg::make_country_report(world, gsg::CalendarDate{2026, 1, 10}, "aa");
  GSG_EXPECT(report.has_value());
  GSG_EXPECT(nearly_equal(report->treasury, 42.0));
  GSG_EXPECT(nearly_equal(report->debt, 7.0));
  GSG_EXPECT(nearly_equal(report->gdp, 150.0));
  GSG_EXPECT(nearly_equal(report->population, 15.0));
  GSG_EXPECT(nearly_equal(report->food, 5.0));
  GSG_EXPECT(nearly_equal(report->energy, 7.0));
  GSG_EXPECT(nearly_equal(report->materials, 9.0));
  GSG_EXPECT(nearly_equal(report->unrest, 0.3));
  GSG_EXPECT(nearly_equal(report->unemployment, 0.15));
  GSG_EXPECT(nearly_equal(report->education, 0.5));
  GSG_EXPECT(nearly_equal(report->healthcare, 0.6));
  GSG_EXPECT(nearly_equal(report->approval, 0.6));
  GSG_EXPECT(nearly_equal(report->corruption, 0.25));
  GSG_EXPECT(nearly_equal(report->military, 0.3));
  GSG_EXPECT(nearly_equal(report->stability_spending, 0.15));
  GSG_EXPECT(nearly_equal(report->rebelling_gdp_lost, 0.0));
  GSG_EXPECT(nearly_equal(report->spending_level, 0.55));
  GSG_EXPECT(report->date.to_string() == "2026-01-10");

  const auto text = gsg::format_country_report(*report);
  GSG_EXPECT(text.find("debt=") != std::string::npos);
  GSG_EXPECT(text.find("unemployment=") != std::string::npos);
  GSG_EXPECT(text.find("military=") != std::string::npos);
  GSG_EXPECT(text.find("education=") != std::string::npos);
  GSG_EXPECT(text.find("healthcare=") != std::string::npos);
  GSG_EXPECT(text.find("corruption=") != std::string::npos);
  GSG_EXPECT(text.find("stability_spending=") != std::string::npos);
  GSG_EXPECT(text.find("rebelling_gdp_lost=0") != std::string::npos);
  GSG_EXPECT(text.find("spending_level=") != std::string::npos);
}
