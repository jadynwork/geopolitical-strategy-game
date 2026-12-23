#pragma once

// Shortages and surpluses (DECISIONS.md D-059). In a new game each country
// makes its own share of the Food, Energy and Materials it uses, from the
// farmland and deposits of its regions (data/world/roster/region_geo.csv):
//
//   make / use = base + gain · richness ^ power       (capped at k_max_output)
//
//   Food       hectares of arable land per person
//   Energy     oil + gas deposit, averaged over the country's area
//   Materials  minerals + k_timber_weight · timber, averaged the same way
//
// The base part is spread over regions by population, the rest by where the
// land and deposits are, so taking an oil region takes its Energy. Better
// infrastructure, research, the matching program and resource sites raise
// output from there; war damage does not touch it directly.
//
// Regions of one country share one store of each good. Private traders sell
// what a country holds above k_export_keep_days and keep a country that runs
// out going at k_private_cover_days, which is under the one-day shortage
// line: living on the open market costs a little growth all the time. A
// government deal (diplomacy.hpp) or more output ends that; sanctions, war or
// a world shortage make it much worse.
//
// Worlds without this seeding (tests, saves from before it) keep the old
// rule: every region makes about what it uses.

#include <array>
#include <cstddef>
#include <string_view>

namespace gsg {

class WorldState;
struct RegionState;

/// Order of the three goods wherever they are indexed.
inline constexpr std::size_t k_goods_count = 3;  // food, energy, materials

struct GoodsParams {
  static inline double k_food_base = 0.15;
  static inline double k_food_gain = 2.35;
  static inline double k_food_power = 0.45;
  static inline double k_energy_base = 0.45;
  static inline double k_energy_gain = 5.4;
  static inline double k_energy_power = 0.5;
  static inline double k_materials_base = 0.5;
  static inline double k_materials_gain = 4.2;
  static inline double k_materials_power = 0.5;
  static inline double k_timber_weight = 0.5;
  /// Most a country can make, as a multiple of its own use.
  static inline double k_max_output = 4.0;
  /// Extra output at full spending on the matching program.
  static inline double k_program_output = 0.5;
  /// Extra regional output per level of a matching resource site.
  static inline double k_site_output = 0.1;
  /// A country stores at most this many days of its own use.
  static inline double k_storage_days = 180.0;
  /// Private traders export only what a country holds above this.
  static inline double k_export_keep_days = 30.0;
  /// Private imports refill a store only up to this many days.
  static inline double k_private_cover_days = 0.95;
  /// How far relations tilt whom a seller serves first (0 = not at all).
  static inline double k_private_relation = 0.5;
};

/// One country's position in one good.
struct GoodsPosition {
  double use{0.0};     ///< a day
  double output{0.0};  ///< a day, at today's stocks and spending
  double stock{0.0};
  /// Days of use in store.
  [[nodiscard]] double days() const noexcept { return use > 0.0 ? stock / use : 0.0; }
  /// Output over use: under 1 the country depends on others.
  [[nodiscard]] double self_sufficiency() const noexcept { return use > 0.0 ? output / use : 1.0; }
};

/// `good`: 0 food, 1 energy, 2 materials. Rebelling regions are left out.
[[nodiscard]] GoodsPosition goods_position(const WorldState& world, std::string_view country,
                                           std::size_t good) noexcept;

/// The stock one region is expected to hold when armies check whether their
/// country is short: a day of its own use, or the flat default of a world
/// without seeded output. A country of small regions is not short for being
/// small.
[[nodiscard]] double army_reference_stock(const RegionState& region,
                                          double RegionState::*stock) noexcept;

} // namespace gsg
