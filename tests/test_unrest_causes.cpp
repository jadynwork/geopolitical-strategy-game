// "Why is unrest changing": every daily change to a region's unrest is
// recorded under one cause, and the causes sum to the real change.

#include "gsg/data/loader.hpp"
#include "gsg/sim/report.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/sim/world_state.hpp"
#include "test_harness.hpp"

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

using P = gsg::EconomyParams;
using gsg::UnrestCause;

[[nodiscard]] bool nearly_equal(double a, double b, double eps = 1e-12) {
  return std::fabs(a - b) < eps;
}

[[nodiscard]] double cause(const gsg::RegionState& r, UnrestCause c) {
  return r.unrest_causes[static_cast<std::size_t>(c)];
}

[[nodiscard]] double cause_sum(const gsg::UnrestCauses& causes) {
  double sum = 0.0;
  for (const double v : causes) {
    sum += v;
  }
  return sum;
}

gsg::RegionState make_region(const char* id, const char* country, double unrest) {
  gsg::RegionState r;
  r.id = id;
  r.country = country;
  r.name = id;
  r.unrest = unrest;
  r.baseline_unrest = unrest;
  r.gdp = 1000.0;
  r.population = P::k_default_region_population;
  return r;
}

gsg::WorldState make_pair(double hot_unrest) {
  gsg::WorldState world;
  gsg::CountryState c;
  c.id = "land";
  c.name = "Land";
  c.iso2 = "LA";
  c.capital_region = "calm";
  c.treasury = 100.0;
  c.approval = 0.5;
  world.set_countries({c});
  world.set_regions({make_region("hot", "land", hot_unrest), make_region("calm", "land", 0.10)});
  return world;
}

} // namespace

GSG_TEST(unrest_causes_sum_to_each_days_change_on_the_real_roster) {
  fs::path root = fs::path("data") / "world" / "roster";
  if (const char* env = std::getenv("GSG_DATA_ROOT")) {
    root = fs::path(env) / "world" / "roster";
  }
  const auto loaded = gsg::data::load_world((root / "countries.gsd").string(),
                                            (root / "regions.gsd").string());
  GSG_EXPECT(loaded.ok());
  gsg::Simulation sim{};
  sim.load_world_data(*loaded.world);
  // Push one country hard so the policy causes are exercised too.
  const std::string taxed = sim.world().countries()[0].id;
  GSG_EXPECT(sim.world().set_tax_rate(taxed, 0.95));

  double taxed_tax_cause = 0.0;
  for (int day = 0; day < 30; ++day) {
    std::vector<double> before;
    before.reserve(sim.world().regions().size());
    for (const auto& r : sim.world().regions()) {
      before.push_back(r.unrest);
    }
    sim.tick_one_day();
    const auto& regions = sim.world().regions();
    GSG_EXPECT(regions.size() == before.size());
    for (std::size_t i = 0; i < regions.size(); ++i) {
      GSG_EXPECT(nearly_equal(cause_sum(regions[i].unrest_causes),
                              regions[i].unrest - before[i], 1e-12));
      if (regions[i].country == taxed) {
        taxed_tax_cause += cause(regions[i], UnrestCause::Tax);
      }
    }
  }
  GSG_EXPECT(taxed_tax_cause > 0.0);
}

GSG_TEST(unrest_causes_cover_only_the_latest_day) {
  gsg::Simulation sim{};
  auto world = make_pair(0.10);
  sim.world() = world;
  sim.tick_one_day();
  const double first = sim.world().regions()[0].unrest;
  sim.tick_one_day();
  const auto& r = sim.world().regions()[0];
  GSG_EXPECT(nearly_equal(cause_sum(r.unrest_causes), r.unrest - first));
}

GSG_TEST(unrest_causes_name_low_approval) {
  auto world = make_pair(0.10);
  world.countries()[0].approval = 0.05;
  world.apply_approval_day();
  GSG_EXPECT(world.countries()[0].approval < P::k_approval_low_threshold);
  GSG_EXPECT(nearly_equal(cause(world.regions()[0], UnrestCause::Approval),
                          P::k_approval_low_unrest));
  GSG_EXPECT(nearly_equal(cause(world.regions()[1], UnrestCause::Approval),
                          P::k_approval_low_unrest));
}

GSG_TEST(unrest_causes_name_spread_from_riots) {
  auto world = make_pair(0.80);
  world.apply_rebellion_day();
  GSG_EXPECT(nearly_equal(cause(world.regions()[1], UnrestCause::Spread),
                          0.5 * P::k_riot_spread_unrest_share));
  GSG_EXPECT(nearly_equal(cause(world.regions()[0], UnrestCause::Spread), 0.0));
}

GSG_TEST(unrest_causes_clamped_change_is_what_is_recorded) {
  // At full unrest a push cannot raise it further, so nothing is recorded.
  auto world = make_pair(1.0);
  world.countries()[0].approval = 0.05;
  world.apply_approval_day();
  GSG_EXPECT(nearly_equal(world.regions()[0].unrest, 1.0));
  GSG_EXPECT(nearly_equal(cause(world.regions()[0], UnrestCause::Approval), 0.0));
}

GSG_TEST(unrest_causes_report_averages_owned_regions) {
  auto world = make_pair(0.10);
  world.countries()[0].approval = 0.05;
  world.apply_approval_day();
  const auto report =
      gsg::make_country_report(world, gsg::CalendarDate{2026, 1, 10}, "land");
  GSG_EXPECT(report.has_value());
  GSG_EXPECT(nearly_equal(
      report->unrest_causes[static_cast<std::size_t>(UnrestCause::Approval)],
      P::k_approval_low_unrest));
  const std::string text = gsg::format_country_report(*report);
  GSG_EXPECT(text.find("unrest_causes=Low approval:") != std::string::npos);
}

GSG_TEST(unrest_cause_names_are_set_for_every_cause) {
  for (std::size_t k = 0; k < gsg::k_unrest_cause_count; ++k) {
    const auto name = gsg::unrest_cause_name(static_cast<UnrestCause>(k));
    GSG_EXPECT(!name.empty());
    GSG_EXPECT(name != "Other");
  }
}
