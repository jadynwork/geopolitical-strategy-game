// The Intelligence topic on the Diplomacy page and its news tag
// (gsg/sim/espionage.hpp, D-051). Portable: no Win32 or DirectX.
#pragma once

#include "gsg/game/hud.hpp"
#include "gsg/sim/espionage.hpp"
#include "gsg/ui/play_hud.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace gsg::game {

/// What the topic card's buttons do, and the answer to the player's last
/// order. Screen state only: never saved.
struct IntelFocus {
  struct Order {
    enum class Kind : std::uint8_t { Start, Stop, Operation } kind = Kind::Start;
    gsg::SpyOp op = gsg::SpyOp::None;
  };
  std::string target;         ///< the country on the card, empty for the overview
  std::vector<Order> orders;  ///< one per button, in order
  std::string reply;
  std::string reply_to;
  std::uint64_t reply_day = 0;
};

/// The network in the selected country and what it can do, or the player's own
/// service while none is selected.
[[nodiscard]] gsg::ui::TopicCardView intel_view(const gsg::WorldState& world,
                                                const std::optional<PlaceSelection>& selection,
                                                IntelFocus& focus);

/// Fill the topic card while the Intelligence topic is open.
void refresh_intel(gsg::ui::PlayHud& hud, const gsg::WorldState& world,
                   const std::optional<PlaceSelection>& selection, IntelFocus& focus);

/// Act on a click on the card or on the strip above it. True when `id` was one
/// of their buttons; refresh the page after.
bool click_intel(gsg::ui::PlayHud& hud, gsg::WorldState& world, IntelFocus& focus,
                 gsg::ui::WidgetId id);

/// The tag for spy news of the last 30 days that concerns the player. False
/// when there is none.
bool refresh_intel_notice(gsg::ui::PlayHud& hud, const gsg::WorldState& world);

} // namespace gsg::game
