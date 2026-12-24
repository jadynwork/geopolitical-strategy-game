#pragma once

// Civil war (D-056): what an uprising is about and the ground it holds.
//
// unrest_stage() and apply_rebellion_day() (world_state.hpp) decide when a
// region rises. From that day the region has an Uprising: a handful of real
// towns (and districts, where a region has few towns), each held by the rebels
// or by the government.
//
//   insurgency  - the rebels hold about half the places and recruit;
//   civil war   - they also go on the attack: they walk into places nobody
//                 defends and assault the ones a company stands in;
//   the owner   - fights for one place at a time with its companies. Retaking
//                 the last one ends the uprising;
//   the cause   - recruits keep coming while whatever drove people to it keeps
//                 hurting. Fix it, and support for the uprising drains away;
//   secession   - only a region whose places are all in rebel hands can leave.
//
// Without a region map (many unit tests) there are no places, no Uprising is
// opened, and a rebellion behaves as it did before D-056.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace gsg {

class WorldState;
class ForcesState;
struct Company;
struct RegionGeo;
struct RegionState;
enum class UnrestCause : std::uint8_t;

/// A town of a region, biggest first (data/world/roster/region_towns.csv).
struct RegionTown {
  std::string name;
  double lat{0.0};
  double lon{0.0};
};

struct CivilWarParams {
  /// Places a region is fought over. Regions with fewer towns are filled up
  /// to k_min_places with districts of the main one.
  static constexpr std::size_t k_min_places = 3;
  static constexpr std::size_t k_max_places = 4;
  /// Days between two rebel attacks once the civil war stage is reached.
  static constexpr std::uint64_t k_attack_period_days = 8;
  /// Days of regrouping after a battle in a region before the next one.
  static constexpr std::uint64_t k_regroup_days = 3;
  /// Unrest at which the ledger of causes starts, and below which it clears.
  static inline double k_ledger_from = 0.45;
  static inline double k_ledger_clear = 0.40;
  /// Hardship (region_hardship): from this unrest, and this far over its
  /// normal level, a region feels the day's pressure by its own situation.
  static inline double k_hardship_from = 0.30;
  static inline double k_hardship_over_normal = 0.10;
  /// What being poorer than the rest of the country, more jobless, damaged by
  /// war, and plain local temper add to (or take off) 1.
  static inline double k_hardship_poverty = 0.6;
  static inline double k_hardship_jobless = 3.0;
  static inline double k_hardship_damage = 0.5;
  static inline double k_hardship_temper = 0.35;
  static inline double k_hardship_min = 0.4;
  static inline double k_hardship_max = 1.6;
  /// Recruits a day at full unrest, as a share of the force that rose, and
  /// the most the force can grow to.
  static inline double k_recruits_per_day = 0.01;
  static inline double k_strength_cap = 1.5;
  /// Unrest that drains a day while the main cause no longer adds to it.
  static inline double k_cause_met_relief = 0.006;
  /// Unrest an uprising can reach. Under 1 so that a day's pressure, or its
  /// end, still shows.
  static inline double k_unrest_ceiling = 0.95;
  /// Unrest left when the last place is retaken: just under the level where
  /// a rebellion ends.
  static inline double k_retaken_unrest = 0.35;
  /// Locals who take up arms beside the soldiers who changed sides: this many
  /// in a region of k_fighters_population people at full unrest, more or
  /// fewer with its size.
  static inline double k_local_fighters = 85.0;
  /// The same once the civil war stage has organised them: an uprising left
  /// alone digs in, and a fresh company can lose to it.
  static inline double k_organised_fighters = 135.0;
  static inline double k_fighters_population = 3.0e6;
  /// Fighters a day who come forward to replace the fallen at full unrest,
  /// while the main cause persists. Nobody does once it is fixed.
  static inline double k_rally_per_day = 1.5;
  /// Rebel fighters' quality while they are militia, and once the civil war
  /// stage has organised them around the soldiers who changed sides.
  static inline double k_militia_quality = 0.45;
  static inline double k_organised_quality = 0.9;
  /// Once organised the rebels field k_organised_trucks gun trucks. More
  /// vehicles come with each point of army strength they hold, up to the most.
  static inline double k_organised_trucks = 2.0;
  static inline double k_vehicles_per_strength = 1.0;
  static constexpr int k_max_vehicles = 2;
};

/// One town or district of a region in revolt.
struct UprisingPlace {
  std::string name;
  double lat{0.0};
  double lon{0.0};
  bool rebels{false};  ///< held by the rebels, else by the government

  [[nodiscard]] friend bool operator==(const UprisingPlace&, const UprisingPlace&) = default;
};

struct Uprising {
  std::string region;
  std::string country;  ///< who the region rose against
  std::uint64_t day_started{0};
  /// Rebel strength the day it began. Recruiting is measured against it.
  double first_strength{0.0};
  /// Local fighters killed or wounded and not yet replaced.
  double fallen{0.0};
  /// The main town first.
  std::vector<UprisingPlace> places;
  /// No battle starts here before this day.
  std::uint64_t regroup_until{0};
  /// The rebels' next attack once the civil war stage is reached.
  std::uint64_t next_attack{0};

