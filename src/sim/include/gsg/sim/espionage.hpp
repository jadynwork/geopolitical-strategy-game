#pragma once

/// Espionage (design map, Diplomacy; D-051): spy networks a country builds in
/// others, what they see, and what they can do there.
///
/// Two stocks, both slow to build and slow to fade:
///   Reach   one per network, in [0, 1]. It climbs toward a ceiling set by the
///           owner's skill against the target's guard, over about a year. A
///           network left alone fades over the next one. Being found out cuts
///           it to k_caught_reach of itself.
///   Skill   one per service. It starts from the country's institutions and
///           grows by running networks, faster in small countries. At
///           k_master_up a service becomes a master service for good (until
///           k_master_down): it is caught half as often.
/// Size buys the number of networks (max_networks), not their quality, and
/// money only keeps them running, so a small state with a sharp service can
/// see further than a rich careless one.
///
/// What reach gives:
///   k_reach_warn   early warning: the case a government is quietly building
///                  against you, months before it becomes a crisis, and
///                  whether it spies on you.
///   k_reach_steal  steal technology, or leak a rival's war plans (which lowers
///                  the grievance behind a crisis).
///   k_reach_damage sabotage industry, or stir up unrest.
/// Every operation shows its odds of working and of being traced first. A
/// traced one sours relations and costs world standing (reputation.hpp).
///
/// AI countries follow the same rules, but only spy on the player: those that
/// are hostile to it, threaten it or fight it. AI countries do not spy on each
/// other yet, so a world with no player is unchanged. All chances are seeded
/// rolls, the same after a load.

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace gsg {

class WorldState;

enum class SpyOp : std::uint8_t {
  None = 0,
  StealTechnology,
  LeakPlans,
  Sabotage,
  StirUnrest,
  Count,
};

struct SpyNetwork {
  std::string owner;
  std::string target;
  double reach{0.0};
  /// Paid for and growing. False: left to fade.
  bool active{true};
  SpyOp op{SpyOp::None};
  std::uint64_t op_ends{0};
  /// No new operation before this day.
  std::uint64_t rest_until{0};

  [[nodiscard]] friend bool operator==(const SpyNetwork&, const SpyNetwork&) = default;
};

struct SpyService {
  std::string country;
  double skill{0.0};
  bool master{false};

  [[nodiscard]] friend bool operator==(const SpyService&, const SpyService&) = default;
};

enum class SpyEvent : std::uint8_t {
  Worked = 0,      ///< the operation did what it was for
  Failed,          ///< it came to nothing
  NetworkFound,    ///< the target's guard found the network
  BecameMaster,    ///< the service became a master service
  Count,
};

/// News, kept for a while (saved, so the log survives a load).
struct SpyReport {
  std::uint64_t day{0};
  std::string owner;
  std::string target;
  SpyEvent event{SpyEvent::Worked};
  SpyOp op{SpyOp::None};
  /// The target knows who did it.
  bool traced{false};
  std::string region;  ///< where, for sabotage and unrest

  [[nodiscard]] friend bool operator==(const SpyReport&, const SpyReport&) = default;
};

struct EspionageState {
  std::vector<SpyNetwork> networks;
  std::vector<SpyService> services;
  std::vector<SpyReport> reports;  ///< oldest first

  [[nodiscard]] friend bool operator==(const EspionageState&, const EspionageState&) = default;
};

/// PLACEHOLDERS awaiting calibration.
struct EspionageParams {
  // Skill: k_skill_base + k_skill_trust · institutional trust at the start.
  static inline double k_skill_base = 0.15;
  static inline double k_skill_trust = 0.35;
  /// Yearly gain per running network, times (1 − skill) · (1.5 − mass).
  static inline double k_skill_gain = 0.06;
  static inline double k_skill_per_success = 0.03;
  /// Yearly loss, down to the start, with nothing running.
  static inline double k_skill_decay = 0.02;
  static inline double k_master_up = 0.60;
  static inline double k_master_down = 0.45;
  /// A master service is caught this share as often.
  static inline double k_master_caught = 0.5;

  /// Networks a country can run: 1 + k_slots_mass · mass, rounded.
  static inline double k_slots_mass = 4.0;

  // Reach climbs k_reach_rate a year of the way to its ceiling:
  // k_ceiling_base + k_ceiling_skill · skill − k_ceiling_guard · guard.
  static inline double k_reach_rate = 2.5;
  static inline double k_ceiling_base = 0.45;
  static inline double k_ceiling_skill = 0.9;
  static inline double k_ceiling_guard = 0.6;
  /// Yearly loss of a network left alone.
  static inline double k_reach_fade = 0.7;
  static inline double k_reach_gone = 0.02;
  static inline double k_caught_reach = 0.4;
  /// Yearly cost of one running network, share of the owner's GDP.
  static inline double k_network_gdp_share = 0.00005;

  // Guard, how hard a country is to spy on.
  static inline double k_guard_base = 0.25;
  /// An autocracy watches everybody; a hybrid regime does so by half.
  static inline double k_guard_autocracy = 0.25;
  static inline double k_guard_policing = 0.35;
  static inline double k_guard_trust = 0.25;
  static inline double k_guard_skill = 0.25;
  static inline double k_guard_corruption = 0.20;
  /// Monthly chance a network is found: k_found_month · guard / (0.5 + skill).
  static inline double k_found_month = 0.05;

  static inline double k_reach_warn = 0.20;
  static inline double k_reach_steal = 0.35;
  static inline double k_reach_damage = 0.45;

  // Odds of an operation.
  static inline double k_works_base = 0.25;
  static inline double k_works_reach = 0.6;
  static inline double k_works_skill = 0.4;
  static inline double k_works_guard = 0.5;
  static inline double k_traced_quiet = 0.15;  ///< research, war plans
  static inline double k_traced_loud = 0.30;   ///< sabotage, unrest
  static inline double k_traced_guard = 0.5;
  static inline double k_traced_skill = 0.35;

  static inline double k_op_capital = 0.5;
  static inline double k_op_gdp_share = 0.0001;
  static constexpr std::uint64_t k_op_days = 60;
  static constexpr std::uint64_t k_op_rest_days = 90;

  /// Share of the lead in industrial depth a theft closes, and the most it
  /// brings.
  static inline double k_steal_share = 0.10;
  static inline double k_steal_max = 0.02;
  /// A lead smaller than this is not worth a theft.
  static inline double k_steal_min_gap = 0.05;
  /// A country learns from one theft at a time: after one that worked, days
  /// before its industry has use for the next, wherever it comes from.
  static constexpr std::uint64_t k_steal_learn_days = 365;
  static inline double k_leak_relief = 0.5;
  static inline double k_sabotage_damage = 0.10;
  static inline double k_sabotage_stock = 0.25;
  static inline double k_unrest_push = 0.12;

  static inline double k_found_relation = 0.08;
  static inline double k_traced_relation_quiet = 0.12;
  static inline double k_traced_relation_loud = 0.25;

  /// AI: relation at which it starts a network in the player's country, and
  /// how many of them do so at once.
  static inline double k_ai_relation = -0.25;
  static constexpr std::size_t k_ai_max_on_player = 3;
  static constexpr std::uint64_t k_ai_first_day = 180;
  static constexpr std::uint64_t k_month_days = 30;
  static constexpr std::size_t k_report_keep = 24;
};

/// Skill now: the service's stock, or the starting level when it has none yet.
[[nodiscard]] double spy_skill(const WorldState& world, std::string_view country);
[[nodiscard]] bool master_service(const WorldState& world, std::string_view country) noexcept;
/// How hard `country` is to spy on, in [0.05, 0.95].
[[nodiscard]] double spy_guard(const WorldState& world, std::string_view country);
/// Networks it can run at once.
[[nodiscard]] int max_networks(const WorldState& world, std::string_view country) noexcept;
[[nodiscard]] int running_networks(const WorldState& world, std::string_view country) noexcept;

[[nodiscard]] const SpyNetwork* find_network(const WorldState& world, std::string_view owner,
                                             std::string_view target) noexcept;
/// 0 when there is no network.
[[nodiscard]] double spy_reach(const WorldState& world, std::string_view owner,
                               std::string_view target) noexcept;
/// Where a network in `target` would settle.
[[nodiscard]] double reach_ceiling(const WorldState& world, std::string_view owner,
                                   std::string_view target);
/// Yearly cost of one network, in the owner's treasury units.
[[nodiscard]] double network_cost(const WorldState& world, std::string_view owner);

struct SpyResult {
  bool done{false};
  std::string message;
};

/// Start a network, or pay for a fading one again.
SpyResult start_network(WorldState& world, std::string_view owner, std::string_view target);
/// Stop paying for it. It fades over the next year.
SpyResult stop_network(WorldState& world, std::string_view owner, std::string_view target);

struct SpyOpOption {
  SpyOp op{SpyOp::None};
  bool available{false};
  /// Why it is closed. Empty when available.
  std::string why_not;
  double works{0.0};
  double traced{0.0};
  double capital{0.0};
  double money{0.0};
};

/// Every operation `owner` could run in `target`, open or not.
[[nodiscard]] std::vector<SpyOpOption> spy_options(const WorldState& world,
                                                   std::string_view owner,
                                                   std::string_view target);
/// Order one. Re-checks the rules; it ends k_op_days later.
SpyResult start_operation(WorldState& world, std::string_view owner, std::string_view target,
                          SpyOp op);

/// What a network lets its owner know.
struct SpyInsight {
  /// Reach is high enough to know anything.
  bool sees{false};
  /// They are building a case against the owner that is not a crisis yet, how
  /// far along it is (1 opens a crisis), and days until it would open.
  double case_against{0.0};
  std::uint64_t days_to_crisis{0};
  /// They run a network in the owner's country.
  bool spies_on_us{false};
};
[[nodiscard]] SpyInsight spy_insight(const WorldState& world, std::string_view owner,
                                     std::string_view target);

/// One day of every network. Called from WorldState::advance_day after the
/// forces day.
void apply_espionage_day(WorldState& world) noexcept;

/// "Steal technology"
[[nodiscard]] std::string_view spy_op_name(SpyOp op) noexcept;
/// One line of news as `viewer` sees it. Empty when it is not theirs to know:
/// a failed foreign operation, or their enemy's own business.
[[nodiscard]] std::string spy_report_text(const WorldState& world, const SpyReport& report,
                                          std::string_view viewer);

} // namespace gsg
