#pragma once

/// Crises the player can talk down or face down (docs/INERTIA_ARCHITECTURE.md
/// 2.8, D-045).
///
/// An AI country's grievance opens a 60-day crisis (forces.hpp). If it still
/// stands at the deadline, war follows on a seeded roll. The player answers
/// from three separate strengths, so money alone does not settle everything:
///
///   Talk it down
///     Talks        institutional trust: each round, one a month, takes
///                  k_talks_base + k_talks_trust * trust off the grievance.
///                  Half as much with a government that wants conquest or its
///                  breakaway back.
///     A deal       the treasury: k_deal_gdp_share of GDP buys up to
///                  k_deal_relief, less when that is small change to them. It
///                  costs approval, and leaves k_deal_memory of the grievance
///                  behind: a country that was paid comes back sooner.
///   Face it down
///     Stand firm   the army: mobilised, it counts k_firm_boost more. Enough
///                  to deter them and the grievance fades every month; not
///                  enough and it only provokes them.
///     Call their bluff   settles it today. They back down or they attack; the
///                  odds of war rise with their advantage.
///
/// In a crisis between two other countries the player can mediate (talks, at
/// k_mediate_share) or back the threatened one: k_guarantee_share of the
/// player's army joins its defence, and the player joins the war if it comes.
///
/// A country the player talked or faced down leaves that target alone for a
/// while (`CrisisOutcome::respite_until`). With no player action nothing here
/// changes how AI countries behave toward each other.

#include "gsg/sim/forces.hpp"
#include "gsg/sim/world_state.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace gsg {

/// PLACEHOLDERS awaiting calibration.
struct CrisisParams {
  /// Grievance at the deadline that carries the full chance of war. At
  /// ForcesParams::k_crisis_threshold there is none; between, in proportion.
  static inline double k_full_grievance = 1.5;
  /// Most the chance of war grows past its full value as grievance rises.
  static inline double k_war_scale_max = 1.5;

  static inline double k_talks_base = 0.10;
  static inline double k_talks_trust = 0.40;
  /// Talks with a militarist government, or one that wants a breakaway back.
  static inline double k_talks_stubborn = 0.5;
  static inline double k_talks_capital = 0.5;
  static inline double k_talks_relation = 0.05;
  static constexpr std::uint64_t k_talks_wait_days = 30;
  static inline double k_mediate_share = 0.75;

  static inline double k_deal_gdp_share = 0.01;
  static inline double k_deal_relief = 0.6;
  /// Payment, as a share of the receiver's GDP, that buys the full relief,
  /// and the least a deal ever does (as a share of the full relief).
  static inline double k_deal_full_share = 0.003;
  static inline double k_deal_floor = 0.2;
  static inline double k_deal_relation = 0.10;
  static inline double k_deal_approval = 0.04;
  static inline double k_deal_memory = 0.5;

  static inline double k_firm_capital = 1.0;
  static inline double k_firm_gdp_share = 0.002;
  static inline double k_firm_boost = 0.5;
  static inline double k_firm_provocation = 0.15;

  static inline double k_guarantee_capital = 1.0;
  static inline double k_guarantee_share = 0.5;
  /// Goodwill from the country the player backs.
  static inline double k_guarantee_relation = 0.10;

  /// War chance added per time over the strength they need, and its ceiling.
  static inline double k_bluff_pressure = 0.3;
  static inline double k_bluff_max = 0.9;
  static inline double k_bluff_approval = 0.03;

  static constexpr std::uint64_t k_respite_talks_days = 180;
  static constexpr std::uint64_t k_respite_deterred_days = 365;
  static constexpr std::uint64_t k_respite_bluff_days = 365;
  static constexpr std::size_t k_outcome_keep = 32;
};

/// Whether `country` could start a war on `day`: past the opening grace
/// period and its cooldown, its capital in hand, enough ready companies.
[[nodiscard]] bool ai_can_declare_war(const WorldState& world, const CountryState& country,
                                      std::uint64_t day);

/// Whether the reason behind `crisis` holds today (the same test that builds
/// the grievance).
[[nodiscard]] bool crisis_reason_holds(const WorldState& world, const Crisis& crisis);

/// Where a crisis stands.
struct CrisisOutlook {
  /// Chance of war at the deadline if nothing else changes.
  double war_chance{0.0};
  /// The target's defence, with everyone who stands behind it, as a share of
  /// what makes the aggressor back off. 1 or more deters it.
  double defence{0.0};
  bool deterred{false};
  bool reason_holds{false};
  /// The aggressor could go to war by the deadline.
  bool can_fight{false};
  /// Grievance at the deadline.
  double grievance_end{0.0};
  std::uint64_t days_left{0};
};
[[nodiscard]] CrisisOutlook crisis_outlook(const WorldState& world, const Crisis& crisis);

enum class CrisisMove : std::uint8_t {
  Talks,
  Deal,
  StandFirm,
  CallBluff,
  Mediate,
  Guarantee,
};

struct CrisisOption {
  CrisisMove move{CrisisMove::Talks};
  bool available{false};
  /// Why it is closed. Empty when available.
  std::string why_not;
  /// Chance of war afterwards. For CallBluff, of war today.
  double war_chance{0.0};
  /// Political capital and treasury units it costs.
  double capital{0.0};
  double money{0.0};
};

/// What `actor` can do about a crisis: Talks, Deal, StandFirm and CallBluff
/// for its target; Mediate and Guarantee for anyone else. Empty for the
/// aggressor.
[[nodiscard]] std::vector<CrisisOption> crisis_options(const WorldState& world,
                                                       std::string_view actor,
                                                       const Crisis& crisis);

struct CrisisResult {
  bool done{false};
  std::string message;
};

/// Carry out one move. Re-checks the rules.
CrisisResult perform_crisis_move(WorldState& world, std::string_view actor,
                                 std::uint32_t crisis_id, CrisisMove move);

/// The open crisis with this id, or null.
[[nodiscard]] const Crisis* find_crisis(const WorldState& world, std::uint32_t id) noexcept;

/// The crisis aimed at `country`, the likeliest war first, or null.
[[nodiscard]] const Crisis* crisis_against(const WorldState& world, std::string_view country);

/// Whether `aggressor` is leaving `target` alone after a crisis it lost.
[[nodiscard]] bool in_respite(const WorldState& world, std::string_view aggressor,
                              std::string_view target) noexcept;

/// The crisis is over: record how it ended, set the grievance it leaves, and
/// drop it. When the aggressor attacked (war already declared), the country
/// that backed the target joins in; not when the target struck first. Used by the AI turn and by CallBluff.
void close_crisis(WorldState& world, std::uint32_t id, CrisisEnd how);

/// How a crisis that ends without war was settled, from what was done in it.
[[nodiscard]] CrisisEnd peaceful_end(const WorldState& world, const Crisis& crisis);

/// "Ruritania and Borduria talked it out", or "You talked Ruritania down" when
/// `viewer` is the target.
[[nodiscard]] std::string crisis_outcome_text(const WorldState& world, const CrisisOutcome& o,
                                              std::string_view viewer = {});

} // namespace gsg
