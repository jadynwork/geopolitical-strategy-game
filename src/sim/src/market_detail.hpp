#pragma once

// Shared by market.cpp and arms_market.cpp.

#include "gsg/sim/market.hpp"

#include <string_view>

namespace gsg {
struct CountryState;
}

namespace gsg::detail {

[[nodiscard]] bool at_war_with_anyone(const WorldState& world, std::string_view country);
/// The buyer is fighting an ally of the seller, or a country it is close to.
[[nodiscard]] bool fights_friend(const WorldState& world, std::string_view seller,
                                 std::string_view buyer);
void bump_relation(WorldState& world, std::string_view a, std::string_view b, double delta);
/// Moves money between two treasuries, the same dollars on both sides.
void pay(WorldState& world, CountryState& from, CountryState& to, double musd);
/// What stops the buyer paying: an AI country keeps a reserve.
[[nodiscard]] MarketBlock can_pay(const WorldState& world, std::string_view buyer, double musd);
/// Keeps news that concerns the player.
void tell(WorldState& world, MarketNews news);

/// One day of equipment trade: orders arrive, and sellers that fell out with
/// a buyer cut it off.
void deliver_gear(WorldState& world);
/// AI countries buy modern sets for their best company, trainers, and now and
/// then a licence.
void ai_buy_gear(WorldState& world);

} // namespace gsg::detail
