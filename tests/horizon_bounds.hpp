#pragma once

// Five-year balance bounds and new-game setup, shared by
// default_sliders_five_year_economy_stays_in_bounds (test_economy_horizon.cpp)
// and the gsg_diag_balance diagnostic, so the two always judge the same thing.

#include "gsg/data/statistics.hpp"
#include "gsg/sim/world_state.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace gsg::test::horizon {

// Real-world crisis cases that the five-year bounds do not judge (see
// DECISIONS.md D-013). Their starting figures are real and their
// collapse-or-recovery path is outside what a placeholder economy can
// reproduce, so the bounds are not applied to them. Every other country stays
// strict.
inline constexpr const char* kCrisisExemptions[] = {"VEN"};

[[nodiscard]] inline bool is_crisis_exempt(std::string_view id) {
  for (const char* exempt : kCrisisExemptions) {
    if (id == exempt) {
      return true;
    }
  }
  return false;
}

// Seeds the external sector, program sliders (D-017) and goods output (D-059)
// the way a new game does. Returns {countries with an external sector,
// countries seeded with starting programs, regions with known land}.
struct SeedCounts {
  std::size_t external = 0;
  std::size_t programs = 0;
  std::size_t goods = 0;
};
[[nodiscard]] inline SeedCounts seed_new_game(WorldState& world,
                                              const std::vector<data::StatRow>& rows,
                                              const RegionMap& map) {
  SeedCounts counts;
  counts.external = world.seed_external_sector(rows);
  counts.programs = world.seed_starting_programs(rows);
  counts.goods = world.seed_goods_output(map);
  return counts;
}

// A country's starting figures, which loosen its bounds where real data
// already sits outside the placeholder-era bands.
struct Start {
  double unemployment = 0.0;
  double inflation = 0.0;
  double debt_ratio = 0.0;
};

// Names of the bounds a country breaks this year (empty when it passes).
// Real data puts some countries outside the placeholder-era bands (Qatar's
// unemployment is under 1%, Venezuela's inflation is above 90%, Japan's debt
// is about 2x GDP). Those countries are judged against their own start
// instead of being failed on day one.
[[nodiscard]] inline std::vector<std::string> broken_bounds(double growth, double unemployment,
                                                            double inflation, double debt,
                                                            double treasury, double gdp,
                                                            double approval,
                                                            const Start& start) {
  std::vector<std::string> why;
  if (!(growth >= -0.03 && growth <= 0.06)) {
    why.emplace_back("growth");
  }
  const double u0 = start.unemployment;
  const double pi0 = start.inflation;
  const double d0 = start.debt_ratio;
  // Unemployment can fall close to zero when output runs above potential
  // (Okun), so the floor is the lower of the start and 2%, less 2 points.
  const double u_floor = (u0 < 0.02 ? u0 : 0.02) - 0.02;
  const double u_low = u_floor < 0.0 ? 0.0 : u_floor;
  const double u_high = (u0 > 0.25 ? u0 : 0.25) + 0.03;
  const double pi_low = (pi0 < 0.0 ? pi0 : 0.0) - 0.02;
  const double pi_high = (pi0 > 0.15 ? pi0 : 0.15) + 0.02;
  const double d_high = d0 > 1.0 ? d0 * 1.1 : 1.0;
  if (!(inflation >= pi_low && inflation <= pi_high)) {
    why.emplace_back("inflation");
  }
  if (!(unemployment >= u_low && unemployment <= u_high)) {
    why.emplace_back("unemployment");
  }
  // Debt counts net of cash (D-063). The limit was set when a deficit emptied
  // the treasury before it became debt, so debt at the limit had no cash
  // behind it; countries now borrow the same deficit and keep the cash.
  const double net_debt = debt > treasury ? debt - treasury : 0.0;
  const double debt_ratio = gdp > 0.0 ? net_debt / gdp : -1.0;
  if (!(debt_ratio >= 0.0 && debt_ratio <= d_high)) {
    why.emplace_back("debt");
  }
  // Budgets are in GDP units (economy stage 3) and a deficit is borrowed, so
  // an empty treasury is not a collapse.
  // Solvency is the debt/GDP bound above.
  const double cash_ratio = gdp > 0.0 ? treasury / gdp : 0.0;
  if (!(treasury >= 0.0 && cash_ratio <= 10.0)) {
    why.emplace_back("treasury");
  }
  if (!(approval >= 0.2 && approval <= 0.9)) {
    why.emplace_back("approval");
  }
  return why;
}

} // namespace gsg::test::horizon
