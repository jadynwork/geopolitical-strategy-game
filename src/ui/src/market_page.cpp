// The Market page's widgets and layout (gsg/ui/market_page.hpp).
#include "gsg/ui/play_hud.hpp"

#include "gsg/text/raster.hpp"

#include <algorithm>
#include <utility>

namespace gsg::ui {
namespace {

using gsg::text::Icon;

constexpr int k_pad = 10;
constexpr int k_gap = 8;
constexpr int k_aisle_h = 30;
constexpr int k_aisle_pad = 16;
constexpr int k_side_btn_w = 74;
constexpr int k_item_icon = 26;
/// A card with this much height has room for a large picture in the middle.
constexpr int k_tall_card = 240;
constexpr int k_tall_icon = 72;
constexpr int k_price_px = 18;
constexpr int k_row_h = 30;
constexpr int k_row_btn_w = 58;
constexpr int k_row_btn_h = 23;
constexpr int k_price_w = 66;
constexpr int k_swatch_w = 16;
constexpr int k_swatch_h = 11;
constexpr int k_deal_h = 26;
constexpr int k_deal_btn_w = 84;
constexpr int k_z_panel = 20;
constexpr int k_z_label = 21;
constexpr int k_z_button = 22;
/// On top of a shelf card, which is itself a button.
constexpr int k_z_on_button = 23;

[[nodiscard]] int cell() noexcept { return gsg::text::cell_height(); }
[[nodiscard]] int band() noexcept { return k_pad + cell() + 7; }

[[nodiscard]] int text_width(const Ui& ui, WidgetId id) {
  const auto* w = ui.find(id);
  return w ? gsg::text::measure(w->text, text_pixel_size(*w)).width : 0;
}

[[nodiscard]] bool shown(const PlayHud& hud, WidgetId id) {
  return std::find(hud.content_hidden.begin(), hud.content_hidden.end(), id) ==
         hud.content_hidden.end();
}

/// Puts a label at (x, y), cut to `max_w`.
void place_text(Ui& ui, WidgetId id, int x, int y, int max_w) {
  const auto* w = ui.find(id);
  if (!w) return;
  if (text_width(ui, id) > max_w) {
    (void)ui.set_label_text(id, elide(w->text, std::max(0, max_w), text_pixel_size(*w)));
  }
  (void)ui.set_bounds(id, {x, y, 0, 0});
}

/// Returns the room the icon takes, with the gap after it.
int place_icon(Ui& ui, WidgetId id, int x, int y, int size) {
  const auto* w = ui.find(id);
  const int width = w && gsg::text::icon_font_enabled()
                        ? gsg::text::measure_icon(w->icon, size).width
                        : 0;
  (void)ui.set_bounds(id, {x, y, width, width > 0 ? size : 0});
  return width > 0 ? width + 7 : 0;
}

void place_panel(Ui& ui, WidgetId id, Rect bounds) {
  (void)ui.set_bounds(id, bounds);
  if (auto* w = ui.find(id)) w->divider = band();
}

/// Aisles on the left, Buy and Sell on the right. Returns the y under them.
int place_aisles(PlayHud& hud, int x, int y, int w) {
  auto& ui = hud.ui;
  const MarketPage& page = hud.market;
  int at = x;
  for (const WidgetId id : page.aisles) {
    if (!shown(hud, id)) continue;
    const auto* b = ui.find(id);
    const int icon = b && gsg::text::icon_font_enabled()
                         ? gsg::text::measure_icon(b->icon, cell()).width + 6
                         : 0;
    const int bw = text_width(ui, id) + icon + 2 * k_aisle_pad;
    (void)ui.set_bounds(id, {at, y, bw, k_aisle_h});
    at += bw + 4;
  }
  (void)ui.set_bounds(page.sell_btn, {x + w - k_side_btn_w, y, k_side_btn_w, k_aisle_h});
  (void)ui.set_bounds(page.buy_btn, {x + w - 2 * k_side_btn_w - 2, y, k_side_btn_w, k_aisle_h});
  return y + k_aisle_h + k_gap;
}

void place_item(PlayHud& hud, const MarketItem& item, const Rect& card) {
  auto& ui = hud.ui;
  (void)ui.set_bounds(item.button, card);
  const int x = card.x + k_pad + 2;
  const int inner = card.width - 2 * k_pad - 4;
  int y = card.y + k_pad + 2;
  if (card.height >= k_tall_card) {
    const int icon = place_icon(ui, item.icon, x, y, k_tall_icon) - 7;
    (void)place_icon(ui, item.icon, card.x + (card.width - icon) / 2,
                     card.y + (card.height - k_tall_icon) / 2, k_tall_icon);
    place_text(ui, item.name, x, y, inner);
    y += cell() + 8;
  } else {
    const int icon = place_icon(ui, item.icon, x, y, k_item_icon);
    place_text(ui, item.name, x + icon, y + (k_item_icon - cell()) / 2, inner - icon);
    y += k_item_icon + 8;
  }
  place_text(ui, item.have, x, y, inner);
  const int from_y = card.y + card.height - k_pad - cell();
  place_text(ui, item.from, x, from_y, inner);
  place_text(ui, item.price, x, from_y - k_price_px - 7, inner);
}

void place_counter(PlayHud& hud, const Rect& panel) {
  auto& ui = hud.ui;
  const MarketPage& page = hud.market;
  place_panel(ui, page.counter, panel);
  const int x = panel.x + k_pad;
  const int right = panel.x + panel.width - k_pad;
  const int icon = place_icon(ui, page.icon, x, panel.y + k_pad, cell());
  place_text(ui, page.title, x + icon, panel.y + k_pad, right - x - icon);
  const int note_x = x + icon + text_width(ui, page.title) + 12;
  place_text(ui, page.note, note_x, panel.y + k_pad, right - note_x);
  int y = panel.y + band() + 5;
  place_text(ui, page.none, x, y + (k_row_h - cell()) / 2, right - x);
  for (const auto& row : page.rows) {
    if (!shown(hud, row.who)) continue;
    const int text_y = y + (k_row_h - cell()) / 2;
    (void)ui.set_bounds(row.swatch, {x, y + (k_row_h - k_swatch_h) / 2, k_swatch_w, k_swatch_h});
    const int who_x = x + k_swatch_w + 8;
    int end = right;
    if (shown(hud, row.button)) {
      (void)ui.set_bounds(row.button, {right - k_row_btn_w, y + (k_row_h - k_row_btn_h) / 2,
                                       k_row_btn_w, k_row_btn_h});
      const int price_r = right - k_row_btn_w - 10;
      place_text(ui, row.price, price_r - text_width(ui, row.price), text_y, k_price_w);
      end = price_r - k_price_w;
    } else {
      const int half = (right - who_x) / 2;
      const int rw = std::min(half, text_width(ui, row.reason));
      place_text(ui, row.reason, right - rw, text_y, half);
      const auto* reason = ui.find(row.reason);
      const int reason_x = reason ? right - text_width(ui, row.reason) : right;
      (void)ui.set_bounds(row.reason, {reason_x, text_y, 0, 0});
      end = reason_x - cell() - 5;
      (void)place_icon(ui, row.lock, end, text_y, cell());
    }
    // The name first; what they offer takes the room that is left.
    place_text(ui, row.who, who_x, text_y, end - 10 - who_x);
    const int what_x = std::max(who_x + text_width(ui, row.who) + 10, who_x + 118);
    place_text(ui, row.what, what_x, text_y, end - 8 - what_x);
    y += k_row_h;
  }
  const int more_y = panel.y + panel.height - k_pad - k_row_btn_h;
  (void)ui.set_bounds(page.more_btn, {right - k_row_btn_w, more_y, k_row_btn_w, k_row_btn_h});
  place_text(ui, page.more_label, x + k_swatch_w + 8, more_y + (k_row_btn_h - cell()) / 2,
             right - k_row_btn_w - 10 - x - k_swatch_w - 8);
}

void place_deals(PlayHud& hud, const Rect& panel) {
  auto& ui = hud.ui;
  const MarketPage& page = hud.market;
  place_panel(ui, page.deals_panel, panel);
  const int x = panel.x + k_pad;
  const int right = panel.x + panel.width - k_pad;
  const int icon = place_icon(ui, page.deals_icon, x, panel.y + k_pad, cell());
  place_text(ui, page.deals_title, x + icon, panel.y + k_pad, right - x - icon);
  int y = panel.y + band() + 4;
  place_text(ui, page.deals_none, x, y + (k_deal_h - cell()) / 2, right - x);
  for (const auto& deal : page.deals) {
    if (!shown(hud, deal.text)) continue;
    const int text_y = y + (k_deal_h - cell()) / 2;
    int end = right;
    if (shown(hud, deal.button)) {
      end -= k_deal_btn_w;
      (void)ui.set_bounds(deal.button, {end, y + (k_deal_h - 22) / 2, k_deal_btn_w, 22});
      end -= 10;
    }
    end -= text_width(ui, deal.when);
    place_text(ui, deal.when, end, text_y, right - end);
    const int text_x = x + place_icon(ui, deal.icon, x, text_y, cell());
    place_text(ui, deal.text, text_x, text_y, end - 10 - text_x);
    y += k_deal_h;
  }
}

}  // namespace

void build_market_page(PlayHud& hud) {
  auto& ui = hud.ui;
  MarketPage& page = hud.market;
  const auto keep = [&](WidgetId id) {
    hud.page_members.emplace_back(id, PlayTab::Trade);
    return id;
  };
  const auto label = [&](TextStyle style, int z = k_z_label) {
    return keep(ui.add_label(0, 0, "", z, style));
  };
  const auto icon = [&](Icon glyph, TextStyle style, int z = k_z_label) {
    return keep(ui.add_icon(0, 0, glyph, cell(), z, style));
  };
  const auto button = [&](const char* text) {
    return keep(ui.add_button({0, 0, 10, 10}, text, k_z_button));
  };
  const auto panel = [&] { return keep(ui.add_panel({0, 0, 10, 10}, k_z_panel)); };

  static constexpr std::pair<const char*, Icon> k_aisle[] = {
      {"Weapons and vehicles", Icon::Tank},
      {"Troops for hire", Icon::Squad},
      {"Technology", Icon::Certificate},
      {"Food, energy, materials", Icon::Package},
  };
  static_assert(std::size(k_aisle) == k_market_aisles);
  for (std::size_t i = 0; i < k_market_aisles; ++i) {
    page.aisles[i] = button(k_aisle[i].first);
    if (auto* w = ui.find(page.aisles[i])) {
      w->icon = k_aisle[i].second;
      w->has_icon = true;
    }
  }
  page.buy_btn = button("Buy");
  page.sell_btn = button("Sell");
  for (auto& item : page.items) {
    item.button = button("");
    item.icon = icon(Icon::Package, TextStyle::Accent, k_z_on_button);
    item.name = label(TextStyle::Heading, k_z_on_button);
    item.have = label(TextStyle::Muted, k_z_on_button);
    item.price = label(TextStyle::Heading, k_z_on_button);
    (void)ui.set_text_size(item.price, k_price_px);
    item.from = label(TextStyle::Muted, k_z_on_button);
    for (const WidgetId id : {item.icon, item.name, item.have, item.price, item.from}) {
      if (auto* w = ui.find(id)) w->click_through = true;
    }
  }
  page.counter = panel();
  page.icon = icon(Icon::Package, TextStyle::Heading);
  page.title = label(TextStyle::Heading);
  page.note = label(TextStyle::Muted);
  for (auto& row : page.rows) {
    row.swatch = keep(ui.add_panel({0, 0, k_swatch_w, k_swatch_h}, k_z_label));
    row.who = label(TextStyle::Body);
    row.what = label(TextStyle::Muted);
    row.price = label(TextStyle::Heading);
    row.button = button("Buy");
    row.lock = icon(Icon::Lock, TextStyle::Muted);
    row.reason = label(TextStyle::Muted);
  }
  page.none = label(TextStyle::Muted);
  page.more_label = label(TextStyle::Muted);
  page.more_btn = button("More");
  page.deals_panel = panel();
  page.deals_icon = icon(Icon::Clock, TextStyle::Heading);
  page.deals_title = label(TextStyle::Heading);
  (void)ui.set_label_text(page.deals_title, "Agreed");
  page.deals_none = label(TextStyle::Muted);
  for (auto& deal : page.deals) {
    deal.icon = icon(Icon::Clock, TextStyle::Muted);
    deal.text = label(TextStyle::Body);
    deal.when = label(TextStyle::Muted);
    deal.button = button("");
  }
  set_market(hud, {});
}

void set_market(PlayHud& hud, const MarketView& view) {
  auto& ui = hud.ui;
  const MarketPage& page = hud.market;
  const auto button_text = [&](WidgetId id, const std::string& text) {
    if (auto* w = ui.find(id)) w->text = text;
  };
  const auto select = [&](WidgetId id, bool on) {
    if (auto* w = ui.find(id)) w->selected = on;
  };
  const auto set_icon = [&](WidgetId id, Icon icon) {
    if (auto* w = ui.find(id)) w->icon = icon;
  };
  for (std::size_t i = 0; i < page.aisles.size(); ++i) {
    select(page.aisles[i], i == view.aisle);
    set_content_visible(hud, page.aisles[i], view.stocked[i]);
  }
  select(page.buy_btn, !view.selling);
  select(page.sell_btn, view.selling);

  for (std::size_t i = 0; i < page.items.size(); ++i) {
    const MarketItem& item = page.items[i];
    const bool on = i < view.items.size();
    const MarketItemView v = on ? view.items[i] : MarketItemView{};
    for (const WidgetId id : {item.button, item.icon, item.name, item.have, item.price, item.from}) {
      set_content_visible(hud, id, on);
    }
    const bool selected = on && i == view.selected;
    select(item.button, selected);
    set_icon(item.icon, v.icon);
    (void)ui.set_label_text(item.name, v.name);
    (void)ui.set_label_text(item.have, v.have);
    // Grey is hard to read on the colour of the card that is picked.
    const auto on_card = [&](TextStyle style) {
      return selected && style == TextStyle::Muted ? TextStyle::Body : style;
    };
    (void)ui.set_label_style(item.icon,
                             on_card(v.price.empty() ? TextStyle::Muted : TextStyle::Accent));
    (void)ui.set_label_style(item.have, on_card(v.have_tone));
    (void)ui.set_label_style(item.from, on_card(TextStyle::Muted));
    (void)ui.set_label_text(item.price, v.price);
    (void)ui.set_label_text(item.from, v.from);
  }

  set_icon(page.icon, view.icon);
  (void)ui.set_label_text(page.title, view.title);
  (void)ui.set_label_text(page.note, view.note);
  for (std::size_t i = 0; i < page.rows.size(); ++i) {
    const MarketRow& row = page.rows[i];
    const bool on = i < view.rows.size();
    const MarketRowView v = on ? view.rows[i] : MarketRowView{};
    const bool open = on && !v.action.empty();
    for (const WidgetId id : {row.swatch, row.who, row.what}) set_content_visible(hud, id, on);
    for (const WidgetId id : {row.price, row.button}) set_content_visible(hud, id, open);
    for (const WidgetId id : {row.lock, row.reason}) {
      set_content_visible(hud, id, on && !open && !v.reason.empty());
    }
    (void)ui.set_fill(row.swatch, v.color[0], v.color[1], v.color[2], 255);
    (void)ui.set_label_text(row.who, v.who);
    (void)ui.set_label_style(row.who, open ? TextStyle::Body : TextStyle::Muted);
    (void)ui.set_label_text(row.what, v.what);
    (void)ui.set_label_text(row.price, v.price);
    (void)ui.set_label_text(row.reason, v.reason);
    button_text(row.button, v.action);
  }
  (void)ui.set_label_text(page.none, view.rows.empty() ? view.none : "");
  (void)ui.set_label_text(page.more_label, view.more);
  set_content_visible(hud, page.more_label, !view.more.empty());
  set_content_visible(hud, page.more_btn, !view.more.empty());

  (void)ui.set_label_text(page.deals_none,
                          view.deals.empty() ? "Nothing on order and nobody under contract" : "");
  for (std::size_t i = 0; i < page.deals.size(); ++i) {
    const MarketDeal& deal = page.deals[i];
    const bool on = i < view.deals.size();
    const MarketDealView v = on ? view.deals[i] : MarketDealView{};
    for (const WidgetId id : {deal.icon, deal.text, deal.when}) set_content_visible(hud, id, on);
    set_content_visible(hud, deal.button, on && !v.action.empty());
    set_icon(deal.icon, v.icon);
    (void)ui.set_label_style(deal.icon, v.tone);
    (void)ui.set_label_text(deal.text, v.text);
    (void)ui.set_label_text(deal.when, v.when);
    button_text(deal.button, v.action);
  }
}

int place_market_page(PlayHud& hud, int x, int y, int w) {
  y = place_aisles(hud, x, y, w);
  // The counter is as tall as its rows, and the shelf matches it.
  const int h = band() + 5 + static_cast<int>(k_market_rows) * k_row_h + 5 + k_row_btn_h + k_pad;
  const int counter_w = std::min(w * 42 / 100, 620);
  const int shelf_w = w - counter_w - k_gap;
  // One row for a few cards, two for more, so the shelf is always full.
  const auto& items = hud.market.items;
  const int count = static_cast<int>(std::count_if(
      items.begin(), items.end(), [&](const MarketItem& i) { return shown(hud, i.button); }));
  const int lines = count > 4 ? 2 : 1;
  const int cols = std::max(1, (count + lines - 1) / lines);
  const int card_w = (shelf_w - (cols - 1) * k_gap) / cols;
  const int card_h = (h - (lines - 1) * k_gap) / lines;
  for (int i = 0; i < count; ++i) {
    place_item(hud, items[static_cast<std::size_t>(i)],
               {x + i % cols * (card_w + k_gap), y + i / cols * (card_h + k_gap), card_w, card_h});
  }
  place_counter(hud, {x + shelf_w + k_gap, y, counter_w, h});
  y += h + k_gap;
  // The caller puts the trade figures at the left of this row.
  const int deals_h = band() + 4 + static_cast<int>(k_market_deals) * k_deal_h + 5;
  place_deals(hud, {x + shelf_w + k_gap, y, counter_w, deals_h});
  hud.market_strip = {x, y, shelf_w, deals_h};
  return y + deals_h + k_gap;
}

std::optional<MarketClick> market_click(const PlayHud& hud, WidgetId id) {
  using W = MarketClick::What;
  const MarketPage& page = hud.market;
  if (id == k_invalid_id) return std::nullopt;
  if (id == page.buy_btn) return MarketClick{W::Buy, 0};
  if (id == page.sell_btn) return MarketClick{W::Sell, 0};
  if (id == page.more_btn) return MarketClick{W::More, 0};
  for (std::size_t i = 0; i < page.aisles.size(); ++i) {
    if (page.aisles[i] == id) return MarketClick{W::Aisle, i};
  }
  for (std::size_t i = 0; i < page.items.size(); ++i) {
    if (page.items[i].button == id) return MarketClick{W::Item, i};
  }
  for (std::size_t i = 0; i < page.rows.size(); ++i) {
    if (page.rows[i].button == id) return MarketClick{W::Row, i};
  }
  for (std::size_t i = 0; i < page.deals.size(); ++i) {
    if (page.deals[i].button == id) return MarketClick{W::Deal, i};
  }
  return std::nullopt;
}

}  // namespace gsg::ui
