#pragma once

#include "gsg/text/icons.hpp"
#include "gsg/ui/ui.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace gsg::ui {

/// The Market page: a shelf of things to buy or sell on the left, everyone who
/// would deal on the right, and what is already agreed under them. The caller
/// fills it with a MarketView; the page knows nothing about the rules.

inline constexpr std::size_t k_market_aisles = 4;
inline constexpr std::size_t k_market_items = 8;
inline constexpr std::size_t k_market_rows = 8;
inline constexpr std::size_t k_market_deals = 3;

/// One card on the shelf. The whole card is its button.
struct MarketItem {
  WidgetId button = k_invalid_id;
  WidgetId icon = k_invalid_id;
  WidgetId name = k_invalid_id;
  WidgetId have = k_invalid_id;   ///< "You have 12"
  WidgetId price = k_invalid_id;  ///< best price, in large type
  WidgetId from = k_invalid_id;   ///< who offers it, or why nobody does
};

/// One country across the counter.
struct MarketRow {
  WidgetId swatch = k_invalid_id;
  WidgetId who = k_invalid_id;
  WidgetId what = k_invalid_id;
  WidgetId price = k_invalid_id;
  WidgetId button = k_invalid_id;
  WidgetId lock = k_invalid_id;    ///< padlock, when closed
  WidgetId reason = k_invalid_id;  ///< what would open it
};

/// Something already agreed: troops under contract, a delivery on its way.
struct MarketDeal {
  WidgetId icon = k_invalid_id;
  WidgetId text = k_invalid_id;
  WidgetId when = k_invalid_id;
  WidgetId button = k_invalid_id;
};

struct MarketPage {
  std::array<WidgetId, k_market_aisles> aisles{};
  WidgetId buy_btn = k_invalid_id;
  WidgetId sell_btn = k_invalid_id;
  std::array<MarketItem, k_market_items> items{};

  WidgetId counter = k_invalid_id;  ///< panel behind the rows
  WidgetId icon = k_invalid_id;
  WidgetId title = k_invalid_id;
  WidgetId note = k_invalid_id;  ///< what the thing does, one line
  std::array<MarketRow, k_market_rows> rows{};
  WidgetId none = k_invalid_id;  ///< why there are no rows
  WidgetId more_label = k_invalid_id;
  WidgetId more_btn = k_invalid_id;

  WidgetId deals_panel = k_invalid_id;
  WidgetId deals_icon = k_invalid_id;
  WidgetId deals_title = k_invalid_id;
  WidgetId deals_none = k_invalid_id;
  std::array<MarketDeal, k_market_deals> deals{};
};

struct MarketItemView {
  gsg::text::Icon icon = gsg::text::Icon::Package;
  std::string name;
  std::string have;
  TextStyle have_tone = TextStyle::Muted;
  std::string price;  ///< empty when nobody would deal
  std::string from;
};

struct MarketRowView {
  std::array<std::uint8_t, 3> color{72, 80, 90};
  std::string who;
  std::string what;
  std::string price;
  std::string action;  ///< button text; empty when closed
  std::string reason;  ///< why it is closed
};

struct MarketDealView {
  gsg::text::Icon icon = gsg::text::Icon::Clock;
  TextStyle tone = TextStyle::Muted;
  std::string text;
  std::string when;
  std::string action;  ///< empty for no button
};

struct MarketView {
  std::size_t aisle = 0;
  std::array<bool, k_market_aisles> stocked{true, true, true, true};  ///< false hides an aisle
  bool selling = false;
  std::size_t selected = 0;
  std::vector<MarketItemView> items;
  gsg::text::Icon icon = gsg::text::Icon::Package;
  std::string title;
  std::string note;
  std::vector<MarketRowView> rows;
  std::string none;  ///< shown when there are no rows
  std::string more;  ///< "1 to 8 of 42"; empty when they all fit
  std::vector<MarketDealView> deals;
};

/// What a click on the page asks for.
struct MarketClick {
  enum class What : std::uint8_t { Aisle, Buy, Sell, Item, Row, More, Deal };
  What what = What::Aisle;
  std::size_t index = 0;
};

}  // namespace gsg::ui
