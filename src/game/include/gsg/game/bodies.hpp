// The "UN, IMF" topic on the Diplomacy page and its news tag
// (gsg/sim/world_bodies.hpp, D-053). Portable: no Win32 or DirectX.
#pragma once

#include "gsg/game/hud.hpp"
#include "gsg/sim/world_bodies.hpp"
#include "gsg/ui/play_hud.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace gsg::game {

/// What the topic card's buttons do, and the answer to the player's last
/// order. Screen state only: never saved.
struct BodiesFocus {
  enum class Order : std::uint8_t {
    VoteYes,
    VoteNo,
    LobbyYes,
    LobbyNo,
    Run,
    Loan,
    Condemn,
    Sanction,
    Authorise,
    Join,
  };
  std::string target;         ///< the country on the card, empty for the overview
  std::vector<Order> orders;  ///< one per button, in order
  std::string reply;
  std::string reply_to;
  std::uint64_t reply_day = 0;
};

/// The council and the player's place in it while nothing is selected. With a
/// country selected, the case against it and how the council would vote.
[[nodiscard]] gsg::ui::TopicCardView bodies_view(const gsg::WorldState& world,
                                                 const std::optional<PlaceSelection>& selection,
                                                 BodiesFocus& focus);

/// Fill the topic card while the topic is open.
void refresh_bodies(gsg::ui::PlayHud& hud, const gsg::WorldState& world,
                    const std::optional<PlaceSelection>& selection, BodiesFocus& focus);

/// Act on a click on the card. True when `id` was one of its buttons; refresh
/// the page after.
bool click_bodies(gsg::ui::PlayHud& hud, gsg::WorldState& world, BodiesFocus& focus,
                  gsg::ui::WidgetId id);

/// The tag for what the player has to answer (a vote on it, sanctions to join,
/// loan terms it breaks) and the council's news of the last 30 days. False
/// when there is none.
bool refresh_bodies_notice(gsg::ui::PlayHud& hud, const gsg::WorldState& world);

} // namespace gsg::game
