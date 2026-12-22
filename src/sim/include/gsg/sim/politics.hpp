#pragma once

// Regimes, factions and elite support (fix log item 20, step 1;
// docs/POLITICS_PLAN.md). Each country has a regime (from the roster's
// government type) and four factions whose support moves slowly toward what
// the government's policies and results give them. Elite support is their
// influence-weighted mean: it speeds political capital and, outside
// democracies, pulls approval toward it.

#include "gsg/data/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace gsg {

class WorldState;
struct CountryState;

enum class Regime : std::uint8_t { Democracy = 0, Hybrid, Autocracy, Count };
inline constexpr std::size_t k_regime_count = static_cast<std::size_t>(Regime::Count);

enum class Faction : std::uint8_t { Business = 0, Labour, Security, Rural, Count };
inline constexpr std::size_t k_faction_count = static_cast<std::size_t>(Faction::Count);

/// Saved per country.
struct PoliticsState {
  Regime regime{Regime::Hybrid};
  /// Support per Faction, in [0, 1].
  std::array<double, k_faction_count> support{0.5, 0.5, 0.5, 0.5};
  /// False for a country loaded from a save that predates politics: it
  /// keeps the defaults above.
  bool seeded{false};

  [[nodiscard]] friend bool operator==(const PoliticsState&, const PoliticsState&) = default;
};

struct PoliticsParams {
  /// Influence of each faction per regime (rows sum to 1).
  static constexpr std::array<std::array<double, k_faction_count>, k_regime_count> k_influence{{
      {0.25, 0.35, 0.15, 0.25}, // Democracy
      {0.30, 0.20, 0.30, 0.20}, // Hybrid
      {0.30, 0.10, 0.45, 0.15}, // Autocracy
  }};
  /// Support moves toward its target at this rate a year (gap · rate · dt).
  static constexpr double k_support_rate = 2.0;
  /// Targets stay inside [k_target_min, 1 − k_target_min].
  static constexpr double k_target_min = 0.05;
  /// Political capital regeneration is multiplied by (0.5 + elite support).
  static constexpr double k_capital_elite_floor = 0.5;
  /// Yearly pull of approval toward elite support, per regime.
  static constexpr std::array<double, k_regime_count> k_approval_pull{0.0, 0.25, 0.5};
  // Target terms, around 0.5 (PLACEHOLDERS).
  static constexpr double k_business_tax = 0.6;       // per point of tax below default
  static constexpr double k_business_gap = 2.0;       // per point of output gap
  static constexpr double k_business_inflation = 1.5; // per point of inflation over 3%
  static constexpr double k_business_law = 0.1;       // per pro-business law in force
  static constexpr double k_labour_welfare = 0.5;     // per point of welfare spending
  static constexpr double k_labour_health = 0.3;      // per point of healthcare spending
  static constexpr double k_labour_jobless = 3.0;     // per point over natural unemployment
  static constexpr double k_labour_food = 0.3;        // per unit of food price over 1
  static constexpr double k_security_military = 0.6;  // per point of military over default
  static constexpr double k_security_policing = 0.3;  // per point of policing spending
  static constexpr double k_security_exhaustion = 0.8;
  static constexpr double k_security_law = 0.1;       // per military law in force
  static constexpr double k_rural_agriculture = 0.6;  // per point of agriculture spending
  static constexpr double k_rural_food = 0.4;         // per unit of food price over 1
  static constexpr double k_rural_energy = 0.4;       // per unit of energy price over 1
  static constexpr double k_rural_unrest = 0.5;       // per point of mean unrest
};

[[nodiscard]] std::string_view regime_name(Regime regime) noexcept;
[[nodiscard]] std::string_view faction_name(Faction faction) noexcept;
/// Republics and constitutional monarchies are democracies; one-party states
/// and absolute monarchies autocracies; unknown is Hybrid.
[[nodiscard]] Regime regime_from_government(std::optional<data::GovernmentType> type) noexcept;
/// The roster's `regime` override when present, else regime_from_government.
[[nodiscard]] Regime regime_for_country(const data::Country& country) noexcept;

/// Influence-weighted mean of faction support.
[[nodiscard]] double elite_support(const PoliticsState& politics) noexcept;

/// What a faction would settle at under the country's current policies.
[[nodiscard]] double faction_target(const WorldState& world, const CountryState& country,
                                    Faction faction);

/// One day: support moves toward its targets, and outside democracies
/// approval drifts toward elite support. Seeded countries only.
void apply_politics_day(WorldState& world);

} // namespace gsg
