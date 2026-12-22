// Strategic engagement -> tactical battle setup (the manual fight), and the
// battle result back to the sim.
// Split out of src/platform/src/blank_main.cpp (fix log item 27). Portable:
// no Win32 or DirectX, so the pages can be built and drawn on Linux.
#pragma once

#include "gsg/sim/forces.hpp"
#include "gsg/sim/world_state.hpp"
#include "gsg/tactical/engagement.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace gsg::game {

  // The company's named lead squad, wounds and experience carried over from
  // its last battle (fix log item 7).
  // The company's own units and veterans (fix log item 6). A garrison has
  // no unit list, so its mix stays unknown.
gsg::tactical::ForceDesc to_force_desc(const gsg::ForceSide& side);

  // Pick the battlefield biome (arctic, jungle, industrial...) from geography.
gsg::tactical::EngagementSetup to_battle_setup(const gsg::EngagementInput& in,
                                               const gsg::RegionGeo* geo = nullptr);

// A free tactical view of `region` with no engagement: the player's company
// there (or a patrol of the player's army) on the region's ground, no enemy.
  // Prefer the strongest of the player's companies standing in the region.
gsg::tactical::EngagementSetup patrol_setup(const gsg::WorldState& world,
                                            const std::string& region,
                                            const gsg::RegionGeo* geo,
                                            std::uint64_t seed);

  // Fix log item 7: experience, damage and the lead squad go back too.
gsg::EngagementOutcome to_outcome(const gsg::tactical::EngagementResult& r);

} // namespace gsg::game
