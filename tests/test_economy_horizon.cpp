#include "gsg/data/loader.hpp"
#include "gsg/sim/simulation.hpp"
#include "test_harness.hpp"

#include <cstdlib>
#include <iostream>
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

namespace {

[[nodiscard]] bool in_bounds(const gsg::WorldState& world, const gsg::CountryState& country,
                             double previous_gdp) {
  const double gdp = owned_gdp(world, country.id);
  if (!(gdp > 0.0 && previous_gdp > 0.0)) {
    return false;
  }
  const double growth = gdp / previous_gdp - 1.0;
  const double unemployment = mean_unemployment(world, country.id);
  return growth >= -0.03 && growth <= 0.06 && country.inflation >= 0.0 &&
         country.inflation <= 0.15 && unemployment >= 0.02 && unemployment <= 0.25 &&
         country.debt / gdp >= 0.0 && country.debt / gdp <= 1.0 && country.treasury > 0.0 &&
         country.treasury / gdp <= 10.0 && country.approval >= 0.2 && country.approval <= 0.9;
}

[[nodiscard]] fs::path roster_dir() {
  fs::path root = fs::path("data") / "world" / "roster";
  if (const char* env = std::getenv("GSG_DATA_ROOT")) {
    root = fs::path(env) / "world" / "roster";
  }
  return root;
}

}  // namespace

// Ratchet for the real-data balance pass (D-005..D-008, KI-017). On the real
// roster with default sliders, count starting countries that leave the bounds
// below after one year, and countries created by secession. Measured
// 2026-12-17: 24 of 195 out of bounds (mostly real inflation above 15%), 140
// breakaway countries (before the pass: 137 and 1,450). Lower the limits as
// balance improves; never raise them without a DECISIONS.md entry.
GSG_TEST(real_roster_first_year_balance_does_not_regress) {
  const auto root = roster_dir();
  const auto loaded = gsg::data::load_world((root / "countries.gsd").string(),
                                            (root / "regions.gsd").string());
  GSG_EXPECT(loaded.ok());
  gsg::Simulation sim{};
  sim.load_world_data(*loaded.world);
  const std::size_t starting = sim.world().countries().size();
  std::vector<double> previous;
  for (const auto& country : sim.world().countries()) {
    previous.push_back(owned_gdp(sim.world(), country.id));
  }
  for (int day = 0; day < 365; ++day) {
    sim.tick_one_day();
  }
  int out_of_bounds = 0;
  for (std::size_t i = 0; i < starting; ++i) {
    if (!in_bounds(sim.world(), sim.world().countries()[i], previous[i])) {
      ++out_of_bounds;
    }
  }
  const std::size_t breakaways = sim.world().countries().size() - starting;
  require_range(out_of_bounds <= 25,
                std::to_string(out_of_bounds) + " of " + std::to_string(starting) +
                    " countries out of bounds after year 1 (limit 25)");
  require_range(breakaways <= 150, std::to_string(breakaways) +
                                       " breakaway countries after year 1 (limit 150)");
}

// Default sliders on the roster. One in-game year is 365 days, matching the
// interest-rate year. Bounds are real GDP growth, inflation, unemployment,
// and a check that debt, treasury, and approval stay solvent.
// Known failing on real data (KI-017): real inflation above 15% (TUR, IRN,
// ARG, ...) alone breaks it. Runs only with GSG_STRICT_HORIZON=1; the ratchet
// above guards the real roster in the meantime.
GSG_TEST(default_sliders_five_year_economy_stays_in_bounds) {
  if (std::getenv("GSG_STRICT_HORIZON") == nullptr) {
    std::cout << "  (known failing, KI-017: set GSG_STRICT_HORIZON=1 to run)\n";
    return;
  }
  fs::path root = fs::path("data") / "world" / "roster";
  if (const char* env = std::getenv("GSG_DATA_ROOT")) {
    root = fs::path(env) / "world" / "roster";
  }
  const auto loaded = gsg::data::load_world((root / "countries.gsd").string(),
                                            (root / "regions.gsd").string());
  GSG_EXPECT(loaded.ok());

  gsg::Simulation sim{};
  sim.load_world_data(*loaded.world);

  const auto& countries = sim.world().countries();
  GSG_EXPECT(countries.size() > 8);
  std::vector<double> previous;
  previous.reserve(countries.size());
  for (const auto& country : countries) {
    previous.push_back(owned_gdp(sim.world(), country.id));
    GSG_EXPECT(previous.back() > 0.0);
  }

  constexpr int k_years = 5;
  constexpr int k_days_per_year = 365;
  for (int year = 1; year <= k_years; ++year) {
    for (int day = 0; day < k_days_per_year; ++day) {
      sim.tick_one_day();
    }
    // Secession appends countries, so check only the starting roster. Indices
    // stay valid because countries are only ever appended.
    for (std::size_t i = 0; i < previous.size(); ++i) {
      const auto& country = sim.world().countries()[i];
      const double gdp = owned_gdp(sim.world(), country.id);
      const double growth = gdp / previous[i] - 1.0;
      const double unemployment = mean_unemployment(sim.world(), country.id);
      const double debt_ratio = country.debt / gdp;
      const double cash_ratio = country.treasury / gdp;
      const std::string where = country.id + " year " + std::to_string(year);
      require_range(growth >= -0.03 && growth <= 0.06,
                    where + " real GDP growth out of [-3%, 6%]");
      require_range(country.inflation >= 0.0 && country.inflation <= 0.15,
                    where + " inflation out of [0%, 15%]");
      require_range(unemployment >= 0.02 && unemployment <= 0.25,
                    where + " unemployment out of [2%, 25%]");
      require_range(debt_ratio >= 0.0 && debt_ratio <= 1.0,
                    where + " debt/GDP above 1");
      require_range(country.treasury > 0.0 && cash_ratio <= 10.0,
                    where + " treasury collapsed or ran away from GDP");
      require_range(country.approval >= 0.2 && country.approval <= 0.9,
                    where + " approval collapsed or pinned");
      previous[i] = gdp;
    }
  }
}
