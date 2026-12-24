#pragma once

// Shared by forces.cpp, equipment.cpp, company_quality.cpp and naval.cpp.

#include "gsg/sim/forces.hpp"

#include <cstdint>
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

/// A strike from afar (missiles.cpp) costs what the same losses, or the same
/// damage, cost in a battle.
/// `company` is null for the region's garrison.
void strike_troops(WorldState& world, const std::string& country, Company* company, int killed,
                   int wounded, int vehicles);
void strike_region(WorldState& world, const std::string& region, double damage01);
/// May `country` enter a region owned by `owner`: its own, an ally's or an
/// enemy's at war?
[[nodiscard]] bool may_enter(const WorldState& world, std::string_view country,
                             std::string_view owner) noexcept;
/// Men in a region's own garrison.
[[nodiscard]] int garrison_troops(const WorldState& world, const RegionState& region) noexcept;
/// How much longer a km of march takes in a region: road km / this.
[[nodiscard]] double terrain_speed_factor(Terrain terrain) noexcept;
/// Soldiers lost outside a battle on land: army strength and war exhaustion.
void count_dead(WorldState& world, const std::string& country, int killed);
/// Seeded rolls.
[[nodiscard]] std::uint64_t mix64(std::uint64_t x) noexcept;
[[nodiscard]] double unit_from(std::uint64_t h) noexcept;
/// "3rd".
[[nodiscard]] std::string ordinal(std::uint32_t n);

} // namespace gsg::detail
