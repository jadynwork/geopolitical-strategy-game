#include "gsg/ui/play_hud.hpp"

#include "gsg/text/font.hpp"

#include <algorithm>

namespace gsg::ui {
namespace {

constexpr int k_margin = 12;
constexpr int k_col_w = 340;
constexpr int k_top_h = 44;
constexpr int k_btn_h = 24;
constexpr int k_line = 19;
constexpr int k_row_h = 30;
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
  const int bar_y = 8;
  (void)hud.ui.set_bounds(hud.top_panel, {bar_x, bar_y, bar_w, k_top_h});

  const int text_y = bar_y + (k_top_h - gsg::text::k_glyph_height) / 2;
  const int btn_y = bar_y + (k_top_h - k_btn_h) / 2;
  const int advance = gsg::text::k_glyph_advance;

  // Fixed slots, not the current string, so a longer pause word cannot
  // grow into the next control.
  int x = bar_x + 14;
  (void)hud.ui.set_bounds(hud.date_label, {x, text_y, 0, 0});
  x += 10 * advance + 20;  // YYYY-MM-DD, then a clear gap
  (void)hud.ui.set_bounds(hud.state_label, {x, text_y, 0, 0});
  x += 6 * advance + 18;  // PAUSED

  const int pause_w = 76;
  (void)hud.ui.set_bounds(hud.pause_btn, {x, btn_y, pause_w, k_btn_h});
  x += pause_w + 12;

  const int speed_w = 72;
  const int speed_gap = 10;
  (void)hud.ui.set_bounds(hud.speed_day_btn, {x, btn_y, speed_w, k_btn_h});
  x += speed_w + speed_gap;
  (void)hud.ui.set_bounds(hud.speed_week_btn, {x, btn_y, speed_w, k_btn_h});
  x += speed_w + speed_gap;
  (void)hud.ui.set_bounds(hud.speed_month_btn, {x, btn_y, speed_w, k_btn_h});
  x += speed_w;

  const int policy_w = 88;
  const int menu_w = 72;
  const int save_w = 72;
  const int right = bar_x + bar_w - 10;
  const int policy_x = right - policy_w;
  const int menu_x = policy_x - 10 - menu_w;
  const int save_x = menu_x - 10 - save_w;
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
  int y = bar_y + k_top_h + 8;

  constexpr int k_insp_lines = 11;
  // Same outer height as the 18px pitch, so the column does not cover
  // more of the globe. The extra pixel comes out of the old bottom pad.
  const int insp_h = 214;
  (void)hud.ui.set_bounds(hud.inspector_panel, {col_x, y, col_w, insp_h});
  WidgetId insp_lines[] = {
      hud.insp_title,   hud.insp_name,   hud.insp_iso,     hud.insp_region,
      hud.insp_coords,  hud.insp_treasury, hud.insp_gdp,   hud.insp_debt,
      hud.insp_unrest,  hud.insp_army,   hud.insp_pop};
  for (int i = 0; i < k_insp_lines; ++i) {
    (void)hud.ui.set_bounds(insp_lines[i],
                            {col_x + 14, y + 8 + i * k_line, 0, 0});
  }
  y += insp_h + 8;

  constexpr int k_rows = 9;
  // Header and footer give up a few pixels so the row pitch can grow
  // without lengthening the column.
  const int policy_h = 296;
  (void)hud.ui.set_bounds(hud.policy_panel, {col_x, y, col_w, policy_h});
  (void)hud.ui.set_bounds(hud.policy_title, {col_x + 14, y + 8, 0, 0});
  (void)hud.ui.set_bounds(hud.policy_treasury, {col_x + 188, y + 8, 0, 0});
  const int text_dy = (k_row_h - gsg::text::k_glyph_height) / 2;
  const int step_dy = (k_row_h - k_step_h) / 2;
  const int plus_x = col_x + col_w - 14 - k_step_w;
  const int minus_x = plus_x - 8 - k_step_w;
  for (int i = 0; i < k_rows; ++i) {
    const int ry = y + 22 + i * k_row_h;
    auto& row = hud.rows[static_cast<std::size_t>(i)];
    (void)hud.ui.set_bounds(row.name, {col_x + 14, ry + text_dy, 0, 0});
    (void)hud.ui.set_bounds(row.value, {col_x + 168, ry + text_dy, 0, 0});
    (void)hud.ui.set_bounds(row.minus,
                            {minus_x, ry + step_dy, k_step_w, k_step_h});
    (void)hud.ui.set_bounds(row.plus,
                            {plus_x, ry + step_dy, k_step_w, k_step_h});
  }
  y += policy_h + 8;

