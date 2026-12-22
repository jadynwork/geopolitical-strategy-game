// Offers from AI countries: the Offers card on the Diplomacy page and the
// card that puts one to the player (gsg/sim/offers.hpp holds the rules).
// Portable: no Win32 or DirectX, so it can be built and drawn on Linux.
#pragma once

#include "gsg/sim/offers.hpp"
#include "gsg/sim/world_state.hpp"
#include "gsg/ui/play_hud.hpp"

#include <cstdint>
#include <optional>
#include <string>

namespace gsg::game {

/// Fills the Offers card, and keeps an open offer's card up to date or closes
/// it once the offer is gone.
void refresh_offers(gsg::ui::PlayHud& hud, const gsg::WorldState& world);

/// What the card says about one offer: who, what, why, and what it brings.
[[nodiscard]] gsg::ui::DecisionView offer_view(const gsg::WorldState& world,
                                               const gsg::DiploOffer& offer);

/// Puts an open offer in front of the player and marks it seen. False when it
/// is gone.
bool show_offer(gsg::ui::PlayHud& hud, gsg::WorldState& world, std::uint32_t id);

/// The next offer the player has not been shown. While a country is
/// threatening the player only peace offers come through: the threat is first.
[[nodiscard]] std::optional<std::uint32_t> unseen_offer(const gsg::WorldState& world);

/// Accepts or declines the offer on the card, closes the card, and returns
/// what happened in one line.
std::string answer_offer(gsg::ui::PlayHud& hud, gsg::WorldState& world, bool accept);

}  // namespace gsg::game