  [[nodiscard]] std::size_t rebel_places() const noexcept;
  [[nodiscard]] friend bool operator==(const Uprising&, const Uprising&) = default;
};

enum class UprisingEventKind : std::uint8_t {
  Rose = 0,    ///< a region rebelled
  PlaceLost,   ///< the rebels took a place
  PlaceTaken,  ///< the government took one back
  PutDown,    ///< the last place was retaken
  Faded,       ///< support drained away
  Seceded,     ///< the region left the country
  Overthrown,  ///< every region was lost at once: the rebels are the government
};

/// Something that happened in a civil war, for the news and the after-war
/// story (saved, newest last).
struct UprisingEvent {
  std::uint64_t day{0};
  UprisingEventKind kind{UprisingEventKind::Rose};
  std::string country;
  std::string region;
  std::string place;  ///< PlaceLost / PlaceTaken
  /// The main cause when it rose (k_unrest_cause_count when unknown).
  std::uint8_t cause{0};

  [[nodiscard]] friend bool operator==(const UprisingEvent&, const UprisingEvent&) = default;
};
inline constexpr std::size_t k_uprising_event_keep = 64;

/// One cause's share of what drove a region to revolt.
struct GrievanceShare {
  UnrestCause cause{};
  double share01{0.0};
  /// It is still adding unrest today.
  bool still_growing{false};
};

/// What drove a region's people this far, biggest first, as shares of the
/// unrest its government's choices and conditions added since they began to
/// grumble. Empty for a calm region.
[[nodiscard]] std::vector<GrievanceShare> region_grievances(const RegionState& region);

/// The one an uprising stands or falls on: the biggest the government could do
/// something about here. Revolt spreading from other regions only counts when
/// there is nothing else. Empty for a calm region.
[[nodiscard]] std::optional<GrievanceShare> main_grievance(const RegionState& region);

/// A country's population-weighted averages its regions are held against.
struct NationalAverage {
  double gdp{0.0};
  double unemployment{0.0};
};
/// How hard national trouble lands on one region, around 1. Poor, jobless and
/// war-damaged regions feel it more, so they rise first and the rest of the
/// country may hold. Between k_hardship_min and k_hardship_max.
[[nodiscard]] double region_hardship(const RegionState& region, const NationalAverage& nation) noexcept;

/// The cause in plain words for a sentence: "unemployment", "high taxes".
[[nodiscard]] std::string_view grievance_words(UnrestCause cause) noexcept;

[[nodiscard]] const Uprising* find_uprising(const ForcesState& forces,
                                            std::string_view region) noexcept;
[[nodiscard]] Uprising* find_uprising(ForcesState& forces, std::string_view region) noexcept;

/// Rebel fighters a rebelling region puts in the field for one battle: the
/// soldiers who changed sides and, with an Uprising, the locals beside them.
/// 0 when nobody is left to fight.
[[nodiscard]] int rebel_troops(const ForcesState& forces, const RegionState& region) noexcept;
[[nodiscard]] int rebel_vehicles(const RegionState& region) noexcept;
[[nodiscard]] double rebel_quality(const RegionState& region) noexcept;

/// The places a region is fought over: its towns, biggest first, filled up
/// with districts of the main one.
[[nodiscard]] std::vector<UprisingPlace> uprising_places(const RegionGeo& geo,
                                                         std::string_view region_name);

/// True unless the government still holds a place in the region.
[[nodiscard]] bool rebels_hold_region(const ForcesState& forces, std::string_view region) noexcept;

/// What happens today between a rebelling region and its owner's company
/// standing in it. The rebels weigh all the owner's men there, not only
/// `company`.
enum class RebelContact : std::uint8_t {
  None = 0,       ///< regrouping, or the company was told to defend
  OwnerAttacks,   ///< the company goes for a place the rebels hold
  RebelsAttack,   ///< the rebels go for a place the company holds
};
struct RebelContactPlan {
  RebelContact kind{RebelContact::None};
  std::string place;  ///< empty when the region has no Uprising
};
[[nodiscard]] RebelContactPlan plan_rebel_contact(const WorldState& world,
                                                  const RegionState& region,
                                                  const Company& company);

/// Records who holds a place after a battle for it. `government_won` is false
/// for a rebel win; a stalemate changes nothing and should not be reported.
void settle_place(WorldState& world, std::string_view region, std::string_view place,
                  bool government_won);
/// The region regroups after a battle.
void begin_regroup(ForcesState& forces, std::string_view region, int rebel_casualties) noexcept;

/// One day of every uprising: the ledger of causes, new and finished
/// uprisings, recruits, support and undefended places. Runs late in
/// WorldState::advance_day, once every cause has had its say.
void apply_civil_war_day(WorldState& world);

/// Notes a region leaving with its rebels (called on secession).
void note_secession(WorldState& world, std::string_view region, std::string_view from);
/// Notes a government falling to its rebels, and closes its uprisings.
void note_overthrow(WorldState& world, std::string_view country);

} // namespace gsg