  const int diplo_h = 118;
  if (y + diplo_h > height - k_margin) {
    y = std::max(bar_y + k_top_h + 8, height - k_margin - diplo_h);
  }
  (void)hud.ui.set_bounds(hud.diplo_panel, {col_x, y, col_w, diplo_h});
  (void)hud.ui.set_bounds(hud.diplo_title, {col_x + 14, y + 10, 0, 0});
  (void)hud.ui.set_bounds(hud.diplo_target, {col_x + 14, y + 28, 0, 0});
  (void)hud.ui.set_bounds(hud.diplo_status, {col_x + 14, y + 44, 0, 0});
  const int bw = (col_w - 14 * 2 - 8 * 2) / 3;
  const int bx = col_x + 14;
  (void)hud.ui.set_bounds(hud.sanction_btn, {bx, y + 64, bw, 20});
  (void)hud.ui.set_bounds(hud.lift_btn, {bx + bw + 8, y + 64, bw, 20});
  (void)hud.ui.set_bounds(hud.aid_btn, {bx + (bw + 8) * 2, y + 64, bw, 20});
  const int bw2 = (col_w - 14 * 2 - 8) / 2;
  (void)hud.ui.set_bounds(hud.war_btn, {bx, y + 90, bw2, 20});
  (void)hud.ui.set_bounds(hud.peace_btn, {bx + bw2 + 8, y + 90, bw2, 20});
}

PlayHud build_play_hud(int width, int height) {
  PlayHud hud;
  auto& ui = hud.ui;

  hud.top_panel = ui.add_panel({0, 0, 10, 10}, k_z_panel);
  hud.date_label = ui.add_label(0, 0, "0000-00-00", k_z_label);
  hud.state_label = ui.add_label(0, 0, "PAUSED", k_z_label);
  hud.pause_btn = ui.add_button({0, 0, 10, 10}, "Pause", k_z_button);
  hud.speed_day_btn = ui.add_button({0, 0, 10, 10}, "1d/s", k_z_button);
  hud.speed_week_btn = ui.add_button({0, 0, 10, 10}, "7d/s", k_z_button);
  hud.speed_month_btn = ui.add_button({0, 0, 10, 10}, "30d/s", k_z_button);
  hud.adm1_label = ui.add_label(0, 0, "Regions OFF (R)", k_z_label);
  hud.frame_label = ui.add_label(0, 0, "frame -- ms", k_z_label);
  hud.save_btn = ui.add_button({0, 0, 10, 10}, "Save", k_z_button);
  hud.menu_btn = ui.add_button({0, 0, 10, 10}, "Menu", k_z_button);
  hud.policy_toggle_btn = ui.add_button({0, 0, 10, 10}, "Policy", k_z_button);

  hud.inspector_panel = ui.add_panel({0, 0, 10, 10}, k_z_panel);
  hud.insp_title = ui.add_label(0, 0, "Geospatial inspector", k_z_label);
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

  hud.policy_panel = ui.add_panel({0, 0, 10, 10}, k_z_panel);
  hud.policy_title = ui.add_label(0, 0, "National policy", k_z_label);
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

  hud.diplo_panel = ui.add_panel({0, 0, 10, 10}, k_z_panel);
  hud.diplo_title = ui.add_label(0, 0, "Diplomatic actions", k_z_label);
  hud.diplo_target = ui.add_label(0, 0, "Target  unavailable", k_z_label);
  hud.diplo_status = ui.add_label(0, 0, "Sanctions off   War off", k_z_label);
  hud.sanction_btn = ui.add_button({0, 0, 10, 10}, "Sanction", k_z_button);
  hud.lift_btn = ui.add_button({0, 0, 10, 10}, "Lift", k_z_button);
  hud.aid_btn = ui.add_button({0, 0, 10, 10}, "Send aid", k_z_button);
  hud.war_btn = ui.add_button({0, 0, 10, 10}, "Declare war", k_z_button);
  hud.peace_btn = ui.add_button({0, 0, 10, 10}, "Make peace", k_z_button);

  hud.policy_widgets = {
      hud.policy_panel,  hud.policy_title, hud.policy_treasury,
      hud.diplo_panel,   hud.diplo_title,  hud.diplo_target,
      hud.diplo_status,  hud.sanction_btn, hud.lift_btn,
      hud.aid_btn,       hud.war_btn,      hud.peace_btn,
  };
  for (const auto& row : hud.rows) {
    hud.policy_widgets.push_back(row.name);
    hud.policy_widgets.push_back(row.value);
    hud.policy_widgets.push_back(row.minus);
    hud.policy_widgets.push_back(row.plus);
  }

  layout_play_hud(hud, width, height);
  set_play_policy_open(hud, true);
  return hud;
}

void set_play_policy_open(PlayHud& hud, bool open) {
  hud.policy_open = open;
  for (const WidgetId id : hud.policy_widgets) {
    show(hud, id, open);
  }
}

}  // namespace gsg::ui
