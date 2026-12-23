#pragma once
// How AI countries read each other's strength (INERTIA_ARCHITECTURE.md 2.7,
// phase P2f): national gravity, a monthly pair assessment that moves AI
// stances with a stated reason, the "rising power" defensive reaction, and
// the war-readiness check #90's declarations use.
//
// Every signal is measured against the country's calibrated stocks, so the
// 2026 world as it starts stays the equilibrium: only change since day one
// moves AI behaviour. Nothing here is saved; stances are (they already were).

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace gsg {

class WorldState;
struct CountryState;
struct Crisis;
struct InertiaState;

struct AssessmentParams {
  // --- Gravity --------------------------------------------------------------
  /// G = mass · (w_e · depth + w_l · trust + w_m · doctrine).
  static inline double k_gravity_economy = 1.0 / 3.0;
  static inline double k_gravity_legitimacy = 1.0 / 3.0;
  static inline double k_gravity_military = 1.0 / 3.0;
  /// gravity_slow follows G with this time constant (days).
  static inline double k_gravity_slow_days = 365.0;

  // --- Pair assessment (monthly, salient countries only) --------------------
  /// Besides neighbours and allies, every AI looks at this many of the
  /// highest-gravity countries.
  static constexpr std::size_t k_salient_top = 10;
  /// Stance offset = k_dependency · dependency + k_security · security
  ///   + k_trust · trust − k_threat · threat, clamped to ±k_stance_max.
  static inline double k_dependency = 8.0;
  static inline double k_security = 2.5;
  static inline double k_trust = 1.0;
  static inline double k_threat = 2.0;
  static inline double k_stance_max = 0.6;
  /// A trade agreement in force adds this much to the AI's stance toward its
  /// partner (reason: trade), so the warmth it builds is not undone by the
  /// AI's next monthly reassessment.
  static inline double k_trade_pact = 0.2;
  /// World standing (reputation.hpp) counts this much: a country that breaks
  /// its word is trusted less by everyone.
  static inline double k_reputation = 0.6;
  /// Offsets smaller than this leave the stance at zero, so a world nobody
  /// pushes keeps its relations exactly as before.
  static inline double k_stance_deadband = 0.02;
  /// Indispensable supplier: a positive dependency counts this much more per
  /// tier.
  static inline double k_indispensable_dependency = 0.5;
  /// Threat from a non-neighbour that can project power (Forward Basing or
  /// the Credible deterrent ratchet), against 1 for a neighbour.
  static inline double k_far_projection = 0.3;
  /// Security pull from a distant power without either: this share.
  static inline double k_security_unprojected = 0.5;
  /// An ally's security pull counts this much more.
  static inline double k_security_allied = 1.5;

  // --- Rising power (defensive reaction) ------------------------------------
  /// A neighbour is rising when its gravity runs this far above its own
  /// one-year average (as a share of that average) while its threat grows.
  static inline double k_rising_gravity = 0.02;
  /// Military target added at k_rising_full or more.
  static inline double k_rising_military = 0.06;
  static inline double k_rising_full = 0.06;

  // --- War readiness (#90) ---------------------------------------------------
  /// Defence = target army × (1 + doctrine above its start) + this share of
  /// each ally's army.
  static inline double k_allied_projection = 0.5;
  /// The same share for an ally that projects power (Forward Basing or a
  /// credible deterrent): its army can really get there (D-057).
  static inline double k_allied_projection_far = 0.8;
  /// Army ratio an AI needs to attack an Indispensable supplier it trades
  /// with (losing the supplies weighs against the war).
  static inline double k_supplier_ratio = 3.0;
};

/// Why an AI's stance toward a country moved.
enum class StanceReason : std::uint8_t {
  None = 0,
  Trade,        ///< it depends on the other's industry
  Security,     ///< a credible, trusted power to lean on
  Trust,        ///< the other's institutions earned it
  Threat,       ///< the other's military worries it
  RisingPower,  ///< a fast-rising neighbour with a growing army
  Reputation,   ///< broken promises, caught spies (reputation.hpp)
};

/// "trade", "security", "trust", "threat", "rising power", "reputation"
/// (empty for None).
[[nodiscard]] std::string_view stance_reason_name(StanceReason reason) noexcept;

/// National gravity from the stocks (0 when unseeded).
[[nodiscard]] double national_gravity(const InertiaState& n) noexcept;

/// One AI's reading of one other country (all terms are change since start).
struct PairAssessment {
  double dependency{0.0};
  double security{0.0};
  double trust{0.0};
  double threat{0.0};
  /// Stance offset the AI takes toward the other (0 inside the deadband).
  double stance{0.0};
  StanceReason reason{StanceReason::None};
  bool neighbour{false};
  bool rising{false};
};

/// Land neighbours per country index (by world country order); empty lists
/// when the world has no region map.
[[nodiscard]] std::vector<std::vector<std::size_t>> land_neighbours(const WorldState& world);

/// The pure pair assessment (2.7). `share` is the other's share of world
/// dollar GDP at calibration.
[[nodiscard]] PairAssessment assess_pair(const WorldState& world, const CountryState& from,
                                         const CountryState& toward, bool neighbour,
                                         double share) noexcept;

/// The same, looked up by id (for the Diplomacy page and tests): recomputed
/// from the current state, so it explains the stance the AI would take now.
[[nodiscard]] PairAssessment assess_pair(const WorldState& world, std::string_view from_id,
                                         std::string_view toward_id);

/// Military slider the AI adds for its fast-rising neighbours (0..k_rising_military).
[[nodiscard]] double rising_power_military(const WorldState& world, std::size_t country_index,
                                           const std::vector<std::vector<std::size_t>>& neighbours);

/// What an attacker weighs a country's defence at: its army, raised by doctrine
/// gained since the start, plus part of each ally's army (`attacker` left out).
[[nodiscard]] double credible_defence(const WorldState& world, const CountryState& target,
                                      std::string_view attacker = {}) noexcept;

/// Whether `aggressor` could attack `target` now: its army against the
/// target's credible defence and allied projection, with the margin #90 asks
/// (or the Credible deterrent's).
struct WarReadiness {
  double own{0.0};
  double defence{0.0};
  double ratio_needed{0.0};
  /// Nuclear shield over the target, already counted above (nuclear.hpp).
  double nuclear{0.0};
  bool deterred{true};
};
[[nodiscard]] WarReadiness war_readiness(const WorldState& world, const CountryState& aggressor,
                                         const CountryState& target) noexcept;
/// The same with the target's posture taken from `crisis` instead of the open
/// crisis between the two (null for none), to weigh a move before it is made.
[[nodiscard]] WarReadiness war_readiness(const WorldState& world, const CountryState& aggressor,
                                         const CountryState& target,
                                         const Crisis* crisis) noexcept;

} // namespace gsg
