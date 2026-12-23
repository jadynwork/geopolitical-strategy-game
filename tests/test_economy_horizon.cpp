#include "gsg/data/loader.hpp"
#include "gsg/data/statistics.hpp"
#include "gsg/sim/simulation.hpp"
#include "horizon_bounds.hpp"
#include "test_harness.hpp"

#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

[[nodiscard]] double owned_gdp(const gsg::WorldState& world, std::string_view id) {
  double gdp = 0.0;
  for (const auto& region : world.regions()) {
    if (region.country == id && !region.rebelling) {
      gdp += region.gdp;
    }
  }
  return gdp;
}

[[nodiscard]] double mean_unemployment(const gsg::WorldState& world, std::string_view id) {
  double sum = 0.0;
  std::size_t owned = 0;
  for (const auto& region : world.regions()) {
    if (region.country != id) {
      continue;
    }
    sum += region.unemployment;
    ++owned;
  }
  return owned == 0 ? 0.0 : sum / static_cast<double>(owned);
}

void require_range(bool ok, const std::string& message) {
  if (!ok) {
    throw gsg::test::AssertionFailure(message);
  }
}

} // namespace

// Default sliders on the roster. One in-game year is 365 days, matching the
// interest-rate year. Bounds are real GDP growth, inflation, unemployment,
// and a check that debt, treasury, and approval stay solvent.
GSG_TEST(default_sliders_five_year_economy_stays_in_bounds) {
  fs::path root = fs::path("data") / "world" / "roster";
  if (const char* env = std::getenv("GSG_DATA_ROOT")) {
    root = fs::path(env) / "world" / "roster";
  }
  const auto loaded = gsg::data::load_world((root / "countries.gsd").string(),
                                            (root / "regions.gsd").string());
  GSG_EXPECT(loaded.ok());

  gsg::Simulation sim{};
  sim.load_world_data(*loaded.world);
  // The external sector (trade, exchange rate, reserves; stage 5) runs from
  // the sourced statistics pack, and the program sliders start where a new
  // game starts them (D-017), as they do in the game.
  {
    std::string error;
    const auto rows = gsg::data::load_statistics_file(
        (root.parent_path() / "statistics" / "indicators.csv").string(), error);
    GSG_EXPECT(error.empty());
    const auto seeded = gsg::test::horizon::seed_new_game(
        sim.world(), rows, *gsg::load_region_map((root / "region_geo.csv").string()));
    // Every region but the Holy See, which has no outline in the border data.
    GSG_EXPECT(seeded.goods + 1 >= sim.world().regions().size());
    GSG_EXPECT(seeded.external >= 150);
    // 116 countries have a sourced R&D share; the rest keep the neutral level.
    GSG_EXPECT(seeded.programs >= 100);
  }

  const auto& countries = sim.world().countries();
  GSG_EXPECT(countries.size() > 8);
  std::vector<double> previous;
  std::vector<double> start_unemployment;
  std::vector<double> start_inflation;
  std::vector<double> start_debt_ratio;
  previous.reserve(countries.size());
  for (const auto& country : countries) {
    previous.push_back(owned_gdp(sim.world(), country.id));
    GSG_EXPECT(previous.back() > 0.0);
    start_unemployment.push_back(mean_unemployment(sim.world(), country.id));
    start_inflation.push_back(country.inflation);
    start_debt_ratio.push_back(country.debt / previous.back());
  }

  constexpr int k_years = 5;
  constexpr int k_days_per_year = 365;
  for (int year = 1; year <= k_years; ++year) {
    for (int day = 0; day < k_days_per_year; ++day) {
      sim.tick_one_day();
    }
    // Default play keeps every country whole (D-018): no breakaways and no
    // region in revolt. The harsh-policy unrest terms sit outside the AI's
    // slider range, so they must not show up here.
    require_range(sim.world().countries().size() == previous.size(),
                  "year " + std::to_string(year) + ": a region broke away in default play");
    for (const auto& region : sim.world().regions()) {
      require_range(!region.rebelling,
                    region.country + " year " + std::to_string(year) +
                        ": a region is rebelling in default play");
    }
    // Only the original roster: breakaway countries have no starting figures.
    for (std::size_t i = 0; i < previous.size(); ++i) {
      const auto& country = sim.world().countries()[i];
      const double gdp = owned_gdp(sim.world(), country.id);
      if (gsg::test::horizon::is_crisis_exempt(country.id)) {
        previous[i] = gdp;
        continue;
      }
      const double growth = gdp / previous[i] - 1.0;
      const auto why = gsg::test::horizon::broken_bounds(
          growth, mean_unemployment(sim.world(), country.id), country.inflation, country.debt,
          country.treasury, gdp, country.approval,
          {start_unemployment[i], start_inflation[i], start_debt_ratio[i]});
      if (!why.empty()) {
        std::string reasons;
        for (const auto& name : why) {
          reasons += " " + name;
        }
        require_range(false, country.id + " year " + std::to_string(year) +
                                 " out of bounds:" + reasons);
      }
      previous[i] = gdp;
    }
  }
}
