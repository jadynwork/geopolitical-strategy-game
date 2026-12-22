// Inspector, player badge, viewing banner and the info cards.
// Split out of src/platform/src/blank_main.cpp (fix log item 27). Portable:
// no Win32 or DirectX, so the pages can be built and drawn on Linux.
#pragma once

#include "gsg/game/hud.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace gsg::game {

  // Trust replaces the old "Stability" line, which showed programme
  // spending (D-016); the three engine lines follow the resources row (P3b).
  // Period costs are per simulated day; the overview shows per year.
  // Mean unrest, plus the worst stage any region has reached (five stages:
  // grumbling, protests, strikes and riots, insurgency, civil war).
  // Short form, so large stocks stay inside the card.
void refresh_inspector(gsg::ui::PlayHud& hud, const gsg::WorldState& world,
                       const gsg::ui::SimTimeController& sim_time,
                       const std::optional<PlaceSelection>& selection,
                       const gsg::data::WorldData& roster,
                       const StatIndex& debt_index,
                       const StatIndex& gdp_pc_index);

void show_diplo_action(gsg::ui::PlayHud& hud, gsg::ui::WidgetId id, bool on);

// Header badge: the player's name in capitals, then its three-letter code.
  // Green marks the player's own country everywhere, as on the globe.
void refresh_player_badge(gsg::ui::PlayHud& hud, const gsg::WorldState& world);

// Banner over the country card when it shows a country other than the
// player's, with a way back. The card's swatch is green for the player.
void refresh_viewing_banner(gsg::ui::PlayHud& hud, const gsg::WorldState& world,
                            const std::optional<PlaceSelection>& selection);

// Military and trade pages: the player's latest figures, per day for flows.
  // Credible defence: what an AI weighs before it attacks (assessment.hpp):
  // the army, raised by doctrine gained since the start, plus half of each
  // ally's army.
  // Wounded heal only away from the front (P2d): a company with a quarter or
  // more of its men wounded should rotate out.
  // Colour the balance by its sign: a surplus reads good, a deficit bad.
  // Supply chains (stage 6a) and what makes them resilient (P2e).
void refresh_info_cards(gsg::ui::PlayHud& hud, const gsg::WorldState& world);

} // namespace gsg::game
