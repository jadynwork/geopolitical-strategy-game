// The Nuclear topic on the Diplomacy page and its news tag
// (gsg/sim/nuclear.hpp, D-052). Portable: no Win32 or DirectX.
#pragma once

#include "gsg/game/hud.hpp"
#include "gsg/sim/nuclear.hpp"
#include "gsg/ui/play_hud.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace gsg::game {

/// What the topic card's buttons do, and the answer to the player's last
/// order. Screen state only: never saved.
struct NuclearFocus {
  enum class Order : std::uint8_t { Start, Stop, BuildUp, Hold, Reduce, Warn, Strike };
  std::string target;         ///< the country on the card, empty for the overview
  std::vector<Order> orders;  ///< one per button, in order
  /// The country a strike was ordered on, waiting for the second click.
  std::string confirm;
  std::string reply;
  std::string reply_to;
  std::uint64_t reply_day = 0;
};

/// What stands between the player and the selected country, or the arsenals of
/// the world while none is selected.
[[nodiscard]] gsg::ui::TopicCardView nuclear_view(const gsg::WorldState& world,
                                                  const std::optional<PlaceSelection>& selection,
                                                  NuclearFocus& focus);

/// Fill the topic card while the Nuclear topic is open.
void refresh_nuclear(gsg::ui::PlayHud& hud, const gsg::WorldState& world,
                     const std::optional<PlaceSelection>& selection, NuclearFocus& focus);

/// Act on a click on the card. True when `id` was one of its buttons; refresh
/// the page after. A strike takes two clicks.
bool click_nuclear(gsg::ui::PlayHud& hud, gsg::WorldState& world, NuclearFocus& focus,
                   gsg::ui::WidgetId id);

/// The tag for nuclear news of the last 30 days, anywhere in the world. False
/// when there is none.
bool refresh_nuclear_notice(gsg::ui::PlayHud& hud, const gsg::WorldState& world);

} // namespace gsg::game
