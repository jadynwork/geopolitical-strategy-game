// The Market page: what is for sale, who would deal, and what is agreed
// (gsg/sim/market.hpp holds the rules, gsg/ui/market_page.hpp the widgets).
// Portable: no Win32 or DirectX, so it can be built and drawn on Linux.
#pragma once

#include "gsg/sim/market.hpp"
#include "gsg/sim/world_state.hpp"
#include "gsg/ui/play_hud.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

namespace gsg::game {

enum class MarketAisle : std::uint8_t { Gear = 0, Troops, Tech, Goods };

/// The country menu's "Open the market", beside the gsg::DiploAction codes.
inline constexpr int k_open_market_action = 1000;

/// What the player is looking at. Lives with the window, not in the save.
struct MarketFocus {
  MarketAisle aisle = MarketAisle::Troops;
  bool selling = false;
  std::size_t item = 0;
  std::size_t first = 0;  ///< first country on view
  /// A country picked from the map: it comes first on every list.
  std::string partner;
};

void refresh_market(gsg::ui::PlayHud& hud, const gsg::WorldState& world,
                    const MarketFocus& focus);

/// Does what a click on the page asks for. Returns what happened in one line,
/// empty when only the view changed.
std::string click_market(gsg::WorldState& world, MarketFocus& focus,
                         const gsg::ui::MarketClick& click);

/// What would open a locked listing: "Sign a trade agreement first".
[[nodiscard]] std::string market_block_text(gsg::MarketBlock block, bool selling);

/// A contract that ended since `day`, in one line for the tag right of
/// the tabs. Empty when there is none that concerns the player.
[[nodiscard]] std::string market_news(const gsg::WorldState& world, std::uint64_t since_day);

}  // namespace gsg::game
