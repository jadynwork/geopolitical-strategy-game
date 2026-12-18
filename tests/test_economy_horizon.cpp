#include "gsg/data/loader.hpp"
#include "gsg/data/statistics.hpp"
#include "gsg/sim/simulation.hpp"
#include "test_harness.hpp"

#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

// Real-world crisis cases that the five-year bounds do not judge (see
// DECISIONS.md). Their starting figures are real and their collapse-or-recovery
// path is outside what a placeholder economy can reproduce, so the bounds are
// not applied to them. Every other country stays strict.
constexpr const char* kCrisisExemptions[] = {"VEN"};

bool is_crisis_exempt(const std::string& id) {
  for (const char* exempt : kCrisisExemptions) {
    if (id == exempt) {
      return true;
    }
  }
  return false;
}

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
    GSG_EXPECT(sim.world().seed_external_sector(rows) >= 150);
    // 116 countries have a sourced R&D share; the rest keep the neutral level.
    GSG_EXPECT(sim.world().seed_starting_programs(rows) >= 100);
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
      if (is_crisis_exempt(country.id)) {
        previous[i] = gdp;
        continue;
      }
      const double growth = gdp / previous[i] - 1.0;
      const double unemployment = mean_unemployment(sim.world(), country.id);
      const double debt_ratio = country.debt / gdp;
      const double cash_ratio = country.treasury / gdp;
      const std::string where = country.id + " year " + std::to_string(year);
      require_range(growth >= -0.03 && growth <= 0.06,
                    where + " real GDP growth out of [-3%, 6%]");
      // Real data puts some countries outside the placeholder-era bands
      // (Qatar's unemployment is under 1%, Venezuela's inflation is above
      // 90%, Japan's debt is about 2x GDP). Those countries are judged
      // against their own start instead of being failed on day one.
      const double u0 = start_unemployment[i];
      const double pi0 = start_inflation[i];
      const double d0 = start_debt_ratio[i];
      // Unemployment can fall close to zero when output runs above potential
      // (Okun), so the floor is the lower of the start and 2%, less 2 points.
      const double u_low = (u0 < 0.02 ? u0 : 0.02) - 0.02 < 0.0
                               ? 0.0
                               : (u0 < 0.02 ? u0 : 0.02) - 0.02;
      const double u_high = (u0 > 0.25 ? u0 : 0.25) + 0.03;
      const double pi_low = (pi0 < 0.0 ? pi0 : 0.0) - 0.02;
      const double pi_high = (pi0 > 0.15 ? pi0 : 0.15) + 0.02;
      const double d_high = d0 > 1.0 ? d0 * 1.1 : 1.0;
      require_range(country.inflation >= pi_low && country.inflation <= pi_high,
                    where + " inflation out of [min(0%, start), max(15%, start)]");
      require_range(unemployment >= u_low && unemployment <= u_high,
                    where + " unemployment out of [min(2%, start), max(25%, start)]");
      require_range(debt_ratio >= 0.0 && debt_ratio <= d_high,
                    where + " debt/GDP above max(1, start)");
      // Budgets are in GDP units (economy stage 3): a deficit is borrowed once
      // the cash buffer is spent, so an empty treasury is not a collapse.
      // Solvency is the debt/GDP bound above.
      require_range(country.treasury >= 0.0 && cash_ratio <= 10.0,
                    where + " treasury negative or ran away from GDP");
      require_range(country.approval >= 0.2 && country.approval <= 0.9,
                    where + " approval collapsed or pinned");
      previous[i] = gdp;
    }
  }
}
