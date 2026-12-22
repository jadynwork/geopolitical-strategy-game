// The crisis card on the Diplomacy page and the crisis tag (gsg/sim/crisis.hpp,
// D-045). Portable: no Win32 or DirectX.
#pragma once

#include "gsg/game/hud.hpp"
#include "gsg/sim/crisis.hpp"
#include "gsg/ui/play_hud.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace gsg::game {

/// Which crisis the card is on, and the answer to the player's last move.
/// Screen state only: never saved.
struct CrisisFocus {
  std::uint32_t shown = 0;
  /// The crises behind the "Other crises" buttons, in order.
  std::vector<std::uint32_t> others;
  /// The player picked this one from those buttons; it stays until another
  /// country is selected.
  std::uint32_t pinned = 0;
  std::string pinned_with;  ///< country selected at the time
  std::string reply;
  std::uint32_t reply_to = 0;
  std::uint64_t reply_day = 0;
};

/// The crisis the card should show: the one the player picked, else one with
/// the selected country, else one against the player, else the likeliest war.
[[nodiscard]] const gsg::Crisis* crisis_in_focus(const gsg::WorldState& world,
                                                 const std::optional<PlaceSelection>& selection,
                                                 const CrisisFocus& focus);

/// Fill the card, or hide it when the world is calm.
void refresh_crisis_card(gsg::ui::PlayHud& hud, const gsg::WorldState& world,
                         const std::optional<PlaceSelection>& selection, CrisisFocus& focus);

/// Act on a click on the card. True when `id` is one of its buttons.
bool click_crisis_card(gsg::ui::PlayHud& hud, gsg::WorldState& world,
                       const std::optional<PlaceSelection>& selection, CrisisFocus& focus,
                       gsg::ui::WidgetId id);

/// The tag for a threat against the player, or for how one that involved the
/// player ended in the last 30 days. False when there is neither.
bool refresh_crisis_notice(gsg::ui::PlayHud& hud, const gsg::WorldState& world);

/// Put the card on the threat against the player, whatever country is selected.
void focus_on_threat(const gsg::WorldState& world, const std::optional<PlaceSelection>& selection,
                     CrisisFocus& focus);

/// A crisis against the player that opened after `day`, so the game can stop
/// the clock for it. Null for none.
[[nodiscard]] const gsg::Crisis* new_threat_since(const gsg::WorldState& world, std::uint64_t day);

} // namespace gsg::game
