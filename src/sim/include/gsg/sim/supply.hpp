#pragma once

// HQ, supply depots and the supply trace (fix log item 17;
// docs/INERTIA_ARCHITECTURE.md 2.9). A country's capital is its national HQ
// and a supply source; supply depots it builds are more. Supply runs freely
// through the connected regions it and its allies hold, and only a limited
// distance past them into enemy ground. Companies out of supply lose morale
// and men, and cannot heal wounded or refit vehicles. Held ground with no
// overland route to a source (an island, an exclave) is supplied by sea
// unless it touches enemy ground. Derived each day from
// saved state; nothing here is saved except the depots.

#include "gsg/sim/forces.hpp"

#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace gsg {

class WorldState;
struct RegionState;

/// One country's supply level per region, indexed like RegionMap::regions.
struct SupplyMap {
  std::string country;
  /// [0, 1]: 1 on the network, fading past its edge, 0 out of reach.
  std::vector<float> level;
  /// True for regions on the network (held, connected to a source).
  std::vector<std::uint8_t> on_network;
  /// False when the country has no source: no capital held, no depot.
  bool has_source{false};

  /// Supply in a region (1 for a region not on the map, or an empty map).
  [[nodiscard]] double at(const RegionMap& map, std::string_view region) const noexcept;
};

/// Who holds each map region, built once and shared by many traces.
struct SupplyIndex {
  explicit SupplyIndex(const WorldState& world);
  /// RegionState per RegionMap index (null where the world has none).
  std::vector<const RegionState*> by_map;
  /// Map indices each country holds, in world region order.
  std::unordered_map<std::string, std::vector<std::uint32_t>> held;
};

/// Traces `country`'s supply over the region map. Deterministic: same world,
/// same result. An empty map (no region map loaded) gives every region 1.
[[nodiscard]] SupplyMap trace_supply(const WorldState& world, std::string_view country);
[[nodiscard]] SupplyMap trace_supply(const WorldState& world, const SupplyIndex& index,
                                     std::string_view country);

/// Supply for one company where it stands now (traces its owner's network).
[[nodiscard]] double company_supply(const WorldState& world, const Company& company);

/// Price of a depot in treasury units for `country`.
[[nodiscard]] double depot_cost_money(const WorldState& world, std::string_view country) noexcept;

/// Depots in regions `country` holds now.
[[nodiscard]] int depots_held(const WorldState& world, std::string_view country);

/// Builds a supply depot in one of `country`'s own regions, not in
/// rebellion. Pays from the treasury at once.
PurchaseResult build_depot(WorldState& world, std::string_view country, std::string_view region);

/// Running cost of the depots `country` holds, $M a year.
[[nodiscard]] double depot_upkeep_musd_year(const WorldState& world, std::string_view country);

/// Army goods (fix log item 19): how well a country's national stock of one
/// good covers its armies, in [0, 1]. 1 at or above
/// ForcesParams::k_army_short_coverage of the reference stock
/// (army_reference_stock in goods.hpp), falling to 0 when the stock is gone.
[[nodiscard]] double army_goods_cover(const WorldState& world, std::string_view country,
                                      double RegionState::*stock);

/// Takes `amount` of one good from `country`'s regions in proportion to what
/// each holds (less when they run short). Returns what was taken.
double draw_national_stock(WorldState& world, std::string_view country,
                           double RegionState::*stock, double amount);

/// AI: at war, builds a depot on the network next to its worst-supplied
/// company when it can afford one (up to ForcesParams::k_ai_max_depots).
void ai_build_depot(WorldState& world, std::string_view country);

} // namespace gsg
