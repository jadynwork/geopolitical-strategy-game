#include "gsg/ui/play_hud.hpp"

#include "gsg/text/raster.hpp"

#include <algorithm>

namespace gsg::ui {
namespace {

constexpr int k_margin = 12;
constexpr int k_pad = 8;
constexpr int k_col_w = 340;
constexpr int k_top_h = 40;
constexpr int k_btn_h = 24;
/// Body pitch. The heading sits in the band above `k_divider` (same 5×7 face).
constexpr int k_line = 17;
constexpr int k_divider = 16;
constexpr int k_row_h = 26;
constexpr int k_step_w = 36;
constexpr int k_step_h = 24;
/// Country overview is one step tighter than the inspector so the column
/// still ends above the bottom margin at 720p. Sized for the 13px TrueType
/// line box (16px), so rows never touch.
constexpr int k_ov_line = 16;
constexpr int k_ov_divider = 18;
constexpr int k_swatch_w = 16;
constexpr int k_swatch_h = 10;
constexpr int k_z_panel = 20;
constexpr int k_z_label = 21;
constexpr int k_z_button = 22;

struct StatPair {
  WidgetId label = k_invalid_id;
  WidgetId value = k_invalid_id;
  WidgetId label_r = k_invalid_id;
  WidgetId value_r = k_invalid_id;
};

[[nodiscard]] bool shown(const PlayHud& hud, WidgetId id) {
  const auto* widget = hud.ui.find(id);
  return widget && widget->visible;
}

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

  const int text_y = bar_y + (k_top_h - gsg::text::cell_height()) / 2;
  const int btn_y = bar_y + (k_top_h - k_btn_h) / 2;
  const int advance = gsg::text::cell_advance();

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

  constexpr int k_insp_lines = 5;
  // 8px pad above and below: 8 + 4*18 + 7 + 8.
  const int insp_h =
      k_pad * 2 + (k_insp_lines - 1) * k_line + gsg::text::cell_height();
  (void)hud.ui.set_bounds(hud.inspector_panel, {col_x, y, col_w, insp_h});
  WidgetId insp_lines[] = {hud.insp_title, hud.insp_name, hud.insp_iso,
                           hud.insp_region, hud.insp_coords};
  for (int i = 0; i < k_insp_lines; ++i) {
    (void)hud.ui.set_bounds(insp_lines[i],
                            {col_x + k_pad, y + k_pad + i * k_line, 0, 0});
  }
  y += insp_h + 4;

