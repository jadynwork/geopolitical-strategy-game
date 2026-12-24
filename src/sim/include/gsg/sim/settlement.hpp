#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// How wars end (docs/INERTIA_ARCHITECTURE.md 2.8, D-046).
//
// Land taken in a war is occupied, not owned: ForcesState remembers whose it
// was (forces.hpp, Occupation). A peace deal settles it. The terms name the
// occupied regions that change hands for good; every other region the two
// countries took from each other goes back to its owner. A country weighs the
// terms by how much of itself it would lose against how badly the war is
// going for it, so the longer and better a war goes, the more it yields.

namespace gsg {

class WorldState;
struct RegionState;

struct SettlementParams {
  /// Share of itself a country would give up to end a war: the base, plus up
  /// to k_yield_exhausted as its war exhaustion nears k_peace_exhaustion,
  /// k_yield_capital once its capital has fallen, and k_yield_occupied times
  /// the share of the country under occupation. PLACEHOLDERS.
  static inline double k_yield_base = 0.05;
  static inline double k_yield_exhausted = 0.25;
  static inline double k_yield_capital = 0.35;
  static inline double k_yield_occupied = 0.25;
  /// Handing back land it took costs a country this share of that land's
  /// worth; keeping land it took is a gain at the same rate.
  static inline double k_captured_weight = 0.5;
  /// An AI country opens with this share of what it would yield, so there is
  /// room to bargain.
  static inline double k_opening_offer = 0.5;
  /// With this share of the country occupied it counts as losing, as it does
  /// when exhausted or without its capital, and yields land.
  static inline double k_losing_occupied = 0.25;
  /// Days a signed peace binds both sides. Whoever attacks before then breaks
  /// its word (Deed::BrokePeace), and AI countries start no quarrel.
  static constexpr std::uint64_t k_truce_days = 730;
};

/// What a peace deal does with the land the two sides took from each other.
struct PeaceTerms {
  /// Occupied regions that stay for good with the country holding them now,
  /// sorted by id. The rest go back. Empty is a white peace.
  std::vector<std::string> ceded;

  [[nodiscard]] friend bool operator==(const PeaceTerms&, const PeaceTerms&) = default;
};

/// One region the two countries took from each other.
struct OccupiedRegion {
  std::string region;
  std::string owner;   ///< whose it was before the war
  std::string holder;  ///< who holds it now
};

/// How a country answers a peace offer from `from`.
enum class PeaceAnswer : std::uint8_t {
  NotAtWar = 0,
  AcceptBeaten,        ///< every region it owned is occupied
  AcceptCapitalLost,   ///< its capital has fallen
  AcceptExhausted,     ///< war exhaustion reached k_peace_exhaustion
  AcceptGoalHeld,      ///< it keeps everything it went to war for
  AcceptGains,         ///< it keeps all it took and loses nothing
  AcceptLongWar,       ///< the war reached the k_ai_war_exhaustion_days stop
  AcceptDefender,      ///< it never wanted the war
  RefuseGoal,          ///< it still wants its war goal
  RefuseWinning,       ///< its army is far stronger
  RefuseTooSoon,       ///< attacked less than k_peace_min_war_days ago
  RefuseCapital,       ///< the terms take its capital
  RefuseTooMuch,       ///< the terms cost it more than it would yield
};
[[nodiscard]] constexpr bool accepts(PeaceAnswer a) noexcept {
  return a >= PeaceAnswer::AcceptBeaten && a <= PeaceAnswer::AcceptDefender;
}
/// Short reason for the screen ("it still wants its war goal").
[[nodiscard]] std::string_view peace_answer_text(PeaceAnswer answer) noexcept;

/// An answer with the scales behind it, both as shares of the country.
struct PeaceBalance {
  PeaceAnswer answer{PeaceAnswer::NotAtWar};
  double cost{0.0};   ///< what the terms cost it (0 = nothing or a gain)
  double yield{0.0};  ///< the most it would give up today
};

/// Occupied regions between the two, sorted by id.
[[nodiscard]] std::vector<OccupiedRegion> occupied_between(const WorldState& world,
                                                           std::string_view a, std::string_view b);
/// The rightful owner of a region under occupation, or empty.
[[nodiscard]] std::string_view occupied_from(const WorldState& world, std::string_view region);

/// What `to` makes of `terms` offered by `from`. The same reasons end a war
/// between two AI countries, so the player is held to the rules the AI lives by.
[[nodiscard]] PeaceBalance weigh_peace(const WorldState& world, std::string_view from,
                                       std::string_view to, const PeaceTerms& terms);
[[nodiscard]] PeaceAnswer peace_answer(const WorldState& world, std::string_view from,
                                       std::string_view to, const PeaceTerms& terms = {});
/// Offers peace on `terms` (white peace by default): settles the war when
/// `to` accepts. Returns the answer.
PeaceAnswer offer_peace(WorldState& world, std::string_view from, std::string_view to,
                        const PeaceTerms& terms = {});

/// The most `from` can ask of `to` and still hear yes: it keeps the most land
/// `to` would yield, and lets `to` keep only what it insists on. When `to`
/// refuses any peace, the terms it comes closest to taking.
[[nodiscard]] PeaceTerms best_terms(const WorldState& world, std::string_view from,
                                    std::string_view to);
/// Regions of `loser` that `taker` holds and would keep for good.
[[nodiscard]] int regions_lost(const WorldState& world, std::string_view loser,
                               std::string_view taker, const PeaceTerms& terms);
/// What AI country `from` would put to `to` today: each side keeps the war
/// goals it holds, and a side that is losing yields some of what the other
/// took. A capital never changes hands unless the war was to reclaim a
/// breakaway and nothing of it is left.
[[nodiscard]] PeaceTerms settlement_terms(const WorldState& world, std::string_view from,
                                          std::string_view to);

/// Ends the war on `terms`: ceded regions change hands for good, the others
/// the two took from each other go home, and their battles stop. Returns
/// false and changes nothing when they are not at war or a ceded region is no
/// longer occupied (the front moved).
bool apply_settlement(WorldState& world, std::string_view from, std::string_view to,
                      const PeaceTerms& terms);

/// One plain sentence for `viewer`: "You keep Sumy; they give back Gao".
[[nodiscard]] std::string peace_terms_text(const WorldState& world, std::string_view viewer,
                                           std::string_view other, const PeaceTerms& terms);
/// Region ids joined with ';', for one save key.
[[nodiscard]] std::string peace_terms_to_string(const PeaceTerms& terms);
[[nodiscard]] PeaceTerms peace_terms_from_string(std::string_view text);

/// `captor` takes the region in battle. Land of a third country it is not at
/// war with is freed and goes home instead. Returns true when the region went
/// back to its rightful owner.
bool capture_region(WorldState& world, RegionState& region, const std::string& captor);
/// Hands an occupied region back to its owner: its people calm down and any
/// revolt against the occupier ends. Returns false when it is not occupied.
bool restore_region(WorldState& world, RegionState& region);
/// Daily: land still occupied after a war ended without terms goes back, and
/// records of land that changed hands another way are dropped.
void sweep_occupations(WorldState& world);

/// Days left of the peace the two signed, 0 for none.
[[nodiscard]] std::uint64_t truce_between(const WorldState& world, std::string_view a,
                                          std::string_view b) noexcept;

/// Every region of the aggressor's goal is out of the target's hands.
[[nodiscard]] bool goal_achieved(const WorldState& world, std::string_view aggressor,
                                 std::string_view target);

} // namespace gsg
