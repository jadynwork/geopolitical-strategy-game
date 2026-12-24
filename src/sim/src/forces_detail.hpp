#pragma once

// Shared by forces.cpp, equipment.cpp and company_quality.cpp.

#include "gsg/sim/forces.hpp"

#include <string>
#include <string_view>

namespace gsg {
struct RegionState;
}

namespace gsg::detail {

/// Whether `country` may buy or refit in `region`: its own and not rebelling.
[[nodiscard]] ForcesError check_own_region(const WorldState& world, std::string_view country,
                                           std::string_view region,
                                           const RegionState** out = nullptr);
/// Whether a company may be refitted or refilled now: known, not in combat,
/// in a region of its own country.
[[nodiscard]] ForcesError check_refit(const WorldState& world, const Company* company);

/// Men of the owner's army in a region no company defends.
[[nodiscard]] int region_garrison(const WorldState& world, const RegionState& region) noexcept;
/// A strike from afar (missiles.cpp) costs what the same losses, or the same
/// damage, cost in a battle.
/// `company` is null for the region's garrison.
void strike_troops(WorldState& world, const std::string& country, Company* company, int killed,
                   int wounded, int vehicles);
void strike_region(WorldState& world, const std::string& region, double damage01);

} // namespace gsg::detail
