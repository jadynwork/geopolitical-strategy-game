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
#include <string>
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
  // Step 2: elections and coups (all saved).
  /// Day of the next election (Democracy); 0 until the first is scheduled.
  std::uint64_t next_election_day{0};
  /// Consecutive days with approval under k_snap_approval.
  std::uint32_t low_approval_days{0};
  /// Days left in opposition after a lost election (slower capital).
  std::uint32_t opposition_days{0};
  /// Consecutive days with elite support under k_coup_elite and Security
  /// under k_coup_security (Hybrid, Autocracy).
  std::uint32_t coup_risk_days{0};
  /// Days until another crackdown may be ordered.
  std::uint32_t crackdown_cooldown{0};
  /// A government installed by an election or coup leans this way
  /// (GovernmentPersonality as a number); k_no_personality keeps the default.
  std::uint8_t personality{k_no_personality};

  static constexpr std::uint8_t k_no_personality = 0xFF;

  [[nodiscard]] friend bool operator==(const PoliticsState&, const PoliticsState&) = default;
};

enum class PoliticsEventKind : std::uint8_t {
  ElectionAhead,  ///< k_election_notice_days before the vote
  SnapElection,   ///< called after a long spell of low approval
  ElectionWon,
  ElectionLost,
  CoupRisk,       ///< the risk opened today
  Coup,
  Crackdown,
};

/// For the news (not saved).
struct PoliticsEvent {
  std::uint64_t day{0};
  std::string country;
  PoliticsEventKind kind{PoliticsEventKind::ElectionAhead};
  double vote_share{0.0};  ///< elections only
  bool budget_undone{false}; ///< a lost vote reversed unpopular taxes or cuts (fiscal.hpp)
};

struct PoliticsParams {
  /// Influence of each faction per regime (rows sum to 1).
  static constexpr std::array<std::array<double, k_faction_count>, k_regime_count> k_influence{{
      {0.25, 0.35, 0.15, 0.25}, // Democracy
      {0.30, 0.20, 0.30, 0.20}, // Hybrid
      {0.30, 0.10, 0.45, 0.15}, // Autocracy
  }};
  /// Support moves toward its target at this rate a year (gap · rate · dt).
  static inline double k_support_rate = 2.0;
  /// Targets stay inside [k_target_min, 1 − k_target_min].
  static inline double k_target_min = 0.05;
  /// Political capital regeneration is multiplied by (0.5 + elite support).
  static inline double k_capital_elite_floor = 0.5;
  /// Yearly pull of approval toward elite support, per regime.
  static constexpr std::array<double, k_regime_count> k_approval_pull{0.0, 0.25, 0.5};
  // Target terms, around 0.5 (PLACEHOLDERS).
  static inline double k_business_tax = 0.6;       // per point of tax below default
  static inline double k_business_gap = 2.0;       // per point of output gap
  static inline double k_business_inflation = 1.5; // per point of inflation over 3%
  static inline double k_business_law = 0.1;       // per pro-business law in force
  static inline double k_labour_welfare = 0.5;     // per point of welfare spending
  static inline double k_labour_health = 0.3;      // per point of healthcare spending
  static inline double k_labour_jobless = 3.0;     // per point over natural unemployment
  static inline double k_labour_food = 0.3;        // per unit of food price over 1
  static inline double k_security_military = 0.6;  // per point of military over default
  static inline double k_security_policing = 0.3;  // per point of policing spending
  static inline double k_security_exhaustion = 0.8;
  static inline double k_security_law = 0.1;       // per military law in force
  static inline double k_rural_agriculture = 0.6;  // per point of agriculture spending
  static inline double k_rural_food = 0.4;         // per unit of food price over 1
  static inline double k_rural_energy = 0.4;       // per unit of energy price over 1
  static inline double k_rural_unrest = 0.5;       // per point of mean unrest

  // Elections (democracies).
  static inline double k_election_interval_days = 1461.0; // 4 years
  static inline double k_election_notice_days = 60.0;
  static inline double k_snap_approval = 0.25;   // approval under this ...
  static inline double k_snap_days = 180.0;      // ... this long calls a snap vote
  static inline double k_win_share = 0.45;       // vote share needed to win
  static inline double k_vote_labour = 0.1;      // per point of Labour support over 0.5
  static inline double k_vote_rural = 0.1;       // per point of Rural support over 0.5
  static inline double k_vote_noise = 0.03;      // ± seeded swing on the night
  static inline double k_win_capital = 5.0;      // political capital for a win (cap 10)
  static inline double k_win_approval = 0.03;    // and a bounce
  static inline double k_loss_approval = 0.5;    // the new government's approval
  static inline double k_opposition_days = 730.0;
  static inline double k_opposition_regen = 0.5; // capital regeneration in opposition

  // Coups (hybrid regimes and autocracies).
  static inline double k_coup_elite = 0.30;
  static inline double k_coup_security = 0.35;
  static inline double k_coup_days = 120.0;      // risk opens after this long
  static inline double k_coup_monthly_chance = 0.15;
  static inline double k_coup_unrest = 0.15;     // added to every region
  static inline double k_coup_approval = 0.1;    // approval lost
  static inline double k_coup_security_after = 0.7; // the army backs its own
  static inline double k_crackdown_policing = 0.2;  // policing slider raised by
  static inline double k_crackdown_labour = 0.15;   // Labour support lost
  static inline double k_crackdown_unrest = 0.03;   // added to every region
  static inline double k_crackdown_cooldown = 180.0;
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

/// Political capital a government gains in a day (approval, trust, elites).
[[nodiscard]] double political_capital_regen(const CountryState& country) noexcept;

/// What a faction would settle at under the country's current policies.
[[nodiscard]] double faction_target(const WorldState& world, const CountryState& country,
                                    Faction faction);

/// One day: support moves toward its targets, and outside democracies
/// approval drifts toward elite support; then elections (democracies) and
/// coups (hybrid regimes, autocracies). Seeded countries only.
void apply_politics_day(WorldState& world);

/// Projected vote share if the election were held today (no swing).
[[nodiscard]] double election_vote_share(const CountryState& country) noexcept;
/// Days to the next scheduled election, or -1 when none is scheduled.
[[nodiscard]] long long days_to_election(const WorldState& world, const CountryState& country) noexcept;
/// True while a coup could happen (the monthly roll is live).
[[nodiscard]] bool coup_risk(const PoliticsState& politics) noexcept;

enum class CrackdownError : std::uint8_t { None, UnknownCountry, Democracy, Cooldown };
/// Raise policing, lose Labour, add unrest, and close the coup risk.
CrackdownError order_crackdown(WorldState& world, std::string_view country_id);

/// "Election won (52%)" and so on, with the country name.
[[nodiscard]] std::string politics_event_text(const WorldState& world, const PoliticsEvent& event);

} // namespace gsg
