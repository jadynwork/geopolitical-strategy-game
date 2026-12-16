#include "gsg/ui/play_hud.hpp"

#include "gsg/text/font.hpp"

#include <algorithm>

namespace gsg::ui {
namespace {

constexpr int k_margin = 12;
constexpr int k_pad = 8;
constexpr int k_col_w = 340;
constexpr int k_top_h = 40;
constexpr int k_btn_h = 24;
/// Body pitch. The heading sits in the band above `k_divider` (same 5×7 face).
constexpr int k_line = 18;
constexpr int k_divider = 16;
constexpr int k_row_h = 29;
constexpr int k_step_w = 36;
constexpr int k_step_h = 24;
constexpr int k_z_panel = 20;
constexpr int k_z_label = 21;
constexpr int k_z_button = 22;

void show(PlayHud& hud, WidgetId id, bool visible) {
  if (id != k_invalid_id) {
    (void)hud.ui.set_visible(id, visible);
  }
}

}  // namespace

void layout_play_hud(PlayHud& hud, int width, int height) {
  const int bar_w = std::max(200, width - k_margin * 2);
  const int bar_x = k_margin;
  const int bar_y = k_margin;
  (void)hud.ui.set_bounds(hud.top_panel, {bar_x, bar_y, bar_w, k_top_h});

  const int text_y = bar_y + (k_top_h - gsg::text::k_glyph_height) / 2;
  const int btn_y = bar_y + (k_top_h - k_btn_h) / 2;
  const int advance = gsg::text::k_glyph_advance;

  // Fixed slots, not the current string, so a longer pause word cannot
  // grow into the next control.
  int x = bar_x + k_pad;
  (void)hud.ui.set_bounds(hud.date_label, {x, text_y, 0, 0});
  x += 10 * advance + 20;  // YYYY-MM-DD, then a clear gap
  (void)hud.ui.set_bounds(hud.state_label, {x, text_y, 0, 0});
  x += 6 * advance + 18;  // PAUSED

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

  const int policy_w = 88;
  const int menu_w = 72;
  const int save_w = 72;
  const int right = bar_x + bar_w - k_pad;
  const int policy_x = right - policy_w;
  const int menu_x = policy_x - k_pad - menu_w;
  const int save_x = menu_x - k_pad - save_w;
  (void)hud.ui.set_bounds(hud.policy_toggle_btn,
                          {policy_x, btn_y, policy_w, k_btn_h});
  (void)hud.ui.set_bounds(hud.menu_btn, {menu_x, btn_y, menu_w, k_btn_h});
  (void)hud.ui.set_bounds(hud.save_btn, {save_x, btn_y, save_w, k_btn_h});

  // Regions and frame time share one baseline. They never stack.
  const int mid_left = x + 20;
  const int mid_right = save_x - 16;
  int regions_w = 0;
  int frame_w = 0;
  if (const auto* region = hud.ui.find(hud.adm1_label)) {
    regions_w = region->bounds.width;
  }
  if (const auto* frame = hud.ui.find(hud.frame_label)) {
    frame_w = frame->bounds.width;
  }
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

  const int col_x = k_margin;
  // Keep the column from growing across the window.
  const int col_w =
      std::min(k_col_w, std::max(220, width - k_margin * 2 - 160));
  int y = bar_y + k_top_h + 4;

  constexpr int k_insp_lines = 11;
  // 8px pad above and below: 8 + 10*18 + 7 + 8.
  const int insp_h =
      k_pad * 2 + (k_insp_lines - 1) * k_line + gsg::text::k_glyph_height;
  (void)hud.ui.set_bounds(hud.inspector_panel, {col_x, y, col_w, insp_h});
  WidgetId insp_lines[] = {
      hud.insp_title,   hud.insp_name,   hud.insp_iso,     hud.insp_region,
      hud.insp_coords,  hud.insp_treasury, hud.insp_gdp,   hud.insp_debt,
      hud.insp_unrest,  hud.insp_army,   hud.insp_pop};
  for (int i = 0; i < k_insp_lines; ++i) {
    (void)hud.ui.set_bounds(insp_lines[i],
                            {col_x + k_pad, y + k_pad + i * k_line, 0, 0});
  }
  y += insp_h + 4;

  constexpr int k_rows = 9;
  constexpr int k_header = 22;
  // Last stepper ends at header + 8*row + step inset + step height.
  // An 8px footer matches the inset used on the other edges.
  const int step_dy_for_h = (k_row_h - k_step_h) / 2;
  const int policy_h =
      k_header + (k_rows - 1) * k_row_h + step_dy_for_h + k_step_h + k_pad;
  (void)hud.ui.set_bounds(hud.policy_panel, {col_x, y, col_w, policy_h});
  (void)hud.ui.set_bounds(hud.policy_title, {col_x + k_pad, y + k_pad, 0, 0});
  (void)hud.ui.set_bounds(hud.policy_treasury, {col_x + 188, y + k_pad, 0, 0});
  const int text_dy = (k_row_h - gsg::text::k_glyph_height) / 2;
  const int step_dy = (k_row_h - k_step_h) / 2;
  const int plus_x = col_x + col_w - k_pad - k_step_w;
  const int minus_x = plus_x - k_pad - k_step_w;
  for (int i = 0; i < k_rows; ++i) {
    const int ry = y + k_header + i * k_row_h;
    auto& row = hud.rows[static_cast<std::size_t>(i)];
    int value_w = 0;
    if (const auto* value = hud.ui.find(row.value)) {
      value_w = value->bounds.width;
    }
    // Name on the left, level in the middle, steppers on the right.
    int value_x = col_x + (col_w - value_w) / 2;
    const int value_min = col_x + k_pad + 11 * gsg::text::k_glyph_advance + k_pad;
    const int value_max = minus_x - 8 - value_w;
    if (value_x < value_min) {
      value_x = value_min;
    }
    if (value_x > value_max) {
      value_x = value_max;
    }
    (void)hud.ui.set_bounds(row.name, {col_x + k_pad, ry + text_dy, 0, 0});
    (void)hud.ui.set_bounds(row.value, {value_x, ry + text_dy, 0, 0});
    (void)hud.ui.set_bounds(row.minus,
                            {minus_x, ry + step_dy, k_step_w, k_step_h});
    (void)hud.ui.set_bounds(row.plus,
                            {plus_x, ry + step_dy, k_step_w, k_step_h});
  }
  y += policy_h + 4;

  // One full-width row per action that is currently shown. Hidden actions
  // take no space, so "Offer peace" does not sit beside "Declare war".
  const WidgetId actions[] = {
      hud.war_btn,      hud.peace_btn, hud.alliance_btn,
      hud.sanction_btn, hud.lift_btn,  hud.aid_btn,
  };
  int shown = 0;
  for (const WidgetId id : actions) {
    if (const auto* widget = hud.ui.find(id); widget && widget->visible) {
      ++shown;
    }
  }
  constexpr int k_action_h = 18;
  constexpr int k_action_pitch = 22;
  const int diplo_h = 48 + (shown > 0 ? shown * k_action_pitch : 0) + k_pad;
  if (y + diplo_h > height - k_margin) {
    y = std::max(bar_y + k_top_h + 8, height - k_margin - diplo_h);
  }
  (void)hud.ui.set_bounds(hud.diplo_panel, {col_x, y, col_w, diplo_h});
  (void)hud.ui.set_bounds(hud.diplo_title, {col_x + k_pad, y + k_pad, 0, 0});
  (void)hud.ui.set_bounds(hud.diplo_target, {col_x + k_pad, y + 22, 0, 0});
  (void)hud.ui.set_bounds(hud.diplo_status, {col_x + k_pad, y + 36, 0, 0});
  const int bx = col_x + k_pad;
  const int bw = col_w - k_pad * 2;
  int slot = 0;
  for (const WidgetId id : actions) {
    const auto* widget = hud.ui.find(id);
    if (!widget || !widget->visible) {
      (void)hud.ui.set_bounds(id, {bx, y + 48, 0, 0});
      continue;
    }
    (void)hud.ui.set_bounds(id, {bx, y + 48 + slot * k_action_pitch, bw,
                                 k_action_h});
    ++slot;
  }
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
  hud.policy_toggle_btn = ui.add_button({0, 0, 10, 10}, "Policy", k_z_button);

  hud.inspector_panel = ui.add_panel({0, 0, 10, 10}, k_z_panel, k_divider);
  hud.insp_title = ui.add_label(0, 0, "Geospatial inspector", k_z_label,
                                TextStyle::Heading);
  hud.insp_name = ui.add_label(0, 0, "Name  unavailable", k_z_label);
  hud.insp_iso = ui.add_label(0, 0, "ISO  unavailable", k_z_label);
  hud.insp_region = ui.add_label(0, 0, "Region  unavailable", k_z_label);
  hud.insp_coords = ui.add_label(0, 0, "Coords  unavailable", k_z_label);
  hud.insp_treasury = ui.add_label(0, 0, "Treasury  unavailable", k_z_label);
  hud.insp_gdp = ui.add_label(0, 0, "GDP  unavailable", k_z_label);
  hud.insp_debt = ui.add_label(0, 0, "Debt  unavailable", k_z_label);
  hud.insp_unrest = ui.add_label(0, 0, "Unrest  unavailable", k_z_label);
  hud.insp_army = ui.add_label(0, 0, "Army  unavailable", k_z_label);
  hud.insp_pop = ui.add_label(0, 0, "Population  unavailable", k_z_label);

  hud.policy_panel = ui.add_panel({0, 0, 10, 10}, k_z_panel, k_divider);
  hud.policy_title =
      ui.add_label(0, 0, "National policy", k_z_label, TextStyle::Heading);
  hud.policy_treasury = ui.add_label(0, 0, "Treasury  unavailable", k_z_label);
  static constexpr const char* k_names[] = {
      "Agriculture", "Energy",    "Materials", "Research", "Military",
      "Tax rate",    "Stability", "Education", "Healthcare",
  };
  for (int i = 0; i < 9; ++i) {
    auto& row = hud.rows[static_cast<std::size_t>(i)];
    row.name = ui.add_label(0, 0, k_names[i], k_z_label);
    row.value = ui.add_label(0, 0, "0.00", k_z_label);
    row.minus = ui.add_button({0, 0, 10, 10}, "-", k_z_button);
    row.plus = ui.add_button({0, 0, 10, 10}, "+", k_z_button);
  }

  hud.diplo_panel = ui.add_panel({0, 0, 10, 10}, k_z_panel, k_divider);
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
  // Peace and lift apply only while at war or while sanctions are on.
  show(hud, hud.peace_btn, false);
  show(hud, hud.lift_btn, false);

  hud.policy_widgets = {
      hud.policy_panel,  hud.policy_title, hud.policy_treasury,
      hud.diplo_panel,   hud.diplo_title,  hud.diplo_target,
      hud.diplo_status,  hud.sanction_btn, hud.lift_btn,
      hud.aid_btn,       hud.war_btn,      hud.peace_btn,
      hud.alliance_btn,
  };
  for (const auto& row : hud.rows) {
    hud.policy_widgets.push_back(row.name);
    hud.policy_widgets.push_back(row.value);
    hud.policy_widgets.push_back(row.minus);
    hud.policy_widgets.push_back(row.plus);
  }

  if (auto* day = ui.find(hud.speed_day_btn)) {
    day->selected = true;
  }

  layout_play_hud(hud, width, height);
  set_play_policy_open(hud, true);
  return hud;
}

void set_play_policy_open(PlayHud& hud, bool open) {
  hud.policy_open = open;
  if (auto* toggle = hud.ui.find(hud.policy_toggle_btn)) {
    toggle->selected = open;
  }
  const WidgetId actions[] = {
      hud.war_btn,      hud.peace_btn, hud.alliance_btn,
      hud.sanction_btn, hud.lift_btn,  hud.aid_btn,
  };
  for (const WidgetId id : hud.policy_widgets) {
    bool is_action = false;
    for (const WidgetId action : actions) {
      if (id == action) {
        is_action = true;
        break;
      }
    }
    // Closing hides every action. Opening leaves each action's own
    // visibility, which refresh_diplomacy sets from the current war
    // and sanction state.
    if (is_action) {
      if (!open) {
        show(hud, id, false);
      }
      continue;
    }
    show(hud, id, open);
  }
}

}  // namespace gsg::ui
