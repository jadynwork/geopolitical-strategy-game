// Diplomacy page.
// Split out of src/platform/src/blank_main.cpp (fix log item 27). Portable:
// no Win32 or DirectX, so the pages can be built and drawn on Linux.
#pragma once

#include "gsg/game/hud.hpp"
#include "gsg/sim/assessment.hpp"
#include "gsg/sim/diplomacy.hpp"
#include "gsg/sim/settlement.hpp"
#include "gsg/ui/play_hud.hpp"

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

/// The selected country and what the player can do about it, or the player's own
/// wars, allies and threats while no other country is selected.
void refresh_diplomacy(gsg::ui::PlayHud& hud, const gsg::WorldState& world,
                       const std::optional<PlaceSelection>& selection);

/// The peace the player's card proposes to `target`: the best they would take
/// that costs the player no land (or their price, after Best deal), with the
/// player's own choices on top.
[[nodiscard]] gsg::PeaceTerms peace_card_terms(const gsg::ui::PlayHud& hud,
                                               const gsg::WorldState& world,
                                               const std::string& target);
/// A click on one of the card's choices (not on Offer peace). Returns true
/// when it was one of them; refresh the page after.
bool peace_card_click(gsg::ui::PlayHud& hud, const gsg::WorldState& world,
                      const std::string& target, gsg::ui::WidgetId hit);
/// Offers the card's terms and says how it went.
[[nodiscard]] std::string offer_peace_card(const gsg::ui::PlayHud& hud, gsg::WorldState& world,
                                           const std::string& target);

/// The right-click menu for `target`: what the player can do now, each with its
/// effect in a few words. Refusals worth knowing about (an alliance, a trade
/// agreement, peace) stay as grey lines with the reason; everything else that
/// is closed is left out.
[[nodiscard]] std::vector<gsg::ui::CountryMenuEntry> country_menu_entries(
    const gsg::WorldState& world, const std::string& target);

/// "Friendly, allied, trade agreement".
[[nodiscard]] std::string country_menu_summary(const gsg::WorldState& world,
                                               const std::string& target);

/// What to tell the player after `action`: money and relation points left out,
/// because the page shows them.
[[nodiscard]] std::string country_action_text(const gsg::WorldState& world,
                                              const std::string& target, gsg::DiploAction action,
                                              const gsg::DiploResult& result);

} // namespace gsg::game
