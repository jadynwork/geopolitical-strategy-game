#pragma once

/// Nuclear weapons (design map, Military and Diplomacy; D-052): what they
/// deter, how a country gets them, and what using them costs.
///
/// Arsenal   warheads, a stock. The world starts with the nine arsenals of
///           2026 (data/world/rules/arsenals.csv). Building up and cutting
///           down take years.
/// Program   a country without one can build one. It needs an industrial base,
///           money and political capital, takes about six years, and may be
///           found out on the way, sooner when foreign spies are at work there.
/// Shield    nuclear_shield, 0 to about 1: what a country's own weapons, or a
///           nuclear ally's, add to its defence in the eyes of an AI country
///           weighing a war (war_readiness, assessment.hpp). The first few
///           dozen warheads do most of the work, so a small arsenal deters
///           nearly as well as a huge one.
/// Warning   a threat to use them. It strengthens the shield for a while and
///           costs standing.
/// Strike    only in war. The target answers in kind if it can, or its nuclear
///           ally does, and the world turns on whoever went first: every
///           alliance and trade agreement ends and standing falls to the floor.
///
/// An AI country never strikes first except as a last resort: when the player
/// has overrun much of it. The risk is shown (strike_risk), and it warns
/// before. AI countries do not use nuclear weapons on each other. They only
/// start programs and build-ups in answer to the player's, so without a player
/// the arsenals stand still. All chances are seeded rolls.

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gsg {

class WorldState;

enum class NuclearPosture : std::uint8_t { Hold = 0, BuildUp, Reduce, Count };

struct Arsenal {
  std::string country;
  double warheads{0.0};
  NuclearPosture posture{NuclearPosture::Hold};
  /// 0 to 1, for a country still working on its first weapon.
  double program{0.0};
  bool pursuing{false};
  /// The world knows about the program.
  bool exposed{false};

  [[nodiscard]] friend bool operator==(const Arsenal&, const Arsenal&) = default;
};

struct NuclearWarning {
  std::string from;
  std::string to;
  std::uint64_t until{0};

  [[nodiscard]] friend bool operator==(const NuclearWarning&, const NuclearWarning&) = default;
};

enum class NuclearEventKind : std::uint8_t {
  Exposed = 0,  ///< a secret program was found out
  Armed,        ///< built its first weapons
  Warned,       ///< threatened to use them
  Struck,       ///< used them first
  Answered,     ///< used them in return
  Disarmed,     ///< gave up its last weapons
  Count,
};

struct NuclearEvent {
  std::uint64_t day{0};
  NuclearEventKind kind{NuclearEventKind::Exposed};
  std::string country;
  std::string target;
  std::string region;

  [[nodiscard]] friend bool operator==(const NuclearEvent&, const NuclearEvent&) = default;
};

struct NuclearState {
  std::vector<Arsenal> arsenals;
  std::vector<NuclearWarning> warnings;
  std::vector<NuclearEvent> events;  ///< oldest first

  [[nodiscard]] friend bool operator==(const NuclearState&, const NuclearState&) = default;
};

/// PLACEHOLDERS awaiting calibration.
struct NuclearParams {
  /// Warheads at which an arsenal's shield is half of what it can be.
  static inline double k_shield_half = 15.0;
  /// Share of an ally's shield that covers a country without its own.
  static inline double k_umbrella = 0.6;
  /// Added to the shield while a warning stands.
  static inline double k_warning_shield = 0.5;
  /// An attacker needs this much more, times the shield, over the usual ratio,
  /// and counts the defence as at least k_shield_floor · shield of its own army.
  static inline double k_shield_ratio = 4.0;
  static inline double k_shield_floor = 0.2;

  // The way to a first weapon.
  /// The mean of industrial depth and mass it takes to try.
  static inline double k_program_base = 0.40;
  static inline double k_program_capital = 2.0;
  /// Yearly progress, times (0.5 + that mean).
  static inline double k_program_rate = 0.14;
  static inline double k_program_gdp_share = 0.0015;
  /// Yearly loss of a program that was stopped.
  static inline double k_program_fade = 0.10;
  static inline double k_first_warheads = 4.0;
  /// Monthly chance of being found out: base, plus k_expose_progress times the
  /// progress, plus k_expose_spies per foreign network that sees that far.
  static inline double k_expose_base = 0.01;
  static inline double k_expose_progress = 0.03;
  static inline double k_expose_spies = 0.03;
  /// What sabotage takes off a program.
  static inline double k_sabotage_setback = 0.12;
  /// Relation lost with nuclear powers and hostile countries on being found
  /// out, and again on the first weapon.
  static inline double k_alarm_relation = 0.12;

  // Existing arsenals.
  /// Warheads a year at full mass and industrial depth.
  static inline double k_build_rate = 30.0;
  static inline double k_build_gdp_share = 0.0005;
  static inline double k_reduce_rate = 0.06;
  static inline double k_reduce_capital = 1.0;
  /// Standing it brings a month, up to a ceiling.
  static inline double k_reduce_standing_cap = 0.4;

  static inline double k_warn_capital = 1.0;
  static inline double k_warn_relation = 0.15;
  /// War exhaustion it adds to an enemy at war.
  static inline double k_warn_exhaustion = 0.10;
  static constexpr std::uint64_t k_warn_days = 180;

  // A strike on one region.
  static inline double k_strike_warheads = 5.0;
  static inline double k_strike_people = 0.25;
  static inline double k_strike_army = 0.10;
  static inline double k_strike_exhaustion = 0.40;
  static inline double k_strike_relation = 0.5;

  /// An AI country's last resort: share of its people under the player's
  /// occupation at which it warns, at which the risk begins, how much more
  /// makes it certain to reach the top, and the top monthly chance. A player
  /// who can answer in kind halves it.
  static inline double k_last_warn = 0.15;
  static inline double k_last_from = 0.30;
  static inline double k_last_span = 0.50;
  static inline double k_last_chance = 0.25;
  static inline double k_last_deterred = 0.5;

  /// An AI country this hostile answers the player's weapons with its own.
  static inline double k_ai_relation = -0.25;
  static constexpr std::size_t k_ai_max_programs = 2;
  static constexpr std::uint64_t k_month_days = 30;
  static constexpr std::size_t k_event_keep = 24;
};

struct StartingArsenal {
  std::string country;
  double warheads{0.0};
};
/// The arsenals in force (rules.hpp loads them) and the compiled defaults.
[[nodiscard]] std::span<const StartingArsenal> starting_arsenals() noexcept;
[[nodiscard]] std::vector<StartingArsenal> default_starting_arsenals();
/// Give every listed country of `world` its starting arsenal.
void seed_arsenals(WorldState& world);

[[nodiscard]] const Arsenal* find_arsenal(const WorldState& world,
                                          std::string_view country) noexcept;
[[nodiscard]] double warheads_of(const WorldState& world, std::string_view country) noexcept;
[[nodiscard]] bool nuclear_power(const WorldState& world, std::string_view country) noexcept;

struct NuclearShield {
  double strength{0.0};
  /// Whose weapons they are: the country itself, or the ally. Empty for none.
  std::string_view backer;
  bool warned{false};  ///< a warning to this attacker stands
};
/// What keeps `attacker` from attacking `country`. An empty attacker asks in
/// general.
[[nodiscard]] NuclearShield nuclear_shield(const WorldState& world, std::string_view country,
                                           std::string_view attacker = {}) noexcept;

struct NuclearResult {
  bool done{false};
  std::string message;
};

/// Why `country` cannot start a program today. Empty when it can.
[[nodiscard]] std::string program_blocked(const WorldState& world, std::string_view country);
NuclearResult start_program(WorldState& world, std::string_view country);
NuclearResult stop_program(WorldState& world, std::string_view country);
/// Years left at today's pace. 0 without a running program.
[[nodiscard]] double program_years_left(const WorldState& world, std::string_view country);
/// Yearly cost of the program or the build-up, in the country's treasury units.
[[nodiscard]] double program_cost(const WorldState& world, std::string_view country);
[[nodiscard]] double build_up_cost(const WorldState& world, std::string_view country);
/// Warheads a build-up adds a year.
[[nodiscard]] double build_up_rate(const WorldState& world, std::string_view country);
/// Monthly chance that a running program is found out.
[[nodiscard]] double exposure_chance(const WorldState& world, std::string_view country);
NuclearResult set_posture(WorldState& world, std::string_view country, NuclearPosture posture);

[[nodiscard]] std::string warning_blocked(const WorldState& world, std::string_view from,
                                          std::string_view to);
NuclearResult issue_warning(WorldState& world, std::string_view from, std::string_view to);

[[nodiscard]] std::string strike_blocked(const WorldState& world, std::string_view from,
                                         std::string_view to);
/// Who would answer a strike on `to` by `from`: itself, a nuclear ally, or
/// nobody.
[[nodiscard]] std::string_view strike_answer(const WorldState& world, std::string_view from,
                                             std::string_view to) noexcept;
NuclearResult launch_strike(WorldState& world, std::string_view from, std::string_view to);

/// Share of `country`'s people living under `occupier`.
[[nodiscard]] double overrun_share(const WorldState& world, std::string_view country,
                                   std::string_view occupier);
/// Monthly chance that `country` uses nuclear weapons on the player.
[[nodiscard]] double strike_risk(const WorldState& world, std::string_view country);

/// One day of programs, arsenals and AI reactions. Called from
/// WorldState::advance_day.
void apply_nuclear_day(WorldState& world) noexcept;

/// One line of news.
[[nodiscard]] std::string nuclear_event_text(const WorldState& world, const NuclearEvent& event,
                                             std::string_view viewer);

} // namespace gsg
