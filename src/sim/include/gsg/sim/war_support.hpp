#pragma once

// War support (fix log item 19): how much the public backs the wars a
// country is fighting, in [0, 1]. Built on the inertia war exhaustion
// (docs/INERTIA_ARCHITECTURE.md 2.8), not a second meter: derived each day,
// never saved. A country that was attacked rallies; trust in institutions
// steadies it; exhaustion wears it down.
//
//   support = base + trust · k_trust + rally − exhaustion · k_exhaustion
//
// Below k_low, a country at war gains unrest in every region it holds, and
// under k_peace it takes a peace offer (and two AI countries settle).

#include <string_view>

namespace gsg {

class WorldState;

struct WarSupportParams {
  static constexpr double k_base = 0.6;
  static constexpr double k_trust = 0.2;
  /// Extra support while defending against a declared war.
  static constexpr double k_rally = 0.25;
  static constexpr double k_exhaustion = 1.5;
  static constexpr double k_low = 0.35;
  /// Unrest a day in each held region at zero support (scaled linearly up
  /// to k_low).
  static constexpr double k_unrest_per_day = 0.002;
  static constexpr double k_peace = 0.2;
};

/// True while `country` fights a war someone declared on it.
[[nodiscard]] bool defending_war(const WorldState& world, std::string_view country);

/// War support for `country` now (what it would be at peace too).
[[nodiscard]] double war_support(const WorldState& world, std::string_view country);

/// One day: countries at war with low support gain unrest.
void apply_war_support_day(WorldState& world);

} // namespace gsg
