#pragma once

#include "gsg/sim/calendar.hpp"
#include "gsg/sim/world_state.hpp"

#include <optional>
#include <string>
#include <string_view>

namespace gsg {

/// Snapshot of one country for headless inspection (`--report ISO`).
struct CountryReport {
  std::string id;
  std::string iso2;
  std::string name;
  CalendarDate date{};
  double treasury{0.0};
  double gdp{0.0};        // sum of owned regional gdp
  double population{0.0}; // sum of owned regional population
  double food{0.0};       // sum of owned regional food
  double energy{0.0};     // sum of owned regional energy
  double materials{0.0};  // sum of owned regional materials
  double unrest{0.0};     // mean unrest over owned regions (0 if none)
  double approval{0.0};
};

/// Find a country by `id` or `iso2` (case-insensitive). Returns nullptr if unknown.
[[nodiscard]] const CountryState* find_country_iso(const WorldState& world,
                                                   std::string_view iso) noexcept;

/// Build a report for `iso` on `date`. Returns nullopt if ISO is unknown.
[[nodiscard]] std::optional<CountryReport>
make_country_report(const WorldState& world, CalendarDate date, std::string_view iso);

/// Format a country report for stdout (includes required field names).
[[nodiscard]] std::string format_country_report(const CountryReport& report);

} // namespace gsg
