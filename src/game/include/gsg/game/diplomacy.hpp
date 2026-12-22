// Diplomacy page.
// Split out of src/platform/src/blank_main.cpp (fix log item 27). Portable:
// no Win32 or DirectX, so the pages can be built and drawn on Linux.
#pragma once

#include "gsg/game/hud.hpp"
#include "gsg/sim/assessment.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace gsg::game {

// The reason behind the target's stance toward the player (P3d). The
// assessment walks the region map, so it is cached per pair and sim day.
[[nodiscard]] gsg::StanceReason stance_reason_cached(const gsg::WorldState& world,
                                                     const std::string& from,
                                                     const std::string& toward);

// Stance, crisis and war lines on the Diplomacy card (P3d).
  // A crisis between the target and the player first, else any of the target's.
void refresh_diplomacy_inertia(gsg::ui::PlayHud& hud, const gsg::WorldState& world,
                               const gsg::CountryState& target);

  // Each label is fixed. Offer peace only while at war; declare war only
  // while at peace. Sanctions and alliance follow the same rule.
  // AI governments legislate too; show what the target has in force.
void refresh_diplomacy(gsg::ui::PlayHud& hud, const gsg::WorldState& world,
                       const std::optional<PlaceSelection>& selection);

} // namespace gsg::game
