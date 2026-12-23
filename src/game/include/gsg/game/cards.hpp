// The country and region cards, the player badge, and the info cards.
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

/// Map page: the selected country, or the player's own with nothing selected,
/// the selected state or province, and the way back to the player's country.
void refresh_country_card(gsg::ui::PlayHud& hud, const gsg::WorldState& world,
                          const gsg::ui::SimTimeController& sim_time,
                          const std::optional<PlaceSelection>& selection,
                          const gsg::data::WorldData& roster,
                          const StatIndex& debt_index,
                          const StatIndex& gdp_pc_index);

/// The player's country at the left of the top bar.
void refresh_player_badge(gsg::ui::PlayHud& hud, const gsg::WorldState& world);

/// The Military page, and the trade figures on the Market page.
void refresh_info_cards(gsg::ui::PlayHud& hud, const gsg::WorldState& world);

} // namespace gsg::game
