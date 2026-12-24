#include "gsg/ui/play_hud.hpp"

#include "gsg/text/raster.hpp"
#include "gsg/text/utf8.hpp"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <iterator>
#include <utility>

namespace gsg::ui {
namespace {

using gsg::text::Icon;

constexpr int k_margin = 12;
constexpr int k_top_margin = 8;
constexpr int k_pad = 10;
constexpr int k_col_w = 340;
constexpr int k_diplo_w = 440;
constexpr int k_crisis_w = 420;
constexpr int k_crisis_col_gap = 12;
constexpr int k_crisis_other_h = 24;
constexpr int k_top_h = 44;
constexpr int k_btn_h = 26;
/// Gap between cards, and between a card's heading band and its body.
constexpr int k_card_gap = 8;
constexpr int k_body_gap = 8;
constexpr int k_icon_gap = 6;  ///< between an icon and the text after it
constexpr int k_line = 17;     ///< row pitch in the country menu
constexpr int k_why_line = 23;   ///< the reasons under a strength on the Policy page
constexpr int k_text_line = 19;  ///< row pitch for lines of text on a card
constexpr int k_step_w = 28;
constexpr int k_step_h = 22;
constexpr int k_swatch_w = 16;
constexpr int k_swatch_h = 11;
constexpr int k_tab_h = 28;
constexpr int k_tab_pad = 14;
constexpr int k_tab_gap = 6;
/// Peace card: row pitch, and the two choices at a row's right.
constexpr int k_peace_row_h = 26;
constexpr int k_peace_btn_w = 88;
constexpr int k_peace_btn_h = 22;
constexpr int k_action_h = 28;
constexpr int k_action_gap = 6;
/// Tiles: a big number over a caption.
constexpr int k_tile_px = 18;
constexpr int k_tile_icon = 20;
constexpr int k_tile_h = 44;
/// Meters: one line of text over a bar.
constexpr int k_meter_h = 34;
constexpr int k_meter_bar_h = 7;
constexpr int k_z_panel = 20;
constexpr int k_z_label = 21;
constexpr int k_z_button = 22;
constexpr int k_z_menu_panel = 40;
constexpr int k_z_menu_label = 41;
constexpr int k_z_menu_button = 42;
constexpr int k_z_card_panel = 50;
constexpr int k_z_card_label = 51;
constexpr int k_z_card_button = 52;
constexpr int k_z_prompt_panel = 60;
constexpr int k_z_prompt_label = 61;
/// Decision card: roomier than a page card, since it stands alone.
constexpr int k_card_min_w = 400;
constexpr int k_card_pad = 16;
constexpr int k_card_icon = 34;
constexpr int k_card_title_px = 20;
constexpr int k_card_line = 25;
constexpr int k_card_btn_h = 32;
/// The council's seats on the topic card.
constexpr int k_seat_h = 22;
constexpr int k_seat_gap = 4;
constexpr int k_offer_row_h = 30;
constexpr int k_offers_min_w = 360;
constexpr int k_offer_btn_w = 64;
constexpr int k_offer_btn_h = 22;
constexpr int k_menu_pad = 10;
constexpr int k_menu_btn_w = 180;
constexpr int k_menu_btn_h = 26;
constexpr int k_menu_pitch = 31;
constexpr int k_menu_header_pitch = 22;
constexpr int k_menu_detail_gap = 10;
constexpr int k_menu_close_w = 22;
constexpr int k_menu_min_w = 360;
constexpr int k_menu_body_gap = 6;

/// Page cards run the full width in three columns.
constexpr int k_page_cols = 3;
/// Row pitch of the policy sliders.
constexpr int k_policy_row_h = 26;
constexpr int k_policy_bar_h = 9;
/// Row pitch on the Laws card (tighter, so the page's charts still fit 720p).
constexpr int k_law_row_h = 25;
constexpr std::size_t k_law_rows_per_col = 3;
constexpr int k_law_btn_w = 76;
/// Row pitch of the company list, and its tier and bar columns.
constexpr int k_roster_row_h = 26;
constexpr int k_roster_tier_w = 74;
constexpr int k_roster_bar_w = 90;
constexpr int k_law_btn_h = 21;

/// Heading band: title, then a rule. Sized from the active face so the rule
/// never crosses the title.
[[nodiscard]] int heading_band() noexcept {
  return k_pad + gsg::text::cell_height() + 7;
}

[[nodiscard]] bool content_ok(const PlayHud& hud, WidgetId id) {
  return std::find(hud.content_hidden.begin(), hud.content_hidden.end(), id) ==
         hud.content_hidden.end();
}

[[nodiscard]] bool on_a_page(const PlayHud& hud, WidgetId id) {
  return std::any_of(hud.page_members.begin(), hud.page_members.end(),
                     [&](const auto& entry) { return entry.first == id; });
}

/// Widgets of the Diplomacy page's left column show for their own topic only.
[[nodiscard]] bool topic_ok(const PlayHud& hud, WidgetId id) {
  const auto it = std::find_if(hud.topic_members.begin(), hud.topic_members.end(),
                               [&](const auto& entry) { return entry.first == id; });
  return it == hud.topic_members.end() ||
         it->second == (hud.topic == DiploTopic::Relations);
}

void apply_visibility(PlayHud& hud) {
  for (const auto& [id, page] : hud.page_members) {
    (void)hud.ui.set_visible(id, hud.tab == page && content_ok(hud, id) && topic_ok(hud, id));
  }
}

void place_panel(Ui& ui, WidgetId panel, Rect bounds, int divider) {
  (void)ui.set_bounds(panel, bounds);
  if (Widget* w = ui.find(panel)) {
    w->divider = divider;
  }
}

[[nodiscard]] int text_width(const Ui& ui, WidgetId id) {
  const auto* w = ui.find(id);
  return w ? gsg::text::measure(w->text, text_pixel_size(*w)).width : 0;
}

[[nodiscard]] bool has_text(const Ui& ui, WidgetId id) {
  const auto* w = ui.find(id);
  return w && !w->text.empty();
}

/// Shorten a label so it ends before `max_width` pixels.
void fit_label(Ui& ui, WidgetId id, int max_width) {
  const auto* w = ui.find(id);
  if (w && text_width(ui, id) > max_width) {
    (void)ui.set_label_text(id, elide(w->text, max_width, text_pixel_size(*w)));
  }
}

[[nodiscard]] int icon_width(Icon icon, int size) {
  return gsg::text::icon_font_enabled()
             ? gsg::text::measure_icon(icon, size).width
             : 0;
}

void place_icon(Ui& ui, WidgetId id, int x, int y, int size) {
  const auto* w = ui.find(id);
  const int width = w ? icon_width(w->icon, size) : 0;
  (void)ui.set_bounds(id, {x, y, width, width > 0 ? size : 0});
}

struct Column {
  int x;
  int w;
};

/// Column `col` of `cols` equal columns across `w`, from `x`.
[[nodiscard]] Column page_column(int x, int w, int col, int cols,
                                 int gap) noexcept {
  const int cw = (w - (cols - 1) * gap) / cols;
  return {x + col * (cw + gap), cw};
}

/// Heading of a card: icon, then title.
void place_heading(Ui& ui, WidgetId icon, WidgetId title, int x, int y) {
  const int cell = gsg::text::cell_height();
  int title_x = x + k_pad;
  if (icon != k_invalid_id) {
    place_icon(ui, icon, title_x, y + k_pad, cell);
    const auto* w = ui.find(icon);
    if (w && w->bounds.width > 0) {
      title_x += w->bounds.width + k_icon_gap;
    }
  }
  (void)ui.set_bounds(title, {title_x, y + k_pad, 0, 0});
}

void place_tile(Ui& ui, const Tile& tile, int x, int y, int w) {
  place_icon(ui, tile.icon, x, y + 1, k_tile_icon);
  const auto* icon = ui.find(tile.icon);
  const int text_x =
      x + (icon && icon->bounds.width > 0 ? k_tile_icon + k_icon_gap + 2 : 0);
  fit_label(ui, tile.value, x + w - text_x);
  fit_label(ui, tile.label, x + w - text_x);
  (void)ui.set_bounds(tile.value, {text_x, y, 0, 0});
  (void)ui.set_bounds(tile.label, {text_x, y + k_tile_px + 4, 0, 0});
}

void place_meter(Ui& ui, const Meter& m, int x, int y, int w) {
  const int cell = gsg::text::cell_height();
  (void)ui.set_bounds(m.label, {x, y, 0, 0});
  int right = x + w - text_width(ui, m.value);
  (void)ui.set_bounds(m.value, {right, y, 0, 0});
  const auto* trend = ui.find(m.trend);
  if (trend && trend->bounds.height > 0) {
    place_icon(ui, m.trend, right - cell - 4, y, cell);
    right -= cell + 4;
  }
  const int note_x = x + text_width(ui, m.label) + 12;
  fit_label(ui, m.note, right - 8 - note_x);
  (void)ui.set_bounds(m.note, {note_x, y, 0, 0});
  (void)ui.set_bounds(m.bar, {x, y + cell + 4, w, k_meter_bar_h});
}

/// Tiles or meters of a card that its data has not hidden.
template <class Part>
[[nodiscard]] int shown_count(const PlayHud& hud, const std::vector<Part>& parts) {
  return static_cast<int>(std::count_if(parts.begin(), parts.end(), [&](const Part& p) {
    return content_ok(hud, p.value);
  }));
}

[[nodiscard]] int tile_rows(const PlayHud& hud, const PlayCard& card) {
  const int cols = std::max(1, card.tile_cols);
  return (shown_count(hud, card.tiles) + cols - 1) / cols;
}

/// Height of a card's tiles and meters, without the heading.
[[nodiscard]] int body_height(const PlayHud& hud, const PlayCard& card) {
  return tile_rows(hud, card) * k_tile_h + shown_count(hud, card.meters) * k_meter_h;
}

[[nodiscard]] int card_height(const PlayHud& hud, const PlayCard& card, int extra = 0) {
  return heading_band() + k_body_gap + extra + body_height(hud, card) + k_pad - 4;
}

/// Tiles, then meters, from `y` down. Returns the y below them.
int place_body(PlayHud& hud, const PlayCard& card, int x, int y, int w) {
  const int cols = std::max(1, card.tile_cols);
  int at = 0;
  for (const Tile& tile : card.tiles) {
    if (!content_ok(hud, tile.value)) {
      continue;
    }
    const Column c = page_column(x + k_pad, w - 2 * k_pad, at % cols, cols, 8);
    place_tile(hud.ui, tile, c.x, y + (at / cols) * k_tile_h, c.w);
    ++at;
  }
  y += tile_rows(hud, card) * k_tile_h;
  for (const Meter& m : card.meters) {
    if (!content_ok(hud, m.value)) {
      continue;
    }
    place_meter(hud.ui, m, x + k_pad, y, w - 2 * k_pad);
    y += k_meter_h;
  }
  return y;
}

/// The country on view, the selected region, and the way back.
void place_globe_page(PlayHud& hud, int x, int y, int w) {
  auto& ui = hud.ui;
  const int band = heading_band();
  const int cell = gsg::text::cell_height();
  const WidgetId notes[] = {hud.country_note, hud.country_leader, hud.country_politics};
  int extra = 0;
  for (const WidgetId id : notes) {
    extra += has_text(ui, id) ? k_text_line : 0;
  }
  extra += extra > 0 ? 4 : 0;
  const int h = card_height(hud, hud.country, extra);
  place_panel(ui, hud.country.panel, {x, y, w, h}, band);
  (void)ui.set_bounds(hud.country_swatch,
                      {x + k_pad, y + k_pad + (cell - k_swatch_h) / 2,
                       k_swatch_w, k_swatch_h});
  const int name_x = x + k_pad + k_swatch_w + 8;
  fit_label(ui, hud.country.title, x + w - k_pad - name_x);
  (void)ui.set_bounds(hud.country.title, {name_x, y + k_pad, 0, 0});
  int note_y = y + band + k_body_gap - 2;
  for (const WidgetId id : notes) {
    fit_label(ui, id, w - 2 * k_pad);
    (void)ui.set_bounds(id, {x + k_pad, note_y, 0, 0});
    note_y += has_text(ui, id) ? k_text_line : 0;
  }
  (void)place_body(hud, hud.country, x, y + band + k_body_gap + extra, w);
  y += h + k_card_gap;

  if (hud.region_on) {
    const int rh = card_height(hud, hud.region);
    place_panel(ui, hud.region.panel, {x, y, w, rh}, band);
    place_heading(ui, hud.region.icon, hud.region.title, x, y);
    (void)place_body(hud, hud.region, x, y + band + k_body_gap, w);
    y += rh + k_card_gap;
  }
  (void)ui.set_bounds(hud.back_to_player_btn, {x, y, w, k_btn_h});
}

/// The Laws card at `y`, full width; returns the first free row under it.
int place_laws(PlayHud& hud, int x, int y, int w) {
  auto& ui = hud.ui;
  PlayLawsCard& card = hud.laws;
  const int cell = gsg::text::cell_height();
  const int rows = static_cast<int>(k_law_rows_per_col);
  const int h = heading_band() + 5 + rows * k_law_row_h + 5;
  place_panel(ui, card.panel, {x, y, w, h}, heading_band());
  place_heading(ui, card.icon, card.title, x, y);
  const auto* title = ui.find(card.title);
  const int title_end = title ? title->bounds.x + title->bounds.width : x;
  int summary_r = x + w - k_pad;
  if (content_ok(hud, card.crackdown_btn)) {
    const int bw = text_width(ui, card.crackdown_btn) + 24;
    (void)ui.set_bounds(card.crackdown_btn,
                        {summary_r - bw, y + (heading_band() - k_law_btn_h) / 2, bw, k_law_btn_h});
    summary_r -= bw + 12;
  }
  fit_label(ui, card.summary, summary_r - title_end - 20);
  (void)ui.set_bounds(card.summary,
                      {summary_r - text_width(ui, card.summary), y + k_pad, 0, 0});
  const int body = y + heading_band() + 5;
  const int text_dy = (k_law_row_h - cell) / 2;
  const int btn_dy = (k_law_row_h - k_law_btn_h) / 2;
  for (std::size_t i = 0; i < card.rows.size(); ++i) {
    const auto& row = card.rows[i];
    const int col_i = static_cast<int>(i / k_law_rows_per_col);
    const int ry = body + static_cast<int>(i % k_law_rows_per_col) * k_law_row_h;
    const Column col = page_column(x + k_pad, w - 2 * k_pad, col_i, k_page_cols,
                                   k_card_gap + 2 * k_pad);
    const int btn_x = col.x + col.w - k_law_btn_w;
    (void)ui.set_bounds(row.action, {btn_x, ry + btn_dy, k_law_btn_w, k_law_btn_h});
    (void)ui.set_bounds(row.name, {col.x, ry + text_dy, 0, 0});
    // The status sits by the button, or takes its place when there is none.
    const int status_r = content_ok(hud, row.action) ? btn_x - 10 : col.x + col.w;
    const int status_x = status_r - text_width(ui, row.status);
    (void)ui.set_bounds(row.status, {status_x, ry + text_dy, 0, 0});
    const int effect_x = col.x + text_width(ui, row.name) + 12;
    if (text_width(ui, row.effect) > status_x - 10 - effect_x) {
      (void)ui.set_label_text(row.effect, "");  // whole or not at all
    }
    (void)ui.set_bounds(row.effect, {effect_x, ry + text_dy, 0, 0});
  }
  return y + h + k_card_gap;
}

int place_policy(PlayHud& hud, int x, int y, int w) {
  auto& ui = hud.ui;
  const int cell = gsg::text::cell_height();
  int name_w = 0;
  for (const auto& row : hud.rows) {
    name_w = std::max(name_w, text_width(ui, row.name));
  }
  const int value_w = gsg::text::measure("100%").width;
  constexpr std::size_t k_per_col = 5;
  int bottom = y;
  for (std::size_t k = 0; k < hud.policy_sections.size(); ++k) {
    const PlayCard& card = hud.policy_sections[k];
    const Column col = page_column(x, w, static_cast<int>(k), k_page_cols, k_card_gap);
    const int h = card_height(hud, card, static_cast<int>(k_per_col) * k_policy_row_h +
                                             k_why_line);
    place_panel(ui, card.panel, {col.x, y, col.w, h}, heading_band());
    place_heading(ui, card.icon, card.title, col.x, y);
    int ry = place_body(hud, card, col.x, y + heading_band() + k_body_gap, col.w);
    const auto& why = hud.policy_why[k];
    const int why_r = col.x + col.w - k_pad;
    int why_x = col.x + k_pad;
    (void)ui.set_bounds(why.lead, {why_x, ry, 0, 0});
    why_x += text_width(ui, why.lead) + 10;
    for (const WidgetId id : why.causes) {
      fit_label(ui, id, std::max(0, why_r - why_x));
      (void)ui.set_bounds(id, {why_x, ry, 0, 0});
      why_x += text_width(ui, id) + 14;
    }
    ry += k_why_line;
    // Name, bar, value, then the two steppers at the column's right.
    const int plus_x = col.x + col.w - k_pad - k_step_w;
    const int minus_x = plus_x - 4 - k_step_w;
    const int value_r = minus_x - 10;
    const int bar_x = col.x + k_pad + name_w + 12;
    const int bar_w = std::max(0, value_r - value_w - 10 - bar_x);
    for (std::size_t r = k * k_per_col; r < (k + 1) * k_per_col; ++r) {
      const auto& row = hud.rows[r];
      const int text_y = ry + (k_policy_row_h - cell) / 2;
      const int step_y = ry + (k_policy_row_h - k_step_h) / 2;
      (void)ui.set_bounds(row.name, {col.x + k_pad, text_y, 0, 0});
      (void)ui.set_bounds(row.bar, {bar_x, ry + (k_policy_row_h - k_policy_bar_h) / 2,
                                    bar_w, k_policy_bar_h});
      (void)ui.set_bounds(row.value, {value_r - text_width(ui, row.value), text_y, 0, 0});
      (void)ui.set_bounds(row.minus, {minus_x, step_y, k_step_w, k_step_h});
      (void)ui.set_bounds(row.plus, {plus_x, step_y, k_step_w, k_step_h});
      ry += k_policy_row_h;
    }
    bottom = std::max(bottom, y + h);
  }
  return place_laws(hud, x, bottom + k_card_gap, w);
}

/// Cards side by side, all as tall as the tallest, and at least `h`.
int place_cards(PlayHud& hud, const std::vector<PlayCard>& cards, int x, int y,
                int w, int h = 0) {
  for (const PlayCard& card : cards) {
    h = std::max(h, card_height(hud, card));
  }
  for (std::size_t k = 0; k < cards.size(); ++k) {
    const PlayCard& card = cards[k];
    const Column col = page_column(x, w, static_cast<int>(k),
                                   static_cast<int>(cards.size()), k_card_gap);
    place_panel(hud.ui, card.panel, {col.x, y, col.w, h}, heading_band());
    place_heading(hud.ui, card.icon, card.title, col.x, y);
    (void)place_body(hud, card, col.x, y + heading_band() + k_body_gap, col.w);
  }
  return y + h + k_card_gap;
}

/// The player's companies in two columns under the cards.
int place_roster(PlayHud& hud, int x, int y, int w) {
  auto& ui = hud.ui;
  const RosterCard& card = hud.roster;
  if (card.shown == 0) {
    return y;
  }
  constexpr int k_cols = 2;
  const int cell = gsg::text::cell_height();
  const int per_col = (static_cast<int>(card.shown) + k_cols - 1) / k_cols;
  const int h = heading_band() + 5 + per_col * k_roster_row_h + 5;
  place_panel(ui, card.panel, {x, y, w, h}, heading_band());
  place_heading(ui, card.icon, card.title, x, y);
  (void)ui.set_bounds(card.summary,
                      {x + w - k_pad - text_width(ui, card.summary), y + k_pad, 0, 0});
  for (std::size_t i = 0; i < card.shown; ++i) {
    const auto& row = card.rows[i];
    const Column cards = page_column(x, w, static_cast<int>(i) / per_col, k_cols, k_card_gap);
    const Column col{cards.x + k_pad, cards.w - 2 * k_pad};
    const int ry = y + heading_band() + 5 + (static_cast<int>(i) % per_col) * k_roster_row_h;
    const int text_y = ry + (k_roster_row_h - cell) / 2;
    // Name and place share what the fixed columns leave.
    const int text_w = std::max(0, col.w - k_roster_tier_w - k_roster_bar_w - 3 * 12);
    const int name_w = text_w * 45 / 100;
    fit_label(ui, row.name, name_w);
    fit_label(ui, row.place, text_w - name_w);
    (void)ui.set_bounds(row.name, {col.x, text_y, 0, 0});
    (void)ui.set_bounds(row.tier, {col.x + name_w + 12, text_y, 0, 0});
    (void)ui.set_bounds(row.bar, {col.x + name_w + 12 + k_roster_tier_w,
                                  ry + (k_roster_row_h - k_policy_bar_h) / 2, k_roster_bar_w,
                                  k_policy_bar_h});
    (void)ui.set_bounds(row.place, {col.x + col.w - text_width(ui, row.place), text_y, 0, 0});
  }
  return y + h + k_card_gap;
}

/// The Diplomacy card keeps to the left, so the globe stays in view for
/// picking a country. Only the lines with something to say take up room.
int place_diplo(PlayHud& hud, int x, int y, int w) {
  auto& ui = hud.ui;
  const int band = heading_band();
  const int cell = gsg::text::cell_height();
  const int inner_x = x + k_pad;
  const int inner_w = w - 2 * k_pad;
  int title_x = inner_x;
  if (content_ok(hud, hud.diplo_swatch)) {
    (void)ui.set_bounds(hud.diplo_swatch,
                        {inner_x, y + k_pad + (cell - k_swatch_h) / 2,
                         k_swatch_w, k_swatch_h});
    title_x += k_swatch_w + 8;
  }
  fit_label(ui, hud.diplo_title, x + w - k_pad - title_x);
  (void)ui.set_bounds(hud.diplo_title, {title_x, y + k_pad, 0, 0});
  int at = y + band + k_body_gap;
  if (content_ok(hud, hud.diplo_stance.bar)) {
    place_meter(ui, hud.diplo_stance, inner_x, at, inner_w);
    at += k_meter_h + 4;
  }
  for (const Meter& m : {hud.diplo_reputation, hud.diplo_exhaustion[0], hud.diplo_exhaustion[1]}) {
    if (content_ok(hud, m.bar)) {
      place_meter(ui, m, inner_x, at, inner_w);
      at += k_meter_h;
    }
  }
  const auto place_line = [&](WidgetId id) {
    fit_label(ui, id, inner_w);
    (void)ui.set_bounds(id, {inner_x, at, 0, 0});
    if (has_text(ui, id)) {
      at += k_text_line;
    }
  };
  for (const WidgetId id : hud.diplo_lines) {
    place_line(id);
  }
  place_line(hud.diplo_status);

  // Friendly actions first, war last. Two to a row.
  const WidgetId actions[] = {hud.aid_btn,  hud.alliance_btn, hud.lift_btn,
                              hud.sanction_btn, hud.war_btn};
  at += k_body_gap - 2;
  int slot = 0;
  for (const WidgetId id : actions) {
    if (!content_ok(hud, id)) {
      continue;
    }
    const Column c = page_column(inner_x, inner_w, slot % 2, 2, k_action_gap);
    (void)ui.set_bounds(id, {c.x, at + (slot / 2) * (k_action_h + k_action_gap),
                             c.w, k_action_h});
    ++slot;
  }
  at += ((slot + 1) / 2) * (k_action_h + k_action_gap);
  const int h = at - y + (slot > 0 ? k_pad - k_action_gap : 0);
  place_panel(ui, hud.diplo_panel, {x, y, w, h}, band);
  return y + h + k_card_gap;
}

/// Open offers at `y`: who wants what, how long it stands, and a button.
int place_offers(PlayHud& hud, int x, int y, int w) {
  auto& ui = hud.ui;
  const OffersCard& card = hud.offers;
  if (!content_ok(hud, card.panel)) {
    return y;
  }
  const int cell = gsg::text::cell_height();
  const int band = heading_band();
  place_heading(ui, card.icon, card.title, x, y);
  int at = y + band + 5;
  for (const auto& row : card.rows) {
    if (!content_ok(hud, row.button)) {
      continue;
    }
    const int text_y = at + (k_offer_row_h - cell) / 2;
    const int btn_x = x + w - k_pad - k_offer_btn_w;
    (void)ui.set_bounds(row.button, {btn_x, at + (k_offer_row_h - k_offer_btn_h) / 2,
                                     k_offer_btn_w, k_offer_btn_h});
    const int when_x = btn_x - 10 - text_width(ui, row.when);
    (void)ui.set_bounds(row.when, {when_x, text_y, 0, 0});
    (void)ui.set_bounds(row.swatch, {x + k_pad, at + (k_offer_row_h - k_swatch_h) / 2,
                                     k_swatch_w, k_swatch_h});
    const int text_x = x + k_pad + k_swatch_w + 8;
    fit_label(ui, row.text, when_x - 10 - text_x);
    (void)ui.set_bounds(row.text, {text_x, text_y, 0, 0});
    at += k_offer_row_h;
  }
  const int h = at + 5 - y;
  place_panel(ui, card.panel, {x, y, w, h}, band);
  return y + h + k_card_gap;
}

/// The crisis card's place at the right edge, unless the window is too narrow.
bool crisis_beside(int page_w) { return page_w >= k_diplo_w + k_card_gap + k_crisis_w; }

/// Offers go under the page's other cards, or to their right when a long
/// peace card would push them off the window.
int place_offers_beside(PlayHud& hud, int top, int page_w) {
  int rows = 0;
  for (const auto& row : hud.offers.rows) rows += content_ok(hud, row.button) ? 1 : 0;
  const int w = std::min(k_diplo_w, page_w);
  const bool fits = hud.page_bottom + heading_band() + 10 + rows * k_offer_row_h <= hud.page_end;
  const int left = k_diplo_w + k_card_gap;
  const int taken = hud.crisis.on && crisis_beside(page_w) ? k_crisis_w + k_card_gap : 0;
  const int room = page_w - left - taken;
  if (fits || room < k_offers_min_w) {
    return place_offers(hud, k_margin, hud.page_bottom, w);
  }
  return std::max(hud.page_bottom, place_offers(hud, k_margin + left, top, std::min(w, room)));
}

/// A question at the same height, over everything.
void place_prompt(PlayHud& hud, int width, int height) {
  if (!hud.prompt_open) {
    return;
  }
  auto& ui = hud.ui;
  const int title_w = text_width(ui, hud.prompt_title);
  const int note_w = text_width(ui, hud.prompt_note);
  const int w = std::max(title_w, note_w) + 4 * k_card_pad;
  const int h = 3 * k_card_pad + k_card_title_px + gsg::text::cell_height();
  const int x = (width - w) / 2;
  const int y = (height - h) * 2 / 5;
  (void)ui.set_bounds(hud.prompt_panel, {x, y, w, h});
  (void)ui.set_bounds(hud.prompt_title, {x + (w - title_w) / 2, y + k_card_pad, 0, 0});
  (void)ui.set_bounds(hud.prompt_note,
                      {x + (w - note_w) / 2, y + 2 * k_card_pad + k_card_title_px, 0, 0});
}

/// The decision card in the middle of the window, a little above centre.
void place_decision(PlayHud& hud, int width, int height) {
  auto& ui = hud.ui;
  const DecisionCard& d = hud.decision;
  if (!d.open) {
    return;
  }
  const int cell = gsg::text::cell_height();
  const int text_x = k_card_pad + k_card_icon + 12;
  int w = std::max({k_card_min_w, text_x + text_width(ui, d.title) + k_card_pad,
                    text_x + text_width(ui, d.reason) + k_card_pad});
  int count = 0;
  for (const auto& line : d.lines) {
    if (has_text(ui, line.text)) {
      w = std::max(w, k_card_pad * 2 + cell + 10 + text_width(ui, line.text));
      ++count;
    }
  }
  w = std::min(w, width - 2 * k_margin);
  const bool note = has_text(ui, d.note);
  const int band = heading_band();
  const int h = band + k_card_pad + k_card_title_px + 8 + cell + k_card_pad +
                count * k_card_line + (note ? cell + 8 : 0) + 8 + k_card_btn_h + k_card_pad;
  int x = (width - w) / 2;
  if (hud.tab == PlayTab::Diplomacy) {  // beside the page's cards when it fits
    const int clear = k_margin + k_diplo_w + k_card_gap;
    if (clear + w <= width - k_margin) x = std::max(x, clear);
  }
  const int y = std::max(k_margin, (height - h) * 2 / 5);
  place_panel(ui, d.panel, {x, y, w, h}, band);
  const int when_x = x + w - k_card_pad - text_width(ui, d.when);
  (void)ui.set_bounds(d.when, {when_x, y + k_pad, 0, 0});
  (void)ui.set_bounds(d.swatch, {x + k_card_pad, y + k_pad + (cell - k_swatch_h) / 2,
                                 k_swatch_w, k_swatch_h});
  const int who_x = x + k_card_pad + k_swatch_w + 8;
  fit_label(ui, d.who, when_x - 10 - who_x);
  (void)ui.set_bounds(d.who, {who_x, y + k_pad, 0, 0});

  int at = y + band + k_card_pad;
  place_icon(ui, d.icon, x + k_card_pad, at + (k_card_title_px + 8 + cell - k_card_icon) / 2,
             k_card_icon);
  for (const WidgetId id : {d.title, d.reason}) {
    fit_label(ui, id, w - text_x - k_card_pad);
  }
  (void)ui.set_bounds(d.title, {x + text_x, at, 0, 0});
  at += k_card_title_px + 8;
  (void)ui.set_bounds(d.reason, {x + text_x, at, 0, 0});
  at += cell + k_card_pad;
  for (const auto& line : d.lines) {
    if (!has_text(ui, line.text)) {
      continue;
    }
    const int line_y = at + (k_card_line - cell) / 2;
    place_icon(ui, line.icon, x + k_card_pad, line_y, cell);
    fit_label(ui, line.text, w - 2 * k_card_pad - cell - 10);
    (void)ui.set_bounds(line.text, {x + k_card_pad + cell + 10, line_y, 0, 0});
    at += k_card_line;
  }
  if (note) {
    fit_label(ui, d.note, w - 2 * k_card_pad);
    (void)ui.set_bounds(d.note, {x + k_card_pad, at + 4, 0, 0});
    at += cell + 8;
  }
  at += 8;
  const WidgetId buttons[] = {d.accept_btn, d.decline_btn, d.later_btn};
  for (int i = 0; i < 3; ++i) {
    const Column c = page_column(x + k_card_pad, w - 2 * k_card_pad, i, 3, k_action_gap);
    (void)ui.set_bounds(buttons[i], {c.x, at, c.w, k_card_btn_h});
  }
}

/// The peace card under the Diplomacy card: the answer, the regions at stake
/// with who gets each, how much is being asked, then the way to sign.
int place_peace(PlayHud& hud, int x, int y, int w) {
  auto& ui = hud.ui;
  const PeaceCard& card = hud.peace;
  if (!card.on) {
    return y;
  }
  const int cell = gsg::text::cell_height();
  const int inner_x = x + k_pad;
  const int inner_w = w - 2 * k_pad;
  const int right = inner_x + inner_w;
  place_heading(ui, card.icon, card.title, x, y);
  int at = y + heading_band() + k_body_gap;
  fit_label(ui, card.answer, inner_w);
  (void)ui.set_bounds(card.answer, {inner_x, at, 0, 0});
  at += k_text_line + 2;
  const int text_dy = (k_peace_row_h - cell) / 2;
  const int btn_dy = (k_peace_row_h - k_peace_btn_h) / 2;
  const int back_x = right - k_peace_btn_w;
  const int keep_x = back_x - 4 - k_peace_btn_w;
  for (const auto& row : card.rows) {
    if (row.region.empty()) {
      continue;
    }
    (void)ui.set_bounds(row.swatch, {inner_x, at + (k_peace_row_h - k_swatch_h) / 2,
                                     k_swatch_w, k_swatch_h});
    const int name_x = inner_x + k_swatch_w + 8;
    fit_label(ui, row.name, keep_x - 10 - name_x);
    (void)ui.set_bounds(row.name, {name_x, at + text_dy, 0, 0});
    (void)ui.set_bounds(row.keep_btn, {keep_x, at + btn_dy, k_peace_btn_w, k_peace_btn_h});
    (void)ui.set_bounds(row.back_btn, {back_x, at + btn_dy, k_peace_btn_w, k_peace_btn_h});
    at += k_peace_row_h;
  }
  if (content_ok(hud, card.more_btn)) {
    (void)ui.set_bounds(card.more_label, {inner_x + k_swatch_w + 8, at + text_dy, 0, 0});
    (void)ui.set_bounds(card.more_btn, {back_x, at + btn_dy, k_peace_btn_w, k_peace_btn_h});
    at += k_peace_row_h;
  }
  if (content_ok(hud, card.ask.bar)) {
    at += 3;
    place_meter(ui, card.ask, inner_x, at, inner_w);
    at += k_meter_h;
  }
  int slot = 0;
  for (const WidgetId id : {card.best_btn, hud.peace_btn}) {
    slot += content_ok(hud, id) ? 1 : 0;
  }
  if (slot > 0) {
    at += 2;
    int i = 0;
    for (const WidgetId id : {card.best_btn, hud.peace_btn}) {
      if (!content_ok(hud, id)) {
        continue;
      }
      const Column c = page_column(inner_x, inner_w, i++, slot, k_action_gap);
      (void)ui.set_bounds(id, {c.x, at, c.w, k_action_h});
    }
    at += k_action_h + 4;
  }
  const int h = at - y + k_pad - 4;
  place_panel(ui, card.panel, {x, y, w, h}, heading_band());
  return y + h + k_card_gap;
}

/// One line of text, cut to `w`. Returns the room it takes, none when empty.
int place_text_line(Ui& ui, WidgetId id, int x, int y, int w) {
  fit_label(ui, id, w);
  (void)ui.set_bounds(id, {x, y, 0, 0});
  return has_text(ui, id) ? k_text_line : 0;
}

/// An action's button over its effect and cost. Returns the y below it.
int place_action(PlayHud& hud, const CrisisAction& a, const Column& c, int y) {
  const bool button = content_ok(hud, a.button);
  if (!button && !has_text(hud.ui, a.effect)) {
    return y;
  }
  if (button) {
    (void)hud.ui.set_bounds(a.button, {c.x, y, c.w, k_action_h});
    y += k_action_h + 4;
  }
  y += place_text_line(hud.ui, a.effect, c.x, y, c.w);
  y += place_text_line(hud.ui, a.cost, c.x, y, c.w);
  return y + 8;
}

/// The strip of topics over the Diplomacy page's left column.
int place_topics(PlayHud& hud, int x, int y, int w) {
  const int count = static_cast<int>(hud.topic_buttons.size());
  for (int i = 0; i < count; ++i) {
    const Column c = page_column(x, w, i, count, k_tab_gap);
    (void)hud.ui.set_bounds(hud.topic_buttons[static_cast<std::size_t>(i)],
                            {c.x, y, c.w, k_btn_h});
  }
  return y + k_btn_h + k_card_gap;
}

/// The topic card at (x, y). Returns the first free row under it.
int place_topic(PlayHud& hud, int x, int y, int w) {
  auto& ui = hud.ui;
  const TopicCard& card = hud.topic_card;
  const int cell = gsg::text::cell_height();
  const int inner_x = x + k_pad;
  const int inner_w = w - 2 * k_pad;
  int title_x = inner_x;
  if (content_ok(hud, card.swatch)) {
    (void)ui.set_bounds(card.swatch, {inner_x, y + k_pad + (cell - k_swatch_h) / 2, k_swatch_w,
                                      k_swatch_h});
    title_x += k_swatch_w + 8;
    fit_label(ui, card.title, x + w - k_pad - title_x);
    (void)ui.set_bounds(card.title, {title_x, y + k_pad, 0, 0});
  } else {
    place_heading(ui, card.icon, card.title, x, y);
  }
  int at = y + heading_band() + k_body_gap;
  if (content_ok(hud, card.seats[0].tile)) {
    at += place_text_line(ui, card.seats_head, inner_x, at, inner_w) + 2;
    for (std::size_t i = 0; i < card.seats.size(); ++i) {
      const bool permanent = i < k_council_permanent;
      const int count = static_cast<int>(permanent ? k_council_permanent
                                                   : k_council_seats - k_council_permanent);
      const int slot = static_cast<int>(permanent ? i : i - k_council_permanent);
      const Column c = page_column(inner_x, inner_w, slot, count, k_seat_gap);
      const int row_y = at + (permanent ? 0 : k_seat_h + k_seat_gap);
      (void)ui.set_bounds(card.seats[i].tile, {c.x, row_y, c.w, k_seat_h});
      (void)ui.set_bounds(card.seats[i].text,
                          {c.x + (c.w - text_width(ui, card.seats[i].text)) / 2,
                           row_y + (k_seat_h - cell) / 2, 0, 0});
    }
    at += 2 * k_seat_h + k_seat_gap + k_body_gap;
  }
  for (const Meter& m : card.meters) {
    if (content_ok(hud, m.bar)) {
      place_meter(ui, m, inner_x, at, inner_w);
      at += k_meter_h + 2;
    }
  }
  for (const auto& line : card.lines) {
    if (!has_text(ui, line.text)) {
      continue;
    }
    place_icon(ui, line.icon, inner_x, at, cell);
    const int text_x = inner_x + cell + k_icon_gap;
    at += place_text_line(ui, line.text, text_x, at, inner_x + inner_w - text_x) + 2;
  }
  at += k_body_gap - 2;
  // Two to a row, each row as tall as its taller half.
  for (std::size_t i = 0; i < card.actions.size(); i += 2) {
    int bottom = at;
    for (std::size_t side = 0; side < 2 && i + side < card.actions.size(); ++side) {
      const Column c =
          page_column(inner_x, inner_w, static_cast<int>(side), 2, k_crisis_col_gap);
      bottom = std::max(bottom, place_action(hud, card.actions[i + side], c, at));
    }
    at = bottom;
  }
  at += place_text_line(ui, card.reply, inner_x, at, inner_w);
  const int h = at - y + k_pad - 4;
  place_panel(ui, card.panel, {x, y, w, h}, heading_band());
  return y + h + k_card_gap;
}

/// The crisis card at (x, y). Returns the first free row under it.
int place_crisis(PlayHud& hud, int x, int y, int w) {
  auto& ui = hud.ui;
  CrisisCard& card = hud.crisis;
  const int inner_x = x + k_pad;
  const int inner_w = w - 2 * k_pad;
  const auto line = [&](WidgetId id, int lx, int ly, int lw) {
    return place_text_line(ui, id, lx, ly, lw);
  };
  place_heading(ui, card.icon, card.title, x, y);
  if (const auto* title = ui.find(card.title)) {
    fit_label(ui, card.title, x + w - k_pad - title->bounds.x);
  }
  int at = y + heading_band() + k_body_gap - 2;
  at += line(card.cause, inner_x, at, inner_w) + 5;
  place_meter(ui, card.risk, inner_x, at, inner_w);
  at += k_meter_h;
  place_meter(ui, card.defence, inner_x, at, inner_w);
  at += k_meter_h + 4;

  // Two columns of answers.
  int bottom = at;
  for (std::size_t side = 0; side < card.actions.size(); ++side) {
    const Column c = page_column(inner_x, inner_w, static_cast<int>(side), 2, k_crisis_col_gap);
    int ay = at + line(card.heads[side], c.x, at, c.w) + 3;
    for (const CrisisAction& a : card.actions[side]) {
      ay = place_action(hud, a, c, ay);
    }
    bottom = std::max(bottom, ay);
  }
  at = bottom;
  at += line(card.reply, inner_x, at, inner_w);
  if (has_text(ui, card.others_head)) {
    at += line(card.others_head, inner_x, at + 2, inner_w) + 5;
    for (const WidgetId id : card.others) {
      if (content_ok(hud, id)) {
        (void)ui.set_bounds(id, {inner_x, at, inner_w, k_crisis_other_h});
        at += k_crisis_other_h + 4;
      }
    }
  }
  const int h = at - y + k_pad - 4;
  place_panel(ui, card.panel, {x, y, w, h}, heading_band());
  return y + h + k_card_gap;
}

void place_top_bar(PlayHud& hud, int width) {
  auto& ui = hud.ui;
  const int cell = gsg::text::cell_height();
  const int bar_w = std::max(200, width - k_margin * 2);
  (void)ui.set_bounds(hud.top_panel, {k_margin, k_top_margin, bar_w, k_top_h});
  const int text_y = k_top_margin + (k_top_h - cell) / 2;
  const int btn_y = k_top_margin + (k_top_h - k_btn_h) / 2;

  // Right side, from the edge inward: Menu, Help, Save, speeds, Pause, date. Fixed
  // slots, so a longer date or "Paused" cannot push into a button.
  int right = k_margin + bar_w - k_pad;
  const auto place_btn = [&](WidgetId id, int w, int gap) {
    right -= w;
    (void)ui.set_bounds(id, {right, btn_y, w, k_btn_h});
    right -= gap;
  };
  place_btn(hud.menu_btn, 56, 4);
  place_btn(hud.help_btn, 50, 4);
  place_btn(hud.save_btn, 52, 16);
  place_btn(hud.speed_month_btn, 54, 2);
  place_btn(hud.speed_week_btn, 50, 2);
  place_btn(hud.speed_day_btn, 44, 6);
  place_btn(hud.pause_btn, 62, 12);
  right -= gsg::text::measure("Paused").width;
  (void)ui.set_bounds(hud.state_label, {right, text_y, 0, 0});
  right -= 10 + gsg::text::measure("30 September 2026").width;
  (void)ui.set_bounds(hud.date_label, {right, text_y, 0, 0});
  right -= 16;

  // Left side: the player's country, then the key figures. In a small window
  // the space between the figures gives way first, then the name.
  int x = k_margin + k_pad;
  (void)ui.set_bounds(hud.player_swatch,
                      {x, text_y + (cell - k_swatch_h) / 2, k_swatch_w, k_swatch_h});
  x += k_swatch_w + 8;
  constexpr int k_stat_icon = 18;
  // The name sits under its number, so it only costs room when it is wider.
  const auto stat_w = [&](const TopStat& s) {
    return std::max(text_width(ui, s.value) + 4 + cell, text_width(ui, s.name));
  };
  int stats_w = 0;
  for (const TopStat& s : hud.top_stats) {
    stats_w += k_stat_icon + 7 + stat_w(s);
  }
  constexpr int k_name_gap = 24;
  const int gaps = static_cast<int>(hud.top_stats.size()) - 1;
  const int spare =
      right - x - text_width(ui, hud.player_label) - k_name_gap - stats_w;
  const int stat_gap = std::clamp(spare / std::max(1, gaps), 8, 18);
  fit_label(ui, hud.player_label,
            std::max(40, right - x - k_name_gap - stats_w - gaps * stat_gap));
  (void)ui.set_bounds(hud.player_label, {x, text_y, 0, 0});
  x += text_width(ui, hud.player_label) + k_name_gap;
  for (const TopStat& s : hud.top_stats) {
    place_icon(ui, s.icon, x, k_top_margin + (k_top_h - k_stat_icon) / 2, k_stat_icon);
    x += k_stat_icon + 7;
    const auto* value = ui.find(s.value);
    const int value_h = value ? value->bounds.height : cell;
    const int value_y = k_top_margin + (k_top_h - value_h - cell) / 2;
    (void)ui.set_bounds(s.value, {x, value_y, 0, 0});
    (void)ui.set_bounds(s.name, {x, value_y + value_h, 0, 0});
    const auto* trend = ui.find(s.trend);
    if (trend && trend->bounds.height > 0) {
      place_icon(ui, s.trend, x + text_width(ui, s.value) + 4, value_y + (value_h - cell) / 2, cell);
    }
    x += stat_w(s) + stat_gap;
  }
}

/// Returns the y of the first free row under the tabs.
int place_tab_bar(PlayHud& hud, int width) {
  auto& ui = hud.ui;
  const int cell = gsg::text::cell_height();
  const int y = k_top_margin + k_top_h + 6;
  int x = k_margin;
  for (const WidgetId id : hud.tab_buttons) {
    const auto* w = ui.find(id);
    const int icon_w = w ? icon_width(w->icon, cell) + 6 : 0;
    const int tw = text_width(ui, id) + icon_w + 2 * k_tab_pad;
    (void)ui.set_bounds(id, {x, y, tw, k_tab_h});
    x += tw + k_tab_gap;
  }
  const int text_y = y + (k_tab_h - cell) / 2;
  int right = width - k_margin;
  if (has_text(ui, hud.notice_label)) {
    const int icon_w = cell + k_icon_gap;
    fit_label(ui, hud.notice_label, right - x - icon_w - 2 * k_pad);
    const int w = text_width(ui, hud.notice_label) + icon_w + 2 * k_pad;
    right -= w;
    (void)ui.set_bounds(hud.notice_panel, {right, y, w, k_tab_h});
    place_icon(ui, hud.notice_icon, right + k_pad, text_y, cell);
    (void)ui.set_bounds(hud.notice_label, {right + k_pad + icon_w, text_y, 0, 0});
  }
  // The plate keeps a gap to the tabs and to the tag.
  fit_label(ui, hud.message_label, std::max(0, right - x - 4 * k_pad));
  const bool message = has_text(ui, hud.message_label);
  (void)ui.set_visible(hud.message_panel, message);
  if (message) {
    (void)ui.set_bounds(hud.message_panel,
                        {x + k_pad, y, text_width(ui, hud.message_label) + 2 * k_pad, k_tab_h});
  }
  (void)ui.set_bounds(hud.message_label, {x + 2 * k_pad, text_y, 0, 0});
  return y + k_tab_h + k_card_gap;
}

}  // namespace

std::string elide(std::string_view text, int max_width, int px) {
  if (gsg::text::measure(text, px).width <= max_width) {
    return std::string(text);
  }
  const std::string_view dots = "...";
  std::size_t chars = text.size();
  while (chars > 0) {
    --chars;
    std::string cut(text.substr(0, gsg::text::prefix_bytes(text, chars)));
    while (!cut.empty() && cut.back() == ' ') {
      cut.pop_back();
    }
    cut += dots;
    if (gsg::text::measure(cut, px).width <= max_width) {
      return cut;
    }
  }
  return {};
}

void layout_play_hud(PlayHud& hud, int width, int height) {
  hud.ui.set_scale(scale_for_window(width, height));
  width = hud.ui.to_layout(width);
  height = hud.ui.to_layout(height);
  place_top_bar(hud, width);
  const int top = place_tab_bar(hud, width);
  const int page_w = std::max(320, width - k_margin * 2);
  hud.page_end = height - k_margin;
  switch (hud.tab) {
    case PlayTab::Globe:
      place_globe_page(hud, k_margin, top, std::min(k_col_w, page_w));
      hud.page_bottom = hud.page_end;
      break;
    case PlayTab::Policy:
      hud.page_bottom = place_policy(hud, k_margin, top, page_w);
      break;
    case PlayTab::Military:
      hud.page_bottom = place_cards(hud, hud.military, k_margin, top, page_w);
      hud.page_bottom = place_roster(hud, k_margin, hud.page_bottom, page_w);
      break;
    case PlayTab::Diplomacy:
      hud.page_bottom = place_topics(hud, k_margin, top, std::min(k_diplo_w, page_w));
      if (hud.topic == DiploTopic::Relations) {
        hud.page_bottom =
            place_diplo(hud, k_margin, hud.page_bottom, std::min(k_diplo_w, page_w));
        hud.page_bottom =
            place_peace(hud, k_margin, hud.page_bottom, std::min(k_diplo_w, page_w));
      } else {
        hud.page_bottom =
            place_topic(hud, k_margin, hud.page_bottom, std::min(k_diplo_w, page_w));
      }
      hud.page_bottom = place_offers_beside(hud, top, page_w);
      if (hud.crisis.on) {
        // At the right edge, or under the other card in a window too narrow
        // for both.
        const bool beside = crisis_beside(page_w);
        const int w = std::min(k_crisis_w, page_w);
        const int bottom = place_crisis(hud, beside ? k_margin + page_w - w : k_margin,
                                        beside ? top : hud.page_bottom, w);
        hud.page_bottom = std::max(hud.page_bottom, bottom);
      }
      break;
    case PlayTab::Trade:
      hud.page_bottom = place_market_page(hud, k_margin, top, page_w);
      (void)place_cards(hud, hud.trade, hud.market_strip.x, hud.market_strip.y,
                        hud.market_strip.width, hud.market_strip.height);
      break;
  }
  place_decision(hud, width, height);
  place_prompt(hud, width, height);
}

void set_play_tab(PlayHud& hud, PlayTab tab) {
  hud.tab = tab;
  for (std::size_t i = 0; i < k_play_tab_count; ++i) {
    if (Widget* w = hud.ui.find(hud.tab_buttons[i])) {
      w->selected = i == static_cast<std::size_t>(tab);
    }
  }
  apply_visibility(hud);
}

std::optional<PlayTab> tab_for_button(const PlayHud& hud, WidgetId id) {
  for (std::size_t i = 0; i < k_play_tab_count; ++i) {
    if (hud.tab_buttons[i] == id) {
      return static_cast<PlayTab>(i);
    }
  }
  return std::nullopt;
}

void set_diplo_topic(PlayHud& hud, DiploTopic topic) {
  hud.topic = topic;
  for (std::size_t i = 0; i < hud.topic_buttons.size(); ++i) {
    if (Widget* w = hud.ui.find(hud.topic_buttons[i])) {
      w->selected = i == static_cast<std::size_t>(topic);
    }
  }
  apply_visibility(hud);
}

std::optional<DiploTopic> topic_for_button(const PlayHud& hud, WidgetId id) {
  for (std::size_t i = 0; i < hud.topic_buttons.size(); ++i) {
    if (hud.topic_buttons[i] == id) {
      return static_cast<DiploTopic>(i);
    }
  }
  return std::nullopt;
}

void set_content_visible(PlayHud& hud, WidgetId id, bool visible) {
  auto& hidden = hud.content_hidden;
  const auto it = std::find(hidden.begin(), hidden.end(), id);
  if (visible == (it == hidden.end())) {
    return;  // no change
  }
  if (visible) {
    hidden.erase(it);
  } else {
    hidden.push_back(id);
  }
  if (on_a_page(hud, id)) {
    apply_visibility(hud);
  } else {
    (void)hud.ui.set_visible(id, visible);
  }
}

void set_roster(PlayHud& hud, const std::vector<RosterEntry>& entries, std::string_view summary) {
  auto& card = hud.roster;
  card.shown = std::min(entries.size(), card.rows.size());
  for (const WidgetId id : {card.panel, card.title, card.icon, card.summary}) {
    set_content_visible(hud, id, card.shown > 0);
  }
  (void)hud.ui.set_label_text(card.summary, std::string(summary));
  for (std::size_t i = 0; i < card.rows.size(); ++i) {
    const auto& row = card.rows[i];
    const bool on = i < card.shown;
    for (const WidgetId id : {row.name, row.tier, row.bar, row.place}) {
      set_content_visible(hud, id, on);
    }
    if (!on) {
      continue;
    }
    const RosterEntry& e = entries[i];
    (void)hud.ui.set_label_text(row.name, e.name);
    (void)hud.ui.set_label_style(row.name, e.favored ? TextStyle::Heading : TextStyle::Body);
    (void)hud.ui.set_label_text(row.tier, e.tier);
    (void)hud.ui.set_label_style(row.tier, e.tier_tone);
    (void)hud.ui.set_label_text(row.place, e.place);
    (void)hud.ui.set_label_style(row.place, e.place_tone);
    if (Widget* bar = hud.ui.find(row.bar)) {
      bar->level = e.progress;
      bar->style = e.tier_tone;
    }
  }
}

void set_player_badge(PlayHud& hud, std::string_view text, std::uint8_t r,
                      std::uint8_t g, std::uint8_t b) {
  (void)hud.ui.set_label_text(hud.player_label, std::string(text));
  (void)hud.ui.set_fill(hud.player_swatch, r, g, b, 255);
}

void set_trend(PlayHud& hud, WidgetId icon, Trend trend) {
  Widget* w = hud.ui.find(icon);
  if (!w) {
    return;
  }
  // An empty box draws nothing, whatever page is open.
  w->bounds.height = trend == Trend::None ? 0 : gsg::text::cell_height();
  w->icon = trend == Trend::UpGood || trend == Trend::UpBad ? Icon::TrendingUp
                                                            : Icon::TrendingDown;
  w->style = trend == Trend::UpGood || trend == Trend::DownGood ? TextStyle::Good
                                                                : TextStyle::Bad;
}

void set_tile(PlayHud& hud, const Tile& tile, std::string_view value,
              TextStyle tone, std::string_view caption) {
  (void)hud.ui.set_label_text(tile.value, std::string(value));
  (void)hud.ui.set_label_style(tile.value, tone);
  if (!caption.empty()) {
    (void)hud.ui.set_label_text(tile.label, std::string(caption));
  }
}

void set_meter(PlayHud& hud, const Meter& meter, const MeterView& view) {
  (void)hud.ui.set_label_text(meter.value, view.value);
  (void)hud.ui.set_label_style(
      meter.value, view.tone == TextStyle::Body ? TextStyle::Heading : view.tone);
  (void)hud.ui.set_label_text(meter.note, view.note);
  (void)hud.ui.set_label_style(meter.note, view.note_tone);
  set_trend(hud, meter.trend, view.trend);
  if (Widget* bar = hud.ui.find(meter.bar)) {
    bar->level = view.level;
    bar->ghost = view.ghost;
    bar->mark = view.mark;
    bar->style = view.tone;
  }
}

void set_top_stat(PlayHud& hud, std::size_t index, std::string_view value,
                  TextStyle tone, Trend trend) {
  if (index >= hud.top_stats.size()) {
    return;
  }
  const TopStat& s = hud.top_stats[index];
  (void)hud.ui.set_label_text(s.value, std::string(value));
  (void)hud.ui.set_label_style(s.value, tone);
  (void)hud.ui.set_label_style(
      s.icon, tone == TextStyle::Heading ? TextStyle::Muted : tone);
  set_trend(hud, s.trend, trend);
}

void set_back_to_player(PlayHud& hud, bool on, std::string_view text) {
  if (Widget* button = hud.ui.find(hud.back_to_player_btn)) {
    button->text = std::string(text);
  }
  set_content_visible(hud, hud.back_to_player_btn, on);
}

void set_tile_visible(PlayHud& hud, const Tile& tile, bool on) {
  for (const WidgetId id : {tile.icon, tile.value, tile.label}) {
    set_content_visible(hud, id, on);
  }
}

void set_meter_visible(PlayHud& hud, const Meter& meter, bool on) {
  for (const WidgetId id : {meter.label, meter.note, meter.trend, meter.value, meter.bar}) {
    set_content_visible(hud, id, on);
  }
}

void set_region_card(PlayHud& hud, bool on) {
  hud.region_on = on;
  const PlayCard& card = hud.region;
  for (const WidgetId id : {card.panel, card.title, card.icon}) {
    set_content_visible(hud, id, on);
  }
  for (const Tile& t : card.tiles) {
    set_tile_visible(hud, t, on);
  }
  for (const Meter& m : card.meters) {
    set_meter_visible(hud, m, on);
  }
}

void set_notice(PlayHud& hud, std::string_view text, TextStyle tone) {
  hud.notice_opens.reset();
  (void)hud.ui.set_label_text(hud.notice_label, std::string(text));
  (void)hud.ui.set_label_style(hud.notice_icon,
                               tone == TextStyle::Warning ? tone : TextStyle::Heading);
  if (tone == TextStyle::Bad) {
    (void)hud.ui.set_fill(hud.notice_panel, 128, 38, 42, 255);
  } else if (tone == TextStyle::Good) {
    (void)hud.ui.set_fill(hud.notice_panel, 30, 84, 58, 255);
  } else {
    (void)hud.ui.set_fill(hud.notice_panel, 84, 66, 22, 255);
  }
  if (Widget* icon = hud.ui.find(hud.notice_icon)) {
    icon->icon = tone == TextStyle::Bad ? Icon::AlertTriangle : Icon::Flag;
  }
  for (const WidgetId id : {hud.notice_panel, hud.notice_icon, hud.notice_label}) {
    set_content_visible(hud, id, !text.empty());
  }
}

void set_prompt(PlayHud& hud, std::string_view title, std::string_view note) {
  hud.prompt_open = !title.empty();
  (void)hud.ui.set_label_text(hud.prompt_title, std::string(title));
  (void)hud.ui.set_label_text(hud.prompt_note, std::string(note));
  for (const WidgetId id : {hud.prompt_panel, hud.prompt_title, hud.prompt_note}) {
    (void)hud.ui.set_visible(id, hud.prompt_open);
  }
}

bool is_notice(const PlayHud& hud, WidgetId id) noexcept {
  return id != k_invalid_id &&
         (id == hud.notice_panel || id == hud.notice_icon || id == hud.notice_label);
}

namespace {

/// Fill one answer. A closed one keeps its name, greyed, with the reason under
/// it; a null one is hidden.
void set_action(PlayHud& hud, const CrisisAction& a, const CrisisCardView::Action* view) {
  auto& ui = hud.ui;
  const CrisisCardView::Action v = view ? *view : CrisisCardView::Action{};
  set_content_visible(hud, a.button, view && v.enabled);
  set_content_visible(hud, a.effect, view != nullptr);
  set_content_visible(hud, a.cost, view != nullptr);
  if (Widget* b = ui.find(a.button)) {
    b->text = v.label;
    b->fill_r = 110;
    b->fill_g = 40;
    b->fill_b = 44;
    b->fill_a = v.danger ? 255 : 0;
  }
  (void)ui.set_label_text(a.effect, v.enabled ? v.effect : v.label);
  (void)ui.set_label_style(a.effect, v.enabled ? v.effect_tone : TextStyle::Muted);
  (void)ui.set_label_text(a.cost, v.cost);
}

}  // namespace

void set_topic_card(PlayHud& hud, const TopicCardView& view) {
  auto& ui = hud.ui;
  const TopicCard& card = hud.topic_card;
  set_content_visible(hud, card.swatch, view.country);
  set_content_visible(hud, card.icon, !view.country);
  if (Widget* icon = ui.find(card.icon)) {
    icon->icon = view.icon;
  }
  (void)ui.set_label_text(card.title, view.title);
  // All or none, so a seat nobody holds still shows.
  const bool council = !view.seats.empty();
  set_content_visible(hud, card.seats_head, council);
  (void)ui.set_label_text(card.seats_head, council ? view.seats_head : "");
  for (std::size_t i = 0; i < card.seats.size(); ++i) {
    set_content_visible(hud, card.seats[i].tile, council);
    set_content_visible(hud, card.seats[i].text, council);
    if (!council) {
      continue;
    }
    const TopicCardView::Seat seat = i < view.seats.size() ? view.seats[i] : TopicCardView::Seat{};
    (void)ui.set_label_text(card.seats[i].text, seat.text);
    if (seat.tone == TextStyle::Good) {
      (void)ui.set_fill(card.seats[i].tile, 34, 92, 68, 255);
    } else if (seat.tone == TextStyle::Bad) {
      (void)ui.set_fill(card.seats[i].tile, 110, 40, 44, 255);
    } else {
      (void)ui.set_fill(card.seats[i].tile, 52, 60, 70, 255);
    }
  }
  for (std::size_t i = 0; i < card.meters.size(); ++i) {
    const Meter& m = card.meters[i];
    const bool used = i < view.meters.size();
    set_meter_visible(hud, m, used);
    if (used) {
      (void)ui.set_label_text(m.label, view.meters[i].name);
      set_meter(hud, m, view.meters[i].view);
      if (Widget* bar = ui.find(m.bar)) {
        bar->centered = view.meters[i].centered;
      }
    }
  }
  for (std::size_t i = 0; i < card.lines.size(); ++i) {
    const auto& line = card.lines[i];
    const bool used = i < view.lines.size() && !view.lines[i].text.empty();
    set_content_visible(hud, line.icon, used);
    set_content_visible(hud, line.text, used);
    (void)ui.set_label_text(line.text, used ? view.lines[i].text : "");
    if (used) {
      (void)ui.set_label_style(line.text, view.lines[i].tone);
      (void)ui.set_label_style(line.icon, view.lines[i].tone);
      if (Widget* icon = ui.find(line.icon)) {
        icon->icon = view.lines[i].icon;
      }
    }
  }
  for (std::size_t i = 0; i < card.actions.size(); ++i) {
    set_action(hud, card.actions[i], i < view.actions.size() ? &view.actions[i] : nullptr);
  }
  (void)ui.set_label_text(card.reply, view.reply);
  (void)ui.set_label_style(card.reply, view.reply_tone);
}

std::optional<std::size_t> topic_action_for_button(const PlayHud& hud, WidgetId id) {
  for (std::size_t i = 0; i < hud.topic_card.actions.size(); ++i) {
    if (hud.topic_card.actions[i].button == id) {
      return i;
    }
  }
  return std::nullopt;
}

void set_crisis_card(PlayHud& hud, const CrisisCardView& view) {
  auto& ui = hud.ui;
  CrisisCard& card = hud.crisis;
  card.on = true;
  for (const WidgetId id : {card.panel, card.icon, card.title, card.cause, card.reply,
                            card.others_head, card.heads[0], card.heads[1]}) {
    set_content_visible(hud, id, true);
  }
  (void)ui.set_label_text(card.title, view.title);
  (void)ui.set_label_text(card.cause, view.cause);
  (void)ui.set_label_text(card.defence.label, view.defence_label);
  set_meter_visible(hud, card.risk, true);
  set_meter_visible(hud, card.defence, true);
  set_meter(hud, card.risk, view.risk);
  set_meter(hud, card.defence, view.defence);
  for (std::size_t side = 0; side < card.actions.size(); ++side) {
    for (std::size_t i = 0; i < k_crisis_rows; ++i) {
      set_action(hud, card.actions[side][i],
                 i < view.actions[side].size() ? &view.actions[side][i] : nullptr);
    }
  }
  (void)ui.set_label_text(card.reply, view.reply);
  (void)ui.set_label_style(card.reply, view.reply_tone);
  (void)ui.set_label_text(card.others_head, view.others.empty() ? "" : "Other crises");
  for (std::size_t i = 0; i < card.others.size(); ++i) {
    const bool used = i < view.others.size();
    set_content_visible(hud, card.others[i], used);
    if (Widget* b = ui.find(card.others[i]); b && used) {
      b->text = view.others[i];
    }
  }
}

void hide_crisis_card(PlayHud& hud) {
  CrisisCard& card = hud.crisis;
  card.on = false;
  for (const WidgetId id : {card.panel, card.icon, card.title, card.cause, card.reply,
                            card.others_head, card.heads[0], card.heads[1]}) {
    set_content_visible(hud, id, false);
  }
  set_meter_visible(hud, card.risk, false);
  set_meter_visible(hud, card.defence, false);
  for (const auto& side : card.actions) {
    for (const CrisisAction& a : side) {
      for (const WidgetId id : {a.button, a.effect, a.cost}) {
        set_content_visible(hud, id, false);
      }
    }
  }
  for (const WidgetId id : card.others) {
    set_content_visible(hud, id, false);
  }
}

void set_diplo_lines(PlayHud& hud,
                     const std::vector<std::pair<std::string, TextStyle>>& lines) {
  for (std::size_t i = 0; i < hud.diplo_lines.size(); ++i) {
    const bool used = i < lines.size();
    (void)hud.ui.set_label_text(hud.diplo_lines[i], used ? lines[i].first : "");
    (void)hud.ui.set_label_style(hud.diplo_lines[i],
                                 used ? lines[i].second : TextStyle::Body);
  }
}

void set_peace_card(PlayHud& hud, bool on) {
  PeaceCard& card = hud.peace;
  card.on = on;
  for (const WidgetId id : {card.panel, card.title, card.icon, card.answer}) {
    set_content_visible(hud, id, on);
  }
  if (!on) {
    for (std::size_t i = 0; i < card.rows.size(); ++i) {
      set_peace_row(hud, i, {}, {}, {}, {}, false);
    }
    set_meter_visible(hud, card.ask, false);
    for (const WidgetId id : {card.more_label, card.more_btn, card.best_btn, hud.peace_btn}) {
      set_content_visible(hud, id, false);
    }
  }
}

void set_peace_row(PlayHud& hud, std::size_t index, std::string_view region,
                   std::string_view name, std::string_view keep_text,
                   std::string_view back_text, bool stays) {
  if (index >= hud.peace.rows.size()) {
    return;
  }
  auto& row = hud.peace.rows[index];
  row.region = std::string(region);
  (void)hud.ui.set_label_text(row.name, std::string(name));
  const auto fill = [&](WidgetId id, std::string_view text, bool selected) {
    if (Widget* b = hud.ui.find(id)) {
      b->text = std::string(text);
      b->selected = selected;
    }
  };
  fill(row.keep_btn, keep_text, stays);
  fill(row.back_btn, back_text, !stays);
  for (const WidgetId id : {row.swatch, row.name, row.keep_btn, row.back_btn}) {
    set_content_visible(hud, id, !region.empty());
  }
}

PlayHud build_play_hud(int width, int height) {
  PlayHud hud;
  auto& ui = hud.ui;

  // Building blocks. Each adds its widgets to `made`, so a page can claim them.
  std::vector<WidgetId> made;
  const auto keep = [&](WidgetId id) {
    made.push_back(id);
    return id;
  };
  const auto panel = [&] { return keep(ui.add_panel({0, 0, 10, 10}, k_z_panel)); };
  const auto label = [&](std::string text, TextStyle style = TextStyle::Body) {
    return keep(ui.add_label(0, 0, std::move(text), k_z_label, style));
  };
  const auto icon = [&](Icon glyph, TextStyle style = TextStyle::Muted) {
    return keep(ui.add_icon(0, 0, glyph, gsg::text::cell_height(), k_z_label, style));
  };
  const auto button = [&](const char* text) {
    return keep(ui.add_button({0, 0, 10, 10}, text, k_z_button));
  };
  const auto swatch = [&] {
    const WidgetId id = keep(ui.add_panel({0, 0, k_swatch_w, k_swatch_h}, k_z_label));
    (void)ui.set_fill(id, 72, 80, 90, 255);
    return id;
  };
  const auto tile = [&](Icon glyph, const char* caption) {
    Tile t;
    t.icon = icon(glyph);
    t.value = label("-", TextStyle::Heading);
    (void)ui.set_text_size(t.value, k_tile_px);
    t.label = label(caption, TextStyle::Muted);
    return t;
  };
  const auto meter = [&](const char* name) {
    Meter m;
    m.label = label(name);
    m.note = label("", TextStyle::Muted);
    m.trend = icon(Icon::TrendingUp);
    m.value = label("-", TextStyle::Heading);
    m.bar = keep(ui.add_bar({0, 0, 10, k_meter_bar_h}, k_z_label));
    set_trend(hud, m.trend, Trend::None);
    return m;
  };
  struct TileSpec {
    Icon glyph;
    const char* caption;
  };
  const auto card = [&](const char* title, Icon glyph, int cols,
                        std::initializer_list<TileSpec> tiles,
                        std::initializer_list<const char*> meters) {
    PlayCard c;
    c.panel = panel();
    c.title = label(title, TextStyle::Heading);
    c.icon = icon(glyph, TextStyle::Heading);
    c.glyph = glyph;
    c.tile_cols = cols;
    for (const TileSpec& t : tiles) {
      c.tiles.push_back(tile(t.glyph, t.caption));
    }
    for (const char* m : meters) {
      c.meters.push_back(meter(m));
    }
    return c;
  };
  const auto claim_page = [&](PlayTab page) {
    for (const WidgetId id : made) {
      hud.page_members.emplace_back(id, page);
    }
    made.clear();
  };

  hud.top_panel = panel();
  hud.player_swatch = swatch();
  hud.player_label = label("-", TextStyle::Heading);
  static constexpr Icon k_stat_icons[] = {Icon::Coins, Icon::Certificate, Icon::Users,
                                          Icon::Flame, Icon::Shield};
  static constexpr const char* k_stat_names[] = {"Treasury", "Debt", "Approval", "Unrest",
                                                 "Soldiers"};
  static_assert(std::size(k_stat_icons) == std::tuple_size_v<decltype(hud.top_stats)> &&
                std::size(k_stat_names) == std::size(k_stat_icons));
  for (std::size_t i = 0; i < hud.top_stats.size(); ++i) {
    TopStat& s = hud.top_stats[i];
    s.icon = icon(k_stat_icons[i]);
    s.name = label(k_stat_names[i], TextStyle::Muted);
    s.value = label("-", TextStyle::Heading);
    (void)ui.set_text_size(s.value, 16);
    s.trend = icon(Icon::TrendingUp);
    set_trend(hud, s.trend, Trend::None);
  }
  hud.date_label = label("-");
  hud.state_label = label("Paused", TextStyle::Warning);
  hud.pause_btn = button("Pause");
  hud.speed_day_btn = button("Day");
  hud.speed_week_btn = button("Week");
  hud.speed_month_btn = button("Month");
  hud.save_btn = button("Save");
  hud.help_btn = button("Help");
  hud.menu_btn = button("Menu");

  static constexpr std::pair<const char*, Icon> k_tabs[] = {
      {"Map", Icon::Target},     {"Policy", Icon::Scale},
      {"Military", Icon::Shield}, {"Diplomacy", Icon::Flag},
      {"Market", Icon::Store},
  };
  static_assert(std::size(k_tabs) == k_play_tab_count);
  for (std::size_t i = 0; i < k_play_tab_count; ++i) {
    hud.tab_buttons[i] = button(k_tabs[i].first);
    if (Widget* w = ui.find(hud.tab_buttons[i])) {
      w->icon = k_tabs[i].second;
      w->has_icon = true;
    }
  }
  hud.message_panel = panel();
  hud.message_label = label("");
  hud.notice_panel = panel();
  (void)ui.set_fill(hud.notice_panel, 84, 66, 22, 255);
  hud.notice_icon = icon(Icon::Flag, TextStyle::Warning);
  hud.notice_label = label("", TextStyle::Heading);
  made.clear();  // the bars above are on every page

  // Map: one card for the country on view, one for a selected region.
  hud.country = card("-", Icon::Flag, 2,
                     {{Icon::Users, "People"},
                      {Icon::Cash, "Income per person"},
                      {Icon::Coins, "Treasury"},
                      {Icon::Scale, "Debt"},
                      {Icon::Shield, "Soldiers"},
                      {Icon::Target, "Army readiness"}},
                     {"Approval", "Unrest", "Industry", "Trust", "Doctrine"});
  (void)ui.set_visible(hud.country.icon, false);
  std::erase(made, hud.country.icon);  // the flag swatch takes its place
  hud.country_swatch = swatch();
  hud.country_note = label("", TextStyle::Muted);
  hud.country_leader = label("", TextStyle::Muted);
  hud.country_politics = label("");
  hud.region = card("-", Icon::Flag, 1, {{Icon::Users, "People"}}, {"Unrest"});
  hud.back_to_player_btn = button("Back");
  claim_page(PlayTab::Globe);

  // Policy: what each column's sliders build is the meter at its top.
  hud.policy_sections.push_back(card("Economy", Icon::Factory, 1, {}, {"Industry"}));
  hud.policy_sections.push_back(
      card("Revenue and security", Icon::Coins, 1, {}, {"Doctrine"}));
  hud.policy_sections.push_back(card("Society", Icon::Users, 1, {}, {"Trust"}));
  for (auto& why : hud.policy_why) {
    why.lead = label("", TextStyle::Muted);
    for (auto& id : why.causes) {
      id = label("");
    }
  }
  static constexpr const char* k_names[] = {
      "Agriculture",     "Energy",          "Materials",      "Research",
      "Infrastructure",  "Tax rate",        "Public spending", "Debt repayment",
      "Military",        "Policing",        "Stability",      "Education",
      "Healthcare",      "Welfare",         "Anti-corruption",
  };
  static_assert(std::size(k_names) == std::tuple_size_v<decltype(hud.rows)>,
                "one name per policy row");
  for (std::size_t i = 0; i < hud.rows.size(); ++i) {
    auto& row = hud.rows[i];
    row.name = label(k_names[i]);
    row.bar = keep(ui.add_bar({0, 0, 10, k_policy_bar_h}, k_z_label));
    row.value = label("-", TextStyle::Heading);
    row.minus = button("-");
    row.plus = button("+");
  }
  hud.laws.panel = panel();
  hud.laws.title = label("Laws", TextStyle::Heading);
  hud.laws.icon = icon(hud.laws.glyph, TextStyle::Heading);
  hud.laws.summary = label("", TextStyle::Muted);
  for (auto& law : hud.laws.rows) {
    law.name = label("");
    law.effect = label("", TextStyle::Muted);
    law.status = label("", TextStyle::Muted);
    law.action = button("Enact");
  }
  hud.laws.crackdown_btn = button("Order a crackdown");
  (void)ui.set_fill(hud.laws.crackdown_btn, 110, 40, 44, 255);
  claim_page(PlayTab::Policy);

  // P3c: doctrine, credibility (what the AI reads), war exhaustion and the
  // companies that need to rotate out to heal.
  hud.military.push_back(card("Forces", Icon::Shield, 2,
                              {{Icon::Users, "Companies"},
                               {Icon::Coins, "Companies cost a year"},
                               {Icon::Cash, "Army budget a year"},
                               {Icon::Target, "Defence with allies"},
                               {Icon::TrendingUp, "Experience of recruits"},
                               {Icon::Flag, "Busy keeping order"},
                               {Icon::AlertTriangle, "Companies need rest"}},
                              {}));
  hud.military.push_back(card("Condition", Icon::Target, 1, {},
                              {"Readiness", "Doctrine", "War exhaustion",
                               "Public support for the war"}));
  hud.roster.panel = panel();
  hud.roster.title = label("Your companies", TextStyle::Heading);
  hud.roster.icon = icon(Icon::Users, TextStyle::Heading);
  hud.roster.summary = label("", TextStyle::Muted);
  for (auto& row : hud.roster.rows) {
    row.name = label("");
    row.tier = label("");
    row.bar = keep(ui.add_bar({0, 0, k_roster_bar_w, k_policy_bar_h}, k_z_label));
    row.place = label("", TextStyle::Muted);
  }
  claim_page(PlayTab::Military);

  // Under the market: goods in and out, and how safe the supply chains are.
  hud.trade.push_back(card("Your trade", Icon::ArrowsExchange, 4,
                           {{Icon::TrendingUp, "Exports a year"},
                            {Icon::Package, "Imports a year"},
                            {Icon::Factory, "Factory supplies"},
                            {Icon::Shield, "Can switch supplier"}},
                           {}));
  claim_page(PlayTab::Trade);
  build_market_page(hud);

  const auto topic_side = [&](std::size_t from, bool relations) {
    for (std::size_t i = from; i < made.size(); ++i) {
      hud.topic_members.emplace_back(made[i], relations);
    }
  };
  static constexpr std::pair<const char*, Icon> k_topics[] = {
      {"Relations", Icon::Users}, {"Intelligence", Icon::Target}, {"Nuclear", Icon::Shield},
      {"UN, IMF", Icon::Flag}};
  static_assert(std::size(k_topics) == k_diplo_topic_count);
  for (std::size_t i = 0; i < k_diplo_topic_count; ++i) {
    hud.topic_buttons[i] = button(k_topics[i].first);
    if (Widget* w = ui.find(hud.topic_buttons[i])) {
      w->icon = k_topics[i].second;
      w->has_icon = true;
    }
  }
  const std::size_t relations_from = made.size();
  hud.diplo_panel = panel();
  hud.diplo_swatch = swatch();
  hud.diplo_title = label("Diplomacy", TextStyle::Heading);
  hud.diplo_stance = meter("Their view of you");
  if (Widget* bar = ui.find(hud.diplo_stance.bar)) {
    bar->centered = true;
  }
  hud.diplo_reputation = meter("Your reputation");
  if (Widget* bar = ui.find(hud.diplo_reputation.bar)) {
    bar->centered = true;
  }
  hud.diplo_exhaustion[0] = meter("Your war exhaustion");
  hud.diplo_exhaustion[1] = meter("Their war exhaustion");
  for (WidgetId& id : hud.diplo_lines) {
    id = label("");
  }
  hud.diplo_status = label("", TextStyle::Muted);
  hud.aid_btn = button("Send aid");
  hud.alliance_btn = button("Propose alliance");
  hud.lift_btn = button("Lift sanctions");
  hud.sanction_btn = button("Impose sanctions");
  hud.peace_btn = button("Offer peace");
  (void)ui.set_fill(hud.peace_btn, 34, 92, 68, 255);
  hud.war_btn = button("Declare war");
  (void)ui.set_fill(hud.war_btn, 110, 40, 44, 255);
  hud.peace.panel = panel();
  hud.peace.title = label("Peace terms", TextStyle::Heading);
  hud.peace.icon = icon(Icon::Scale, TextStyle::Heading);
  hud.peace.answer = label("");
  for (auto& row : hud.peace.rows) {
    row.swatch = swatch();
    row.name = label("");
    row.keep_btn = button("");
    row.back_btn = button("");
  }
  hud.peace.more_label = label("", TextStyle::Muted);
  hud.peace.more_btn = button("More");
  hud.peace.ask = meter("What you ask of them");
  hud.peace.best_btn = button("Best deal");
  topic_side(relations_from, true);

  const std::size_t topic_from = made.size();
  hud.topic_card.panel = panel();
  hud.topic_card.swatch = swatch();
  hud.topic_card.icon = icon(Icon::Target, TextStyle::Heading);
  hud.topic_card.title = label("", TextStyle::Heading);
  hud.topic_card.seats_head = label("", TextStyle::Muted);
  for (auto& seat : hud.topic_card.seats) {
    seat.tile = keep(ui.add_panel({0, 0, 10, 10}, k_z_label));
    seat.text = keep(ui.add_label(0, 0, "", k_z_button));
  }
  for (Meter& m : hud.topic_card.meters) {
    m = meter("");
  }
  for (auto& line : hud.topic_card.lines) {
    line.icon = icon(Icon::Target);
    line.text = label("");
  }
  for (CrisisAction& a : hud.topic_card.actions) {
    a.button = button("");
    a.effect = label("");
    a.cost = label("", TextStyle::Muted);
  }
  hud.topic_card.reply = label("");
  topic_side(topic_from, false);

  hud.crisis.panel = panel();
  hud.crisis.icon = icon(Icon::AlertTriangle, TextStyle::Bad);
  hud.crisis.title = label("", TextStyle::Heading);
  hud.crisis.cause = label("");
  hud.crisis.risk = meter("Risk of war");
  hud.crisis.defence = meter("Your defence");
  hud.crisis.heads[0] = label("Talk it down", TextStyle::Accent);
  hud.crisis.heads[1] = label("Face it down", TextStyle::Accent);
  for (auto& side : hud.crisis.actions) {
    for (CrisisAction& a : side) {
      a.button = button("");
      a.effect = label("");
      a.cost = label("", TextStyle::Muted);
    }
  }
  hud.crisis.reply = label("");
  hud.crisis.others_head = label("", TextStyle::Muted);
  for (WidgetId& id : hud.crisis.others) {
    id = button("");
  }
  hud.offers.panel = panel();
  hud.offers.title = label("Offers", TextStyle::Heading);
  hud.offers.icon = icon(hud.offers.glyph, TextStyle::Heading);
  for (auto& row : hud.offers.rows) {
    row.swatch = swatch();
    row.text = label("");
    row.when = label("", TextStyle::Muted);
    row.button = button("Answer");
  }
  claim_page(PlayTab::Diplomacy);

  // Hidden until the data behind them says otherwise.
  hud.content_hidden = {hud.back_to_player_btn, hud.lift_btn, hud.peace_btn,
                        hud.laws.crackdown_btn};
  set_region_card(hud, false);
  hide_crisis_card(hud);
  set_roster(hud, {}, "");
  set_notice(hud, "");
  set_peace_card(hud, false);
  for (const Meter& m : hud.diplo_exhaustion) {
    set_meter_visible(hud, m, false);
  }

  set_meter_visible(hud, hud.diplo_reputation, false);

  set_offers(hud, {});
  set_topic_card(hud, {});
  set_diplo_topic(hud, DiploTopic::Relations);

  // Decision card: above everything, hidden until opened.
  {
    auto& d = hud.decision;
    d.panel = ui.add_panel({0, 0, 10, 10}, k_z_card_panel);
    d.swatch = ui.add_panel({0, 0, k_swatch_w, k_swatch_h}, k_z_card_label);
    (void)ui.set_fill(d.swatch, 72, 80, 90, 255);
    d.who = ui.add_label(0, 0, "", k_z_card_label, TextStyle::Heading);
    d.when = ui.add_label(0, 0, "", k_z_card_label, TextStyle::Muted);
    d.icon = ui.add_icon(0, 0, Icon::Flag, k_card_icon, k_z_card_label, TextStyle::Accent);
    d.title = ui.add_label(0, 0, "", k_z_card_label, TextStyle::Heading);
    (void)ui.set_text_size(d.title, k_card_title_px);
    d.reason = ui.add_label(0, 0, "", k_z_card_label);
    for (auto& line : d.lines) {
      line.icon = ui.add_icon(0, 0, Icon::Flag, gsg::text::cell_height(), k_z_card_label);
      line.text = ui.add_label(0, 0, "", k_z_card_label);
    }
    d.note = ui.add_label(0, 0, "", k_z_card_label, TextStyle::Muted);
    d.accept_btn = ui.add_button({0, 0, 10, 10}, "Accept", k_z_card_button);
    (void)ui.set_fill(d.accept_btn, 28, 98, 74, 255);
    d.decline_btn = ui.add_button({0, 0, 10, 10}, "Decline", k_z_card_button);
    d.later_btn = ui.add_button({0, 0, 10, 10}, "Decide later", k_z_card_button);
    close_decision(hud);
  }

  hud.prompt_panel = ui.add_panel({0, 0, 10, 10}, k_z_prompt_panel);
  (void)ui.set_fill(hud.prompt_panel, 84, 66, 22, 255);
  hud.prompt_title = ui.add_label(0, 0, "", k_z_prompt_label, TextStyle::Heading);
  (void)ui.set_text_size(hud.prompt_title, k_card_title_px);
  hud.prompt_note = ui.add_label(0, 0, "", k_z_prompt_label);
  set_prompt(hud, "", "");

  // Right-click country menu: above every page, hidden until opened.
  {
    auto& m = hud.country_menu;
    m.panel = ui.add_panel({0, 0, 10, 10}, k_z_menu_panel);
    m.title = ui.add_label(0, 0, "", k_z_menu_label, TextStyle::Heading);
    m.summary = ui.add_label(0, 0, "", k_z_menu_label, TextStyle::Muted);
    m.result = ui.add_label(0, 0, "", k_z_menu_label, TextStyle::Good);
    m.close_btn = ui.add_button({0, 0, 10, 10}, "x", k_z_menu_button);
    for (auto& row : m.rows) {
      row.button = ui.add_button({0, 0, 10, 10}, "", k_z_menu_button);
      row.label = ui.add_label(0, 0, "", k_z_menu_label, TextStyle::Muted);
      row.detail = ui.add_label(0, 0, "", k_z_menu_label, TextStyle::Muted);
    }
    close_country_menu(hud);
  }

  if (auto* day = ui.find(hud.speed_day_btn)) {
    day->selected = true;
  }

  set_play_tab(hud, PlayTab::Globe);
  layout_play_hud(hud, width, height);
  return hud;
}

void set_offers(PlayHud& hud, const std::vector<OfferRowView>& rows) {
  const std::size_t count = std::min(rows.size(), k_offer_rows);
  const OffersCard& card = hud.offers;
  for (const WidgetId id : {card.panel, card.title, card.icon}) {
    set_content_visible(hud, id, count > 0);
  }
  for (std::size_t i = 0; i < k_offer_rows; ++i) {
    const auto& row = card.rows[i];
    const bool on = i < count;
    for (const WidgetId id : {row.swatch, row.text, row.when, row.button}) {
      set_content_visible(hud, id, on);
    }
    (void)hud.ui.set_label_text(row.text, on ? rows[i].text : "");
    (void)hud.ui.set_label_text(row.when, on ? rows[i].when : "");
    (void)hud.ui.set_label_style(row.when, on ? rows[i].when_tone : TextStyle::Muted);
  }
  if (Widget* tab = hud.ui.find(hud.tab_buttons[static_cast<std::size_t>(PlayTab::Diplomacy)])) {
    tab->text = count > 0 ? "Diplomacy (" + std::to_string(count) + ")" : "Diplomacy";
  }
}

std::optional<std::size_t> offer_row_for_button(const PlayHud& hud, WidgetId id) {
  for (std::size_t i = 0; i < k_offer_rows; ++i) {
    if (hud.offers.rows[i].button == id) {
      return i;
    }
  }
  return std::nullopt;
}

void open_decision(PlayHud& hud, std::uint32_t subject, const DecisionView& view) {
  auto& d = hud.decision;
  auto& ui = hud.ui;
  d.open = true;
  d.subject = subject;
  (void)ui.set_label_text(d.who, view.who);
  (void)ui.set_label_text(d.when, view.when);
  (void)ui.set_label_text(d.title, view.title);
  (void)ui.set_label_text(d.reason, view.reason);
  (void)ui.set_label_text(d.note, view.note);
  if (Widget* w = ui.find(d.icon)) {
    w->icon = view.icon;
  }
  for (std::size_t i = 0; i < d.lines.size(); ++i) {
    const auto& line = d.lines[i];
    const bool on = i < view.lines.size();
    (void)ui.set_label_text(line.text, on ? view.lines[i].text : "");
    if (on) {
      (void)ui.set_label_style(line.icon, view.lines[i].tone);
      if (Widget* w = ui.find(line.icon)) {
        w->icon = view.lines[i].icon;
      }
    }
    (void)ui.set_visible(line.icon, on);
    (void)ui.set_visible(line.text, on);
  }
  const std::pair<WidgetId, const std::string&> buttons[] = {
      {d.accept_btn, view.accept}, {d.decline_btn, view.decline}, {d.later_btn, view.later}};
  for (const auto& [id, text] : buttons) {
    if (Widget* w = ui.find(id)) {
      w->text = text;
    }
    (void)ui.set_visible(id, true);
  }
  for (const WidgetId id : {d.panel, d.swatch, d.who, d.when, d.icon, d.title, d.reason, d.note}) {
    (void)ui.set_visible(id, true);
  }
}

void close_decision(PlayHud& hud) {
  auto& d = hud.decision;
  d.open = false;
  d.subject = 0;
  for (const WidgetId id : {d.panel, d.swatch, d.who, d.when, d.icon, d.title, d.reason, d.note,
                            d.accept_btn, d.decline_btn, d.later_btn}) {
    (void)hud.ui.set_visible(id, false);
  }
  for (const auto& line : d.lines) {
    (void)hud.ui.set_visible(line.icon, false);
    (void)hud.ui.set_visible(line.text, false);
  }
}

bool decision_contains(const PlayHud& hud, int x, int y) {
  const auto* w = hud.decision.open ? hud.ui.find(hud.decision.panel) : nullptr;
  return w && w->bounds.contains(hud.ui.to_layout(x), hud.ui.to_layout(y));
}

void close_country_menu(PlayHud& hud) {
  auto& m = hud.country_menu;
  m.open = false;
  for (const WidgetId id : {m.panel, m.title, m.summary, m.result, m.close_btn}) {
    (void)hud.ui.set_visible(id, false);
  }
  for (auto& row : m.rows) {
    (void)hud.ui.set_visible(row.button, false);
    (void)hud.ui.set_visible(row.label, false);
    (void)hud.ui.set_visible(row.detail, false);
    row.action = -1;
  }
}

void open_country_menu(PlayHud& hud, int x, int y, int screen_w, int screen_h,
                       std::string_view target, std::string_view title,
                       std::string_view summary,
                       const std::vector<CountryMenuEntry>& entries) {
  auto& m = hud.country_menu;
  auto& ui = hud.ui;
  // Everything below is in layout pixels; the anchor stays as it was given.
  screen_w = ui.to_layout(screen_w);
  screen_h = ui.to_layout(screen_h);
  const bool same_target = m.open && m.target == target;
  close_country_menu(hud);
  m.open = true;
  m.target = std::string(target);
  m.anchor_x = x;
  m.anchor_y = y;
  x = ui.to_layout(x);
  y = ui.to_layout(y);
  if (!same_target) {
    (void)ui.set_label_text(m.result, "");
  }
  (void)ui.set_label_text(m.title, std::string(title));
  (void)ui.set_label_text(m.summary, std::string(summary));

  auto width_of = [&](WidgetId id) {
    const Widget* w = ui.find(id);
    return w ? w->bounds.width : 0;
  };
  const std::size_t count = std::min(entries.size(), m.rows.size());
  int detail_w = 0;
  for (std::size_t i = 0; i < count; ++i) {
    const auto& e = entries[i];
    auto& row = m.rows[i];
    row.action = (!e.header && e.enabled) ? e.action : -1;
    if (auto* b = ui.find(row.button)) {
      b->text = e.label;
      b->fill_r = 110;
      b->fill_g = 40;
      b->fill_b = 44;
      b->fill_a = e.danger ? 255 : 0;
    }
    (void)ui.set_label_text(row.label, e.label);
    (void)ui.set_label_style(row.label, e.header ? TextStyle::Accent : TextStyle::Muted);
    (void)ui.set_label_text(row.detail, e.header ? std::string() : e.detail);
    (void)ui.set_label_style(row.detail, e.enabled ? TextStyle::Body : TextStyle::Muted);
    if (!e.header) {
      detail_w = std::max(detail_w, width_of(row.detail));
    }
  }

  const int band = k_menu_pad + 2 * k_line + 6;
  int body_h = 0;
  for (std::size_t i = 0; i < count; ++i) {
    body_h += entries[i].header ? k_menu_header_pitch : k_menu_pitch;
  }
  const int result_h = k_line + k_menu_pad;
  const int w = std::max({k_menu_min_w,
                          width_of(m.title) + k_menu_close_w + 3 * k_menu_pad,
                          width_of(m.summary) + 2 * k_menu_pad,
                          k_menu_btn_w + k_menu_detail_gap + detail_w + 2 * k_menu_pad});
  const int h = band + k_menu_body_gap + body_h + result_h;
  // Keep the whole menu on screen; open toward the free side.
  int px = x + 4;
  int py = y + 4;
  if (px + w > screen_w - k_margin) px = std::max(k_margin, x - w - 4);
  if (py + h > screen_h - k_margin) py = std::max(k_margin, screen_h - k_margin - h);
  px = std::max(0, std::min(px, std::max(0, screen_w - w)));
  py = std::max(0, py);

  place_panel(ui, m.panel, {px, py, w, h}, band);
  (void)ui.set_bounds(m.title, {px + k_menu_pad, py + k_menu_pad, 0, 0});
  (void)ui.set_bounds(m.summary, {px + k_menu_pad, py + k_menu_pad + k_line, 0, 0});
  (void)ui.set_bounds(m.close_btn, {px + w - k_menu_pad - k_menu_close_w, py + k_menu_pad,
                                    k_menu_close_w, k_menu_btn_h});
  for (const WidgetId id : {m.panel, m.title, m.summary, m.close_btn, m.result}) {
    (void)ui.set_visible(id, true);
  }

  int ry = py + band + k_menu_body_gap;
  const int text_h = gsg::text::cell_height();
  for (std::size_t i = 0; i < count; ++i) {
    const auto& e = entries[i];
    auto& row = m.rows[i];
    const int pitch = e.header ? k_menu_header_pitch : k_menu_pitch;
    const int text_y = ry + std::max(0, (k_menu_btn_h - text_h) / 2);
    if (e.header) {
      (void)ui.set_bounds(row.label, {px + k_menu_pad, text_y + 2, 0, 0});
      (void)ui.set_visible(row.label, true);
    } else {
      if (e.enabled) {
        (void)ui.set_bounds(row.button, {px + k_menu_pad, ry, k_menu_btn_w, k_menu_btn_h});
        (void)ui.set_visible(row.button, true);
      } else {
        (void)ui.set_bounds(row.label, {px + k_menu_pad + 8, text_y, 0, 0});
        (void)ui.set_visible(row.label, true);
      }
      (void)ui.set_bounds(row.detail,
                          {px + k_menu_pad + k_menu_btn_w + k_menu_detail_gap, text_y, 0, 0});
      (void)ui.set_visible(row.detail, true);
    }
    ry += pitch;
  }
  (void)ui.set_bounds(m.result, {px + k_menu_pad, ry + 2, 0, 0});
}

std::optional<int> country_menu_action(const PlayHud& hud, WidgetId id) {
  const auto& m = hud.country_menu;
  if (!m.open || id == k_invalid_id) {
    return std::nullopt;
  }
  for (const auto& row : m.rows) {
    if (row.button == id && row.action >= 0) {
      return row.action;
    }
  }
  return std::nullopt;
}

bool country_menu_contains(const PlayHud& hud, int x, int y) {
  const auto& m = hud.country_menu;
  if (!m.open) {
    return false;
  }
  const Widget* w = hud.ui.find(m.panel);
  return w && w->visible && w->bounds.contains(hud.ui.to_layout(x), hud.ui.to_layout(y));
}

void set_country_menu_result(PlayHud& hud, std::string_view text, bool good) {
  auto& m = hud.country_menu;
  (void)hud.ui.set_label_text(m.result, std::string(text));
  (void)hud.ui.set_label_style(m.result, good ? TextStyle::Good : TextStyle::Bad);
}

}  // namespace gsg::ui