  // Two aligned columns. Hidden government / leader rows take no height.
  int ov_rows = 1;
  if (shown(hud, hud.overview_gov_label)) {
    ++ov_rows;
  }
  if (shown(hud, hud.overview_leader_label)) {
    ++ov_rows;
  }
  constexpr int k_stat_rows = 6;
  ov_rows += k_stat_rows;
  const int ov_h =
      k_pad * 2 + (ov_rows - 1) * k_ov_line + gsg::text::cell_height();
  (void)hud.ui.set_bounds(hud.overview_panel, {col_x, y, col_w, ov_h});
  const int label_x = col_x + k_pad;
  const int half = col_w / 2;
  const int value_x = label_x + std::min(14 * gsg::text::cell_advance(),
                                          half - k_pad - 6 * gsg::text::cell_advance());
  const int label_r = col_x + half;
  const int value_r =
      label_r + std::min(12 * gsg::text::cell_advance(),
                         col_w - half - k_pad - 6 * gsg::text::cell_advance());
  int oy = y + k_pad;
  (void)hud.ui.set_bounds(hud.overview_swatch,
                          {label_x, oy - 1, k_swatch_w, k_swatch_h});
  (void)hud.ui.set_bounds(hud.overview_name,
                          {label_x + k_swatch_w + 6, oy, 0, 0});
  oy += k_ov_line;
  auto place_full = [&](WidgetId label, WidgetId value) {
    if (!shown(hud, label)) {
      return;
    }
    (void)hud.ui.set_bounds(label, {label_x, oy, 0, 0});
    (void)hud.ui.set_bounds(value, {value_x, oy, 0, 0});
    oy += k_ov_line;
  };
  place_full(hud.overview_gov_label, hud.overview_gov_value);
  place_full(hud.overview_leader_label, hud.overview_leader_value);
  const StatPair stats[] = {
      {hud.overview_pop_label, hud.overview_pop_value, hud.overview_gdp_label,
       hud.overview_gdp_value},
      {hud.overview_per_label, hud.overview_per_value,
       hud.overview_treasury_label, hud.overview_treasury_value},
      {hud.overview_approval_label, hud.overview_approval_value,
       hud.overview_stability_label, hud.overview_stability_value},
      {hud.overview_debt_label, hud.overview_debt_value, hud.overview_army_label,
       hud.overview_army_value},
      {hud.overview_unrest_label, hud.overview_unrest_value,
       hud.overview_upkeep_label, hud.overview_upkeep_value},
  };
  for (const StatPair& row : stats) {
    (void)hud.ui.set_bounds(row.label, {label_x, oy, 0, 0});
    (void)hud.ui.set_bounds(row.value, {value_x, oy, 0, 0});
    if (row.label_r != k_invalid_id) {
      (void)hud.ui.set_bounds(row.label_r, {label_r, oy, 0, 0});
      (void)hud.ui.set_bounds(row.value_r, {value_r, oy, 0, 0});
    }
    oy += k_ov_line;
  }
  (void)hud.ui.set_bounds(hud.overview_resources_label, {label_x, oy, 0, 0});
  (void)hud.ui.set_bounds(hud.overview_resources_value, {value_x, oy, 0, 0});
  y += ov_h + 4;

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
  const int text_dy = (k_row_h - gsg::text::cell_height()) / 2;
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
    const int value_min = col_x + k_pad + 11 * gsg::text::cell_advance() + k_pad;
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
  constexpr int k_action_gap = 6;
  // Title, target and status each get a 16px line box; buttons start below.
  constexpr int k_diplo_buttons_y = 64;
  // Shown actions pair up in two columns, so three actions take two rows.
  const int action_rows = (shown + 1) / 2;
  const int diplo_h =
      k_diplo_buttons_y + action_rows * k_action_pitch + k_pad;
  if (y + diplo_h > height - k_margin) {
    y = std::max(bar_y + k_top_h + 8, height - k_margin - diplo_h);
  }
  (void)hud.ui.set_bounds(hud.diplo_panel, {col_x, y, col_w, diplo_h});
  (void)hud.ui.set_bounds(hud.diplo_title, {col_x + k_pad, y + k_pad, 0, 0});
  (void)hud.ui.set_bounds(hud.diplo_target, {col_x + k_pad, y + 26, 0, 0});
  (void)hud.ui.set_bounds(hud.diplo_status, {col_x + k_pad, y + 42, 0, 0});
  const int bx = col_x + k_pad;
  const int bw = col_w - k_pad * 2;
  const int half_w = (bw - k_action_gap) / 2;
  int slot = 0;
  for (const WidgetId id : actions) {
    const auto* widget = hud.ui.find(id);
    if (!widget || !widget->visible) {
      (void)hud.ui.set_bounds(id, {bx, y + k_diplo_buttons_y, 0, 0});
      continue;
    }
    // A lone action (the last of an odd count) takes the full row.
    const bool lone = slot == shown - 1 && shown % 2 == 1;
    const int col = slot % 2;
    const int row = slot / 2;
    const int x = lone ? bx : bx + col * (half_w + k_action_gap);
    const int w = lone ? bw : half_w;
    (void)hud.ui.set_bounds(
        id, {x, y + k_diplo_buttons_y + row * k_action_pitch, w, k_action_h});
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

  hud.overview_panel = ui.add_panel({0, 0, 10, 10}, k_z_panel, k_ov_divider);
  hud.overview_swatch = ui.add_panel({0, 0, k_swatch_w, k_swatch_h}, k_z_label);
  (void)ui.set_fill(hud.overview_swatch, 72, 80, 90, 255);
  hud.overview_name =
      ui.add_label(0, 0, "unavailable", k_z_label, TextStyle::Heading);
  hud.overview_gov_label = ui.add_label(0, 0, "Government", k_z_label);
  hud.overview_gov_value = ui.add_label(0, 0, "unavailable", k_z_label);
  hud.overview_leader_label = ui.add_label(0, 0, "Leader", k_z_label);
  hud.overview_leader_value = ui.add_label(0, 0, "unavailable", k_z_label);
  show(hud, hud.overview_gov_label, false);
  show(hud, hud.overview_gov_value, false);
  show(hud, hud.overview_leader_label, false);
  show(hud, hud.overview_leader_value, false);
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
