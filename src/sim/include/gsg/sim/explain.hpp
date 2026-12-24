#pragma once

// "Why did this move" lists for the screen (fix log item 13). Each function
// turns the causes the sim already works out into signed, labelled amounts,
// largest effect first is up to the caller. The sim keeps these figures
// ephemeral (not saved), so the lists describe the most recent day.

#include "gsg/sim/world_state.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace gsg {

struct CauseTerm {
  std::string label;
  double amount{0.0};
};

/// Treasury cash flows of the last economy day, money in +, money out −.
[[nodiscard]] std::vector<CauseTerm> treasury_causes(const EconomyPeriod& period);

/// Unrest change of the last day by cause, averaged over the country's
/// regions (+ raises unrest).
[[nodiscard]] std::vector<CauseTerm> unrest_causes(const WorldState& world,
                                                   std::string_view country_id);

/// What moved real GDP on the last day, each as a yearly rate in percent of
/// the country's GDP (+ grows it).
[[nodiscard]] std::vector<CauseTerm> gdp_causes(const WorldState& world,
                                                const CountryState& country);

/// The terms that make up this year's inflation, in percentage points.
[[nodiscard]] std::vector<CauseTerm> inflation_causes(const CountryState& country);

/// The terms that make up the country's interest rate, in percentage points:
/// the central bank's rule plus the debt risk premium.
[[nodiscard]] std::vector<CauseTerm> interest_causes(const CountryState& country);

/// What changed the debt on the last day (+ added to it).
[[nodiscard]] std::vector<CauseTerm> debt_causes(const EconomyPeriod& period);

/// Trade cash of the last day (+ earned, − paid).
[[nodiscard]] std::vector<CauseTerm> trade_causes(const CountryState& country);

/// What moves the real exchange rate, percent per year (+ strengthens it).
[[nodiscard]] std::vector<CauseTerm> exchange_rate_causes(const CountryState& country);

/// What moved a national strength on the last day, in points (percent of the
/// full scale) a year (+ builds it).
[[nodiscard]] std::vector<CauseTerm> stock_causes(const CountryState& country, Engine engine);

/// The "why" panels the game shows, one per topic.
enum class CauseTopic : std::uint8_t {
  Treasury = 0,
  Gdp,
  Inflation,
  InterestRate,
  Unrest,
  Trade,
  ExchangeRate,
  Debt,
};
inline constexpr std::size_t k_cause_topic_count = 8;

/// One panel: a heading with the current figure, how many decimals and
/// which unit suit its amounts, and its terms.
struct CauseReport {
  std::string heading;
  int decimals{1};
  std::string unit;
  std::vector<CauseTerm> terms;
};

/// The panel for `topic` for the player country (empty terms when there is
/// no player country).
[[nodiscard]] CauseReport cause_report(const WorldState& world, CauseTopic topic);

} // namespace gsg
