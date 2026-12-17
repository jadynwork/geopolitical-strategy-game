#include "gsg/ui/play_hud.hpp"

#include "gsg/text/raster.hpp"

#include <algorithm>
#include <initializer_list>
#include <iterator>

namespace gsg::ui {
namespace {

constexpr int k_margin = 12;
constexpr int k_pad = 8;
constexpr int k_col_w = 340;
constexpr int k_top_h = 40;
constexpr int k_btn_h = 24;
/// Gap between cards in a column, and between a card's heading band and rows.
constexpr int k_card_gap = 6;
constexpr int k_body_gap = 6;
/// Body row pitch for the inspector and info cards.
constexpr int k_line = 17;
/// Overview row pitch (two aligned columns of stats).
constexpr int k_ov_line = 16;
constexpr int k_row_h = 26;
constexpr int k_step_w = 36;
constexpr int k_step_h = 24;
constexpr int k_swatch_w = 16;
constexpr int k_swatch_h = 10;
constexpr int k_badge_swatch_w = 12;
constexpr int k_tab_h = 28;
constexpr int k_tab_pad = 14;
constexpr int k_tab_gap = 6;
constexpr int k_action_h = 18;
constexpr int k_action_pitch = 22;
constexpr int k_action_gap = 6;
constexpr int k_action_top = 38;  ///< Diplomacy actions, below target and status
constexpr int k_z_panel = 20;
constexpr int k_z_label = 21;
constexpr int k_z_button = 22;

/// Heading band: title, then a rule. Sized from the active face so the rule
/// never crosses the title.
[[nodiscard]] int heading_band() noexcept {
  return k_pad + gsg::text::cell_height() + 6;
}

[[nodiscard]] bool content_hidden_by_data(const PlayHud& hud, WidgetId id) {
  return std::find(hud.content_hidden.begin(), hud.content_hidden.end(), id) !=
         hud.content_hidden.end();
}

[[nodiscard]] bool content_ok(const PlayHud& hud, WidgetId id) {
  return !content_hidden_by_data(hud, id);
}

[[nodiscard]] const std::pair<WidgetId, PlayTab>* page_entry(const PlayHud& hud,
                                                             WidgetId id) {
  for (const auto& entry : hud.page_members) {
    if (entry.first == id) {
      return &entry;
    }
  }
  return nullptr;
}

void apply_visibility(PlayHud& hud) {
  for (const auto& [id, page] : hud.page_members) {
    const bool on = hud.tab == page && content_ok(hud, id);
    (void)hud.ui.set_visible(id, on);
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
  return w ? gsg::text::measure(w->text).width : 0;
}

// Each card returns the y below itself, plus the gap to the next card.

int place_inspector(PlayHud& hud, int x, int y, int w) {
  const int band = heading_band();
  const WidgetId lines[] = {hud.insp_name, hud.insp_iso, hud.insp_region,
                            hud.insp_coords};
  const int h = band + k_body_gap + 3 * k_line + gsg::text::cell_height() +
                k_pad;
  place_panel(hud.ui, hud.inspector_panel, {x, y, w, h}, band);
  (void)hud.ui.set_bounds(hud.insp_title, {x + k_pad, y + k_pad, 0, 0});
  const int body = y + band + k_body_gap;
  for (std::size_t i = 0; i < std::size(lines); ++i) {
    (void)hud.ui.set_bounds(lines[i],
                            {x + k_pad, body + static_cast<int>(i) * k_line, 0,
                             0});
  }
  return y + h + k_card_gap;
}

int place_overview(PlayHud& hud, int x, int y, int w) {
  const int band = heading_band();
  const int cell = gsg::text::cell_height();
  const int adv = gsg::text::cell_advance();
  // The banner for a country that is not the player's sits above the card.
  int extra = 0;
  if (hud.overview_banner_on) {
    const int banner_h = cell + 2 * k_pad;
    place_panel(hud.ui, hud.overview_banner, {x, y, w, banner_h}, 0);
    (void)hud.ui.set_bounds(hud.overview_banner_label,
                            {x + k_pad, y + k_pad, 0, 0});
    (void)hud.ui.set_bounds(hud.back_to_player_btn,
                            {x + k_pad, y + banner_h + k_pad, w - 2 * k_pad,
                             k_btn_h});
    extra = banner_h + k_pad + k_btn_h + k_pad;
  }
  y += extra;

  // Stat pairs, one resources row, plus government and leader when shown.
  int rows = 7;
  if (content_ok(hud, hud.overview_gov_label)) {
    ++rows;
  }
  if (content_ok(hud, hud.overview_leader_label)) {
    ++rows;
  }
  const int h = band + k_body_gap + (rows - 1) * k_ov_line + cell + k_pad;
  place_panel(hud.ui, hud.overview_panel, {x, y, w, h}, band);

  const int swatch_y = y + k_pad + (cell - k_swatch_h) / 2;
  (void)hud.ui.set_bounds(hud.overview_swatch,
                          {x + k_pad, swatch_y, k_swatch_w, k_swatch_h});
  (void)hud.ui.set_bounds(hud.overview_name,
                          {x + k_pad + k_swatch_w + 6, y + k_pad, 0, 0});

  const int label_x = x + k_pad;
  const int half = w / 2;
  const int value_x = label_x + std::min(11 * adv, half - k_pad - 6 * adv);
  const int label_r = x + half;
  const int value_r = label_r + std::min(12 * adv, w - half - k_pad - 6 * adv);
  int oy = y + band + k_body_gap;
  auto place_full = [&](WidgetId label, WidgetId value) {
    if (!content_ok(hud, label)) {
      return;
    }
    (void)hud.ui.set_bounds(label, {label_x, oy, 0, 0});
    (void)hud.ui.set_bounds(value, {value_x, oy, 0, 0});
    oy += k_ov_line;
  };
  place_full(hud.overview_gov_label, hud.overview_gov_value);
  place_full(hud.overview_leader_label, hud.overview_leader_value);
  struct StatPair {
    WidgetId label;
    WidgetId value;
    WidgetId label_r;
    WidgetId value_r;
  };
  const StatPair stats[] = {
      {hud.overview_pop_label, hud.overview_pop_value, hud.overview_gdp_label,
       hud.overview_gdp_value},
      {hud.overview_per_label, hud.overview_per_value,
       hud.overview_treasury_label, hud.overview_treasury_value},
      {hud.overview_approval_label, hud.overview_approval_value,
       hud.overview_stability_label, hud.overview_stability_value},
      {hud.overview_debt_label, hud.overview_debt_value,
       hud.overview_army_label, hud.overview_army_value},
      {hud.overview_unrest_label, hud.overview_unrest_value,
       hud.overview_upkeep_label, hud.overview_upkeep_value},
  };
  for (const StatPair& row : stats) {
    (void)hud.ui.set_bounds(row.label, {label_x, oy, 0, 0});
    (void)hud.ui.set_bounds(row.value, {value_x, oy, 0, 0});
    (void)hud.ui.set_bounds(row.label_r, {label_r, oy, 0, 0});
    (void)hud.ui.set_bounds(row.value_r, {value_r, oy, 0, 0});
    oy += k_ov_line;
  }
  (void)hud.ui.set_bounds(hud.overview_resources_label, {label_x, oy, 0, 0});
  (void)hud.ui.set_bounds(hud.overview_resources_value, {value_x, oy, 0, 0});
  return y + h + k_card_gap;
}

int place_policy(PlayHud& hud, int x, int y, int w) {
  const int band = heading_band();
  const int cell = gsg::text::cell_height();
  const int adv = gsg::text::cell_advance();
  constexpr int k_rows = 9;
  const int h = band + k_body_gap + k_rows * k_row_h + k_pad;
  place_panel(hud.ui, hud.policy_panel, {x, y, w, h}, band);
  (void)hud.ui.set_bounds(hud.policy_title, {x + k_pad, y + k_pad, 0, 0});
  // Treasury sits at the right of the heading, so the title keeps its room.
  const int treasury_w = text_width(hud.ui, hud.policy_treasury);
  (void)hud.ui.set_bounds(hud.policy_treasury,
                          {x + w - k_pad - treasury_w, y + k_pad, 0, 0});

  const int body = y + band + k_body_gap;
  const int text_dy = (k_row_h - cell) / 2;
  const int step_dy = (k_row_h - k_step_h) / 2;
  const int plus_x = x + w - k_pad - k_step_w;
  const int minus_x = plus_x - k_pad - k_step_w;
  for (int i = 0; i < k_rows; ++i) {
    const int ry = body + i * k_row_h;
    auto& row = hud.rows[static_cast<std::size_t>(i)];
    const int value_w = text_width(hud.ui, row.value);
    // Name on the left, level in the middle, steppers on the right.
    int value_x = x + (w - value_w) / 2;
    const int value_min = x + k_pad + 11 * adv + k_pad;
    const int value_max = minus_x - 8 - value_w;
    value_x = std::clamp(value_x, value_min, std::max(value_min, value_max));
    (void)hud.ui.set_bounds(row.name, {x + k_pad, ry + text_dy, 0, 0});
    (void)hud.ui.set_bounds(row.value, {value_x, ry + text_dy, 0, 0});
    (void)hud.ui.set_bounds(row.minus,
                            {minus_x, ry + step_dy, k_step_w, k_step_h});
    (void)hud.ui.set_bounds(row.plus, {plus_x, ry + step_dy, k_step_w, k_step_h});
  }
  return y + h + k_card_gap;
}

int place_diplo(PlayHud& hud, int x, int y, int w) {
  const int band = heading_band();
  const WidgetId actions[] = {hud.war_btn,      hud.peace_btn,  hud.alliance_btn,
                              hud.sanction_btn, hud.lift_btn,   hud.aid_btn};
  int shown = 0;
  for (const WidgetId id : actions) {
    if (content_ok(hud, id)) {
      ++shown;
    }
  }
  // Shown actions pair up in two columns: three actions take two rows.
  const int action_rows = (shown + 1) / 2;
  const int h = band + k_body_gap + k_action_top + action_rows * k_action_pitch +
                k_pad;
  place_panel(hud.ui, hud.diplo_panel, {x, y, w, h}, band);
  (void)hud.ui.set_bounds(hud.diplo_title, {x + k_pad, y + k_pad, 0, 0});
  const int body = y + band + k_body_gap;
  (void)hud.ui.set_bounds(hud.diplo_target, {x + k_pad, body, 0, 0});
  (void)hud.ui.set_bounds(hud.diplo_status, {x + k_pad, body + k_line, 0, 0});

  const int bx = x + k_pad;
  const int bw = w - k_pad * 2;
  const int half_w = (bw - k_action_gap) / 2;
  const int action_y = body + k_action_top;
  int slot = 0;
  for (const WidgetId id : actions) {
    if (!content_ok(hud, id)) {
      continue;
    }
    // A lone action (the last of an odd count) takes the full row.
    const bool lone = slot == shown - 1 && shown % 2 == 1;
    const int col = slot % 2;
    const int row = slot / 2;
    const int bx_slot = lone ? bx : bx + col * (half_w + k_action_gap);
    const int bw_slot = lone ? bw : half_w;
    (void)hud.ui.set_bounds(
        id, {bx_slot, action_y + row * k_action_pitch, bw_slot, k_action_h});
    ++slot;
  }
  return y + h + k_card_gap;
}

int place_info_card(PlayHud& hud, const PlayInfoCard& card, int x, int y,
                    int w) {
  const int band = heading_band();
  const int cell = gsg::text::cell_height();
  const int n = static_cast<int>(card.rows.size());
  const int h = band + k_body_gap + (n > 0 ? (n - 1) * k_line + cell : 0) +
                k_pad;
  place_panel(hud.ui, card.panel, {x, y, w, h}, band);
  (void)hud.ui.set_bounds(card.title, {x + k_pad, y + k_pad, 0, 0});
  const int body = y + band + k_body_gap;
  const int value_x = x + w / 2;
  for (int i = 0; i < n; ++i) {
    const int ry = body + i * k_line;
    const auto& [label, value] = card.rows[static_cast<std::size_t>(i)];
    (void)hud.ui.set_bounds(label, {x + k_pad, ry, 0, 0});
    (void)hud.ui.set_bounds(value, {value_x, ry, 0, 0});
  }
  return y + h + k_card_gap;
}

}  // namespace

void layout_play_hud(PlayHud& hud, int width, int height) {
  const int cell = gsg::text::cell_height();
  const int adv = gsg::text::cell_advance();
  const int bar_w = std::max(200, width - k_margin * 2);
  const int bar_x = k_margin;
  const int bar_y = k_margin;
  (void)hud.ui.set_bounds(hud.top_panel, {bar_x, bar_y, bar_w, k_top_h});

  const int text_y = bar_y + (k_top_h - cell) / 2;
  const int btn_y = bar_y + (k_top_h - k_btn_h) / 2;

  // Fixed slots, not the current string, so a longer pause word cannot
  // grow into the next control.
  int x = bar_x + k_pad;
  (void)hud.ui.set_bounds(hud.date_label, {x, text_y, 0, 0});
  x += 10 * adv + 20;  // YYYY-MM-DD, then a clear gap
  (void)hud.ui.set_bounds(hud.state_label, {x, text_y, 0, 0});
  x += 6 * adv + 18;  // PAUSED

  const int pause_w = 76;
  (void)hud.ui.set_bounds(hud.pause_btn, {x, btn_y, pause_w, k_btn_h});
  x += pause_w + k_pad;

  const int speed_w = 72;
  const int speed_gap = k_pad;
  (void)hud.ui.set_bounds(hud.speed_day_btn, {x, btn_y, speed_w, k_btn_h});
  x += speed_w + speed_gap;
  (void)hud.ui.set_bounds(hud.speed_week_btn, {x, btn_y, speed_w, k_btn_h});
  x += speed_w + speed_gap;
  (void)hud.ui.set_bounds(hud.speed_month_btn, {x, btn_y, speed_w, k_btn_h});
  x += speed_w;

  // Right side: Menu and Save at the edge, the player badge left of them.
  const int menu_w = 72;
  const int save_w = 72;
  const int right = bar_x + bar_w - k_pad;
  const int menu_x = right - menu_w;
  const int save_x = menu_x - k_pad - save_w;
  (void)hud.ui.set_bounds(hud.menu_btn, {menu_x, btn_y, menu_w, k_btn_h});
  (void)hud.ui.set_bounds(hud.save_btn, {save_x, btn_y, save_w, k_btn_h});

  // The player badge always has room; regions and frame time give way to it.
  const int badge_w = k_badge_swatch_w + 6 + text_width(hud.ui, hud.player_label);
  const int badge_x = save_x - 16 - badge_w;
  (void)hud.ui.set_bounds(hud.player_swatch,
                          {badge_x, text_y + (cell - 10) / 2, k_badge_swatch_w,
                           10});
  (void)hud.ui.set_bounds(hud.player_label,
                          {badge_x + k_badge_swatch_w + 6, text_y, 0, 0});

  // Regions and frame time share one baseline. They never stack.
  const int mid_left = x + 20;
  const int mid_right = badge_x - 16;
  int regions_w = text_width(hud.ui, hud.adm1_label);
  int frame_w = text_width(hud.ui, hud.frame_label);
  const bool both = regions_w > 0 && frame_w > 0 &&
                    mid_left + regions_w + 20 + frame_w <= mid_right;
  if (both) {
    (void)hud.ui.set_bounds(hud.adm1_label, {mid_left, text_y, 0, 0});
    (void)hud.ui.set_bounds(hud.frame_label,
                            {mid_left + regions_w + 20, text_y, 0, 0});
    (void)hud.ui.set_visible(hud.adm1_label, true);
    (void)hud.ui.set_visible(hud.frame_label, true);
  } else if (regions_w > 0 && mid_left + regions_w <= mid_right) {
    (void)hud.ui.set_bounds(hud.adm1_label, {mid_left, text_y, 0, 0});
    (void)hud.ui.set_visible(hud.adm1_label, true);
    (void)hud.ui.set_visible(hud.frame_label, false);
  } else {
    (void)hud.ui.set_visible(hud.adm1_label, false);
    (void)hud.ui.set_visible(hud.frame_label, false);
  }

  // Tab bar: one button per page, sized to its label.
  const int tab_y = bar_y + k_top_h + k_body_gap;
  int tx = bar_x;
  for (const WidgetId id : hud.tab_buttons) {
    const int tw = text_width(hud.ui, id) + 2 * k_tab_pad;
    (void)hud.ui.set_bounds(id, {tx, tab_y, tw, k_tab_h});
    tx += tw + k_tab_gap;
  }

  // Left column holds only the current page's cards.
  const int col_x = k_margin;
  const int col_w =
      std::min(k_col_w, std::max(220, width - k_margin * 2 - 160));
  const int top_y = tab_y + k_tab_h + 10;
  switch (hud.tab) {
    case PlayTab::Globe: {
      int y = place_inspector(hud, col_x, top_y, col_w);
      (void)place_overview(hud, col_x, y, col_w);
      break;
    }
    case PlayTab::Policy:
      (void)place_policy(hud, col_x, top_y, col_w);
      break;
    case PlayTab::Military:
      (void)place_info_card(hud, hud.military, col_x, top_y, col_w);
      break;
    case PlayTab::Diplomacy:
      (void)place_diplo(hud, col_x, top_y, col_w);
      break;
    case PlayTab::Trade:
      (void)place_info_card(hud, hud.trade, col_x, top_y, col_w);
      break;
  }
  (void)height;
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

void set_content_visible(PlayHud& hud, WidgetId id, bool visible) {
  auto& hidden = hud.content_hidden;
  const auto it = std::find(hidden.begin(), hidden.end(), id);
  if (visible && it != hidden.end()) {
    hidden.erase(it);
  } else if (!visible && it == hidden.end()) {
    hidden.push_back(id);
  }
  if (page_entry(hud, id)) {
    apply_visibility(hud);
  } else {
    (void)hud.ui.set_visible(id, visible);
  }
}

void set_player_badge(PlayHud& hud, std::string_view text, std::uint8_t r,
                      std::uint8_t g, std::uint8_t b) {
  (void)hud.ui.set_label_text(hud.player_label, std::string(text));
  (void)hud.ui.set_fill(hud.player_swatch, r, g, b, 255);
}

void set_overview_banner(PlayHud& hud, bool on, std::string_view banner_text,
                         std::string_view button_text) {
  hud.overview_banner_on = on;
  (void)hud.ui.set_label_text(hud.overview_banner_label,
                              std::string(banner_text));
  if (Widget* button = hud.ui.find(hud.back_to_player_btn)) {
    button->text = std::string(button_text);
  }
  set_content_visible(hud, hud.overview_banner, on);
  set_content_visible(hud, hud.overview_banner_label, on);
  set_content_visible(hud, hud.back_to_player_btn, on);
}

PlayHud build_play_hud(int width, int height) {
  PlayHud hud;
  auto& ui = hud.ui;

  hud.top_panel = ui.add_panel({0, 0, 10, 10}, k_z_panel);
  hud.date_label = ui.add_label(0, 0, "0000-00-00", k_z_label);
  hud.state_label =
      ui.add_label(0, 0, "PAUSED", k_z_label, TextStyle::Heading);
  hud.pause_btn = ui.add_button({0, 0, 10, 10}, "Pause", k_z_button);
  hud.speed_day_btn = ui.add_button({0, 0, 10, 10}, "1d/s", k_z_button);
  hud.speed_week_btn = ui.add_button({0, 0, 10, 10}, "7d/s", k_z_button);
  hud.speed_month_btn = ui.add_button({0, 0, 10, 10}, "30d/s", k_z_button);
  hud.adm1_label =
      ui.add_label(0, 0, "Regions OFF (R)", k_z_label, TextStyle::Muted);
  hud.frame_label =
      ui.add_label(0, 0, "frame -- ms", k_z_label, TextStyle::Muted);
  hud.save_btn = ui.add_button({0, 0, 10, 10}, "Save", k_z_button);
  hud.menu_btn = ui.add_button({0, 0, 10, 10}, "Menu", k_z_button);

  hud.player_swatch = ui.add_panel({0, 0, k_badge_swatch_w, 10}, k_z_label);
  (void)ui.set_fill(hud.player_swatch, 72, 80, 90, 255);
  hud.player_label =
      ui.add_label(0, 0, "Player  unavailable", k_z_label, TextStyle::Heading);

  static constexpr const char* k_tab_names[] = {
      "Globe", "Policy & Taxes", "Military & Defense", "Diplomacy", "Trade",
  };
  for (std::size_t i = 0; i < k_play_tab_count; ++i) {
    hud.tab_buttons[i] = ui.add_button({0, 0, 10, 10}, k_tab_names[i], k_z_button);
  }

  hud.inspector_panel = ui.add_panel({0, 0, 10, 10}, k_z_panel);
  hud.insp_title = ui.add_label(0, 0, "Geospatial inspector", k_z_label,
                                TextStyle::Heading);
  hud.insp_name = ui.add_label(0, 0, "Name  unavailable", k_z_label);
  hud.insp_iso = ui.add_label(0, 0, "ISO  unavailable", k_z_label);
  hud.insp_region = ui.add_label(0, 0, "Region  unavailable", k_z_label);
  hud.insp_coords = ui.add_label(0, 0, "Coords  unavailable", k_z_label);

  hud.overview_panel = ui.add_panel({0, 0, 10, 10}, k_z_panel);
  hud.overview_swatch = ui.add_panel({0, 0, k_swatch_w, k_swatch_h}, k_z_label);
  (void)ui.set_fill(hud.overview_swatch, 72, 80, 90, 255);
  hud.overview_name =
      ui.add_label(0, 0, "unavailable", k_z_label, TextStyle::Heading);
  hud.overview_gov_label = ui.add_label(0, 0, "Government", k_z_label);
  hud.overview_gov_value = ui.add_label(0, 0, "unavailable", k_z_label);
  hud.overview_leader_label = ui.add_label(0, 0, "Leader", k_z_label);
  hud.overview_leader_value = ui.add_label(0, 0, "unavailable", k_z_label);
  hud.overview_pop_label = ui.add_label(0, 0, "Population", k_z_label);
  hud.overview_pop_value = ui.add_label(0, 0, "unavailable", k_z_label);
  hud.overview_gdp_label = ui.add_label(0, 0, "GDP", k_z_label);
  hud.overview_gdp_value = ui.add_label(0, 0, "unavailable", k_z_label);
  hud.overview_per_label = ui.add_label(0, 0, "GDP / person", k_z_label);
  hud.overview_per_value = ui.add_label(0, 0, "unavailable", k_z_label);
  hud.overview_treasury_label = ui.add_label(0, 0, "Treasury", k_z_label);
  hud.overview_treasury_value = ui.add_label(0, 0, "unavailable", k_z_label);
  hud.overview_approval_label = ui.add_label(0, 0, "Approval", k_z_label);
  hud.overview_approval_value = ui.add_label(0, 0, "unavailable", k_z_label);
  hud.overview_stability_label = ui.add_label(0, 0, "Stability", k_z_label);
  hud.overview_stability_value = ui.add_label(0, 0, "unavailable", k_z_label);
  hud.overview_debt_label = ui.add_label(0, 0, "Debt", k_z_label);
  hud.overview_debt_value = ui.add_label(0, 0, "unavailable", k_z_label);
  hud.overview_army_label = ui.add_label(0, 0, "Army", k_z_label);
  hud.overview_army_value = ui.add_label(0, 0, "unavailable", k_z_label);
  hud.overview_upkeep_label = ui.add_label(0, 0, "Upkeep", k_z_label);
  hud.overview_upkeep_value = ui.add_label(0, 0, "unavailable", k_z_label);
  hud.overview_unrest_label = ui.add_label(0, 0, "Unrest", k_z_label);
  hud.overview_unrest_value = ui.add_label(0, 0, "unavailable", k_z_label);
  hud.overview_resources_label = ui.add_label(0, 0, "Resources", k_z_label);
  hud.overview_resources_value = ui.add_label(0, 0, "unavailable", k_z_label);
  hud.overview_banner = ui.add_panel({0, 0, 10, 10}, k_z_panel);
  (void)ui.set_fill(hud.overview_banner, 200, 110, 30, 255);
  hud.overview_banner_label =
      ui.add_label(0, 0, "", k_z_label, TextStyle::Heading);
  hud.back_to_player_btn = ui.add_button({0, 0, 10, 10}, "Back", k_z_button);

  hud.policy_panel = ui.add_panel({0, 0, 10, 10}, k_z_panel);
  hud.policy_title =
      ui.add_label(0, 0, "National policy", k_z_label, TextStyle::Heading);
  hud.policy_treasury = ui.add_label(0, 0, "Treasury  unavailable", k_z_label);
  static constexpr const char* k_names[] = {
      "Agriculture", "Energy",    "Materials", "Research", "Military",
      "Tax rate",    "Stability", "Education", "Healthcare",
  };
  for (std::size_t i = 0; i < hud.rows.size(); ++i) {
    auto& row = hud.rows[i];
    row.name = ui.add_label(0, 0, k_names[i], k_z_label);
    row.value = ui.add_label(0, 0, "0.00", k_z_label);
    row.minus = ui.add_button({0, 0, 10, 10}, "-", k_z_button);
    row.plus = ui.add_button({0, 0, 10, 10}, "+", k_z_button);
  }

  hud.diplo_panel = ui.add_panel({0, 0, 10, 10}, k_z_panel);
  hud.diplo_title = ui.add_label(0, 0, "Diplomatic actions", k_z_label,
                                 TextStyle::Heading);
  hud.diplo_target = ui.add_label(0, 0, "Target  unavailable", k_z_label);
  hud.diplo_status = ui.add_label(0, 0, "Sanctions off   War off", k_z_label,
                                  TextStyle::Muted);
  hud.sanction_btn = ui.add_button({0, 0, 10, 10}, "Impose sanctions", k_z_button);
  hud.lift_btn = ui.add_button({0, 0, 10, 10}, "Lift sanctions", k_z_button);
  hud.aid_btn = ui.add_button({0, 0, 10, 10}, "Send aid", k_z_button);
  hud.war_btn = ui.add_button({0, 0, 10, 10}, "Declare war", k_z_button);
  hud.peace_btn = ui.add_button({0, 0, 10, 10}, "Offer peace", k_z_button);
  hud.alliance_btn = ui.add_button({0, 0, 10, 10}, "Propose alliance", k_z_button);

  auto build_card = [&](PlayInfoCard& card, const char* title,
                        std::initializer_list<const char*> labels) {
    card.panel = ui.add_panel({0, 0, 10, 10}, k_z_panel);
    card.title = ui.add_label(0, 0, title, k_z_label, TextStyle::Heading);
    for (const char* label : labels) {
      card.rows.emplace_back(ui.add_label(0, 0, label, k_z_label),
                             ui.add_label(0, 0, "unavailable", k_z_label));
    }
  };
  build_card(hud.military, "Military & defense",
             {"Army strength", "Readiness", "Military budget", "Deterrence",
              "Units tied down"});
  build_card(hud.trade, "Trade & flows",
             {"Trade balance / day", "Food exp / imp", "Energy exp / imp",
              "Materials exp / imp", "Goods exp / imp"});

  // Page membership. Anything not listed (top bar, tab bar, badge) is always
  // on screen.
  auto add_members = [&](PlayTab page, std::initializer_list<WidgetId> ids) {
    for (const WidgetId id : ids) {
      hud.page_members.emplace_back(id, page);
    }
  };
  add_members(PlayTab::Globe,
              {hud.overview_banner, hud.overview_banner_label,
               hud.back_to_player_btn, hud.inspector_panel, hud.insp_title,
               hud.insp_name, hud.insp_iso,
               hud.insp_region, hud.insp_coords, hud.overview_panel,
               hud.overview_swatch, hud.overview_name, hud.overview_gov_label,
               hud.overview_gov_value, hud.overview_leader_label,
               hud.overview_leader_value, hud.overview_pop_label,
               hud.overview_pop_value, hud.overview_gdp_label,
               hud.overview_gdp_value, hud.overview_per_label,
               hud.overview_per_value, hud.overview_treasury_label,
               hud.overview_treasury_value, hud.overview_approval_label,
               hud.overview_approval_value, hud.overview_stability_label,
               hud.overview_stability_value, hud.overview_debt_label,
               hud.overview_debt_value, hud.overview_army_label,
               hud.overview_army_value, hud.overview_upkeep_label,
               hud.overview_upkeep_value, hud.overview_unrest_label,
               hud.overview_unrest_value, hud.overview_resources_label,
               hud.overview_resources_value});
  add_members(PlayTab::Policy, {hud.policy_panel, hud.policy_title,
                                hud.policy_treasury});
  for (const auto& row : hud.rows) {
    add_members(PlayTab::Policy, {row.name, row.value, row.minus, row.plus});
  }
  add_members(PlayTab::Military, {hud.military.panel, hud.military.title});
  for (const auto& [label, value] : hud.military.rows) {
    add_members(PlayTab::Military, {label, value});
  }
  add_members(PlayTab::Diplomacy,
              {hud.diplo_panel, hud.diplo_title, hud.diplo_target,
               hud.diplo_status, hud.sanction_btn, hud.lift_btn, hud.aid_btn,
               hud.war_btn, hud.peace_btn, hud.alliance_btn});
  add_members(PlayTab::Trade, {hud.trade.panel, hud.trade.title});
  for (const auto& [label, value] : hud.trade.rows) {
    add_members(PlayTab::Trade, {label, value});
  }

  // Hidden until the data behind them says otherwise.
  hud.content_hidden = {hud.overview_banner, hud.overview_banner_label,
                        hud.back_to_player_btn, hud.overview_gov_label,
                        hud.overview_gov_value,
                        hud.overview_leader_label, hud.overview_leader_value,
                        hud.lift_btn, hud.peace_btn};

  if (auto* day = ui.find(hud.speed_day_btn)) {
    day->selected = true;
  }

  set_play_tab(hud, PlayTab::Globe);
  layout_play_hud(hud, width, height);
  return hud;
}

}  // namespace gsg::ui
