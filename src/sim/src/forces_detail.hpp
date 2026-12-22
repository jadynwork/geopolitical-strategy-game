#pragma once

// Shared by forces.cpp, equipment.cpp and company_quality.cpp.

#include "gsg/sim/forces.hpp"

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

} // namespace gsg::detail
