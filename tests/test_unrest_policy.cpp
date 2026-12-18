#include "gsg/data/loader.hpp"
#include "gsg/data/statistics.hpp"
#include "gsg/sim/simulation.hpp"
#include "test_harness.hpp"

#include <cstdlib>
#include <filesystem>
#include <string>

namespace fs = std::filesystem;

namespace {

// The real roster as a new game starts it (same setup as the five-year test).
void load_roster(gsg::Simulation& sim) {
  fs::path root = fs::path("data") / "world" / "roster";
  if (const char* env = std::getenv("GSG_DATA_ROOT")) {
    root = fs::path(env) / "world" / "roster";
  }
  const auto loaded = gsg::data::load_world((root / "countries.gsd").string(),
                                            (root / "regions.gsd").string());
  GSG_EXPECT(loaded.ok());
  sim.load_world_data(*loaded.world);
  std::string error;
  const auto rows = gsg::data::load_statistics_file(
      (root.parent_path() / "statistics" / "indicators.csv").string(), error);
  GSG_EXPECT(error.empty());
  sim.world().seed_external_sector(rows);
  sim.world().seed_starting_programs(rows);
}

} // namespace

// D-018: a player who taxes 95% and spends nothing sees protests first, then
// revolt, within a year. Before the retune Nigeria settled at 0.24 unrest
// (calm) after two years of this.
GSG_TEST(harsh_policy_leads_to_protests_then_revolt) {
  gsg::Simulation sim{};
  load_roster(sim);
  GSG_EXPECT(sim.world().set_player_country("NGA"));
  GSG_EXPECT(sim.world().set_tax_rate("NGA", 0.95));
  GSG_EXPECT(sim.world().set_spending_level("NGA", 0.0));
  const std::size_t start_countries = sim.world().countries().size();

  int first_protest_day = -1;
  int first_revolt_day = -1;
  for (int day = 1; day <= 365 && first_revolt_day < 0; ++day) {
    sim.tick_one_day();
    for (const auto& region : sim.world().regions()) {
      if (region.country != "NGA") {
        continue;
      }
      const auto stage = gsg::unrest_stage(region);
      if (first_protest_day < 0 && stage >= gsg::UnrestStage::Protests) {
        first_protest_day = day;
      }
      if (region.rebelling) {
        first_revolt_day = day;
        break;
      }
    }
  }
  GSG_EXPECT(first_protest_day > 0);
  GSG_EXPECT(first_revolt_day > 0);
  // Protests come before revolt, with time for the player to react.
  GSG_EXPECT(first_revolt_day - first_protest_day >= 30);
  // Nothing has broken away yet at the moment the revolt starts.
  GSG_EXPECT(sim.world().countries().size() == start_countries);
}

// D-018: policy inside the AI's slider range (at most 0.62 tax, at least 0.35
// spending) keeps a country calm, so the harsh-policy terms never touch
// default play.
GSG_TEST(ai_range_austerity_stays_calm) {
  gsg::Simulation sim{};
  load_roster(sim);
  GSG_EXPECT(sim.world().set_player_country("NGA"));
  GSG_EXPECT(sim.world().set_tax_rate("NGA", 0.62));
  GSG_EXPECT(sim.world().set_spending_level("NGA", 0.35));
  for (int day = 0; day < 365; ++day) {
    sim.tick_one_day();
  }
  for (const auto& region : sim.world().regions()) {
    if (region.country == "NGA") {
      GSG_EXPECT(gsg::unrest_stage(region) == gsg::UnrestStage::Calm);
    }
  }
}
