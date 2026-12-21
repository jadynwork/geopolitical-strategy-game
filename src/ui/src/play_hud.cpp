#include "gsg/ui/play_hud.hpp"

#include "gsg/text/raster.hpp"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <utility>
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
constexpr int k_insp_key_w = 60;  ///< key column width in the inspector
constexpr int k_icon_gap = 6;  ///< between a section icon and its title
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
/// Diplomacy actions, below the target, status, stance, crisis and war lines.
constexpr int k_action_top = 38 + 3 * 17;
constexpr int k_z_panel = 20;
constexpr int k_z_label = 21;
constexpr int k_z_button = 22;
constexpr int k_z_menu_panel = 40;
constexpr int k_z_menu_label = 41;
constexpr int k_z_menu_button = 42;
constexpr int k_menu_pad = 10;
constexpr int k_menu_btn_w = 190;
constexpr int k_menu_btn_h = 18;
constexpr int k_menu_pitch = 22;
constexpr int k_menu_header_pitch = 22;
constexpr int k_menu_detail_gap = 10;
constexpr int k_menu_close_w = 22;
constexpr int k_menu_min_w = 360;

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
  // The milestone notice belongs to every page while it has something to say.
  if (hud.notice_label != k_invalid_id) {
    (void)hud.ui.set_visible(hud.notice_label, content_ok(hud, hud.notice_label));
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
  if (!w) {
    return 0;
  }
  return gsg::text::measure(w->text, gsg::ui::style_pixel_size(w->style)).width;
}

// Each card returns the y below itself, plus the gap to the next card.

int place_inspector(PlayHud& hud, int x, int y, int w) {
  const int band = heading_band();
  const std::pair<WidgetId, WidgetId> rows[] = {
      {hud.insp_name, hud.insp_name_val},
      {hud.insp_iso, hud.insp_iso_val},
      {hud.insp_region, hud.insp_region_val},
      {hud.insp_coords, hud.insp_coords_val}};
  const int h = band + k_body_gap + 3 * k_line + gsg::text::cell_height() +
                k_pad;
  place_panel(hud.ui, hud.inspector_panel, {x, y, w, h}, band);
  (void)hud.ui.set_bounds(hud.insp_title, {x + k_pad, y + k_pad, 0, 0});
  const int body = y + band + k_body_gap;
  for (std::size_t i = 0; i < std::size(rows); ++i) {
    const int ry = body + static_cast<int>(i) * k_line;
    (void)hud.ui.set_bounds(rows[i].first, {x + k_pad, ry, 0, 0});
    (void)hud.ui.set_bounds(rows[i].second,
                            {x + k_pad + k_insp_key_w, ry, 0, 0});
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

  // Stat pairs, one resources row, three engine rows, plus government and
  // leader when shown.
  int rows = 10;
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
  for (std::size_t k = 0; k < hud.overview_engine_labels.size(); ++k) {
    oy += k_ov_line;
    (void)hud.ui.set_bounds(hud.overview_engine_labels[k], {label_x, oy, 0, 0});
    (void)hud.ui.set_bounds(hud.overview_engine_values[k], {value_x, oy, 0, 0});
  }
  return y + h + k_card_gap;
}

/// Page cards run the full width and split their rows into three columns.
constexpr int k_page_cols = 3;
constexpr int k_page_gap = 24;

struct Column {
  int x;
  int w;
};

/// Column `col` of `cols` equal columns across `inner_w`, from `inner_x`.
[[nodiscard]] Column page_column(int inner_x, int inner_w, int col, int cols,
                                 int gap) noexcept {
  const int w = (inner_w - (cols - 1) * gap) / cols;
  return {inner_x + col * (w + gap), w};
}

/// Row pitch inside a section card (policy sliders and info rows).
constexpr int k_section_row_h = 28;
/// Height of a policy level bar, and of the pipeline bar under it.
constexpr int k_bar_h = 6;
constexpr int k_pipe_h = 2;
/// Row pitch on the Laws card (tighter, so the page's charts still fit 720p).
constexpr int k_law_row_h = 22;
constexpr std::size_t k_law_rows_per_col = 3;
constexpr int k_law_btn_w = 64;
constexpr int k_law_btn_h = 18;

/// Height of a section card showing `rows` rows, from its panel top down.
[[nodiscard]] int section_height(std::size_t rows) {
  return heading_band() + k_body_gap + static_cast<int>(rows) * k_section_row_h +
         k_pad;
}

/// Place one section's panel and heading in `col`, starting at `top`.
void place_section_frame(PlayHud& hud, const PlayCardSection& sec,
                         Column col, int top) {
  place_panel(hud.ui, sec.panel, {col.x, top, col.w, section_height(sec.count)},
              heading_band());
  // The icon sits at the heading's left edge, one cell tall, with the title
  // after it. Without the icon face there is no icon and no gap.
  int title_x = col.x + k_pad;
  if (sec.icon != k_invalid_id) {
    const int size = gsg::text::cell_height();
    if (gsg::text::icon_font_enabled()) {
      const int icon_w = gsg::text::measure_icon(sec.glyph, size).width;
      (void)hud.ui.set_bounds(sec.icon, {col.x + k_pad, top + k_pad, icon_w, size});
      (void)hud.ui.set_visible(sec.icon, true);
      title_x += icon_w + k_icon_gap;
    } else {
      (void)hud.ui.set_visible(sec.icon, false);
    }
  }
  (void)hud.ui.set_bounds(sec.title, {title_x, top + k_pad, 0, 0});
}

/// The Laws card at `y`, full width; returns the first free row under it.
int place_laws(PlayHud& hud, int x, int y, int w) {
  PlayLawsCard& card = hud.laws;
  const int cell = gsg::text::cell_height();
  const int adv = gsg::text::cell_advance();
  const int rows = static_cast<int>(k_law_rows_per_col);
  const int h = heading_band() + k_body_gap + rows * k_law_row_h + k_pad;
  place_panel(hud.ui, card.panel, {x, y, w, h}, heading_band());
  int title_x = x + k_pad;
  if (card.icon != k_invalid_id) {
    if (gsg::text::icon_font_enabled()) {
      const int icon_w = gsg::text::measure_icon(card.glyph, cell).width;
      (void)hud.ui.set_bounds(card.icon, {x + k_pad, y + k_pad, icon_w, cell});
      (void)hud.ui.set_visible(card.icon, true);
      title_x += icon_w + k_icon_gap;
    } else {
      (void)hud.ui.set_visible(card.icon, false);
    }
  }
  (void)hud.ui.set_bounds(card.title, {title_x, y + k_pad, 0, 0});
  const int summary_w = text_width(hud.ui, card.summary);
  (void)hud.ui.set_bounds(card.summary, {x + w - k_pad - summary_w, y + k_pad, 0, 0});
  const int body = y + heading_band() + k_body_gap;
  const int text_dy = (k_law_row_h - cell) / 2;
  const int btn_dy = (k_law_row_h - k_law_btn_h) / 2;
  for (std::size_t i = 0; i < card.rows.size(); ++i) {
    const auto& row = card.rows[i];
    const int col_i = static_cast<int>(i / k_law_rows_per_col);
    const int ry = body + static_cast<int>(i % k_law_rows_per_col) * k_law_row_h;
    const Column col = page_column(x + k_pad, w - 2 * k_pad, col_i, k_page_cols, k_page_gap);
    (void)hud.ui.set_bounds(row.name, {col.x, ry + text_dy, 0, 0});
    (void)hud.ui.set_bounds(row.status, {col.x + 23 * adv, ry + text_dy, 0, 0});
    (void)hud.ui.set_bounds(row.action, {col.x + col.w - k_law_btn_w, ry + btn_dy,
                                         k_law_btn_w, k_law_btn_h});
  }
  return y + h + k_card_gap;
}

int place_policy(PlayHud& hud, int x, int y, int w) {
  const int cell = gsg::text::cell_height();
  const int adv = gsg::text::cell_advance();
  // Heading line: the page title at the left, the treasury at the right.
  (void)hud.ui.set_bounds(hud.policy_title, {x, y, 0, 0});
  const int treasury_w = text_width(hud.ui, hud.policy_treasury);
  (void)hud.ui.set_bounds(hud.policy_treasury, {x + w - treasury_w, y, 0, 0});

  const int top = y + cell + k_card_gap + k_body_gap;
  const int text_dy = (k_section_row_h - cell) / 2;
  const int step_dy = (k_section_row_h - k_step_h) / 2;
  int bottom = top;
  for (std::size_t k = 0; k < hud.policy_sections.size() && k < k_page_cols;
       ++k) {
    const PlayCardSection& sec = hud.policy_sections[k];
    const Column col = page_column(x, w, static_cast<int>(k), k_page_cols,
                                   k_page_gap);
    place_section_frame(hud, sec, col, top);
    const int body = top + heading_band() + k_body_gap;
    // Steppers sit at the column's right, the level just after the name.
    const int plus_x = col.x + col.w - k_pad - k_step_w;
    const int minus_x = plus_x - 6 - k_step_w;
    for (std::size_t r = 0; r < sec.count; ++r) {
      const auto& row = hud.rows[sec.first + r];
      const int ry = body + static_cast<int>(r) * k_section_row_h;
      (void)hud.ui.set_bounds(row.name,
                              {col.x + k_pad, ry + text_dy, 0, 0});
      (void)hud.ui.set_bounds(row.value,
                              {col.x + k_pad + 14 * adv, ry + text_dy, 0, 0});
      (void)hud.ui.set_bounds(row.minus,
                              {minus_x, ry + step_dy, k_step_w, k_step_h});
      (void)hud.ui.set_bounds(row.plus,
                              {plus_x, ry + step_dy, k_step_w, k_step_h});
      // The bar runs from after the level to just left of the steppers.
      const int bar_x = col.x + k_pad + 20 * adv;
      const int bar_w = std::max(0, minus_x - 12 - bar_x);
      const int bar_y = ry + (k_section_row_h - k_bar_h) / 2;
      (void)hud.ui.set_bounds(row.track, {bar_x, bar_y, bar_w, k_bar_h});
      const int fill_w = static_cast<int>(
          std::lround(std::clamp(row.level, 0.0, 1.0) * bar_w));
      (void)hud.ui.set_bounds(row.fill, {bar_x, bar_y, fill_w, k_bar_h});
      const bool piped = row.pipeline >= 0.0;
      const int pipe_w = piped ? static_cast<int>(std::lround(
                                     std::clamp(row.pipeline, 0.0, 1.0) * bar_w))
                               : 0;
      (void)hud.ui.set_bounds(row.pipe,
                              {bar_x, bar_y + k_bar_h + 2, pipe_w, k_pipe_h});
    }
    bottom = std::max(bottom, top + section_height(sec.count));
  }
  return place_laws(hud, x, bottom + k_card_gap, w);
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
  const int action_rows = (shown + k_page_cols - 1) / k_page_cols;
  const int h = band + k_body_gap + k_action_top + action_rows * k_action_pitch +
                k_pad;
  place_panel(hud.ui, hud.diplo_panel, {x, y, w, h}, band);
  (void)hud.ui.set_bounds(hud.diplo_title, {x + k_pad, y + k_pad, 0, 0});
  const int body = y + band + k_body_gap;
  (void)hud.ui.set_bounds(hud.diplo_target, {x + k_pad, body, 0, 0});
  (void)hud.ui.set_bounds(hud.diplo_status, {x + k_pad, body + k_line, 0, 0});
  (void)hud.ui.set_bounds(hud.diplo_stance, {x + k_pad, body + 2 * k_line, 0, 0});
  (void)hud.ui.set_bounds(hud.diplo_crisis, {x + k_pad, body + 3 * k_line, 0, 0});
  (void)hud.ui.set_bounds(hud.diplo_war, {x + k_pad, body + 4 * k_line, 0, 0});

  const int action_y = body + k_action_top;
  int slot = 0;
  for (const WidgetId id : actions) {
    if (!content_ok(hud, id)) {
      continue;
    }
    const Column c = page_column(x + k_pad, w - k_pad * 2, slot % k_page_cols,
                                 k_page_cols, k_action_gap);
    (void)hud.ui.set_bounds(
        id, {c.x, action_y + (slot / k_page_cols) * k_action_pitch, c.w,
             k_action_h});
    ++slot;
  }
  return y + h + k_card_gap;
}

int place_info_card(PlayHud& hud, const PlayInfoCard& card, int x, int y,
                    int w) {
  const int cell = gsg::text::cell_height();
  const int adv = gsg::text::cell_advance();
  const int text_dy = (k_section_row_h - cell) / 2;
  int bottom = y;
  for (std::size_t k = 0; k < card.sections.size() && k < k_page_cols; ++k) {
    const PlayCardSection& sec = card.sections[k];
    const Column col = page_column(x, w, static_cast<int>(k), k_page_cols,
                                   k_page_gap);
    place_section_frame(hud, sec, col, y);
    const int body = y + heading_band() + k_body_gap;
    for (std::size_t r = 0; r < sec.count; ++r) {
      const auto& [label, value] = card.rows[sec.first + r];
      const int ry = body + static_cast<int>(r) * k_section_row_h + text_dy;
      (void)hud.ui.set_bounds(label, {col.x + k_pad, ry, 0, 0});
      (void)hud.ui.set_bounds(value, {col.x + k_pad + 22 * adv, ry, 0, 0});
    }
    bottom = std::max(bottom, y + section_height(sec.count));
  }
  return bottom + k_card_gap;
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
  // The newest milestone sits at the tab bar's right, clear of the tabs.
  {
    const int notice_w = text_width(hud.ui, hud.notice_label);
    const int notice_x = std::max(tx + k_tab_pad, width - k_margin - notice_w);
    (void)hud.ui.set_bounds(hud.notice_label,
                            {notice_x, tab_y + (k_tab_h - gsg::text::cell_height()) / 2, 0, 0});
  }

  // The Globe page keeps its left column. The other pages run full width.
  const int col_x = k_margin;
  const int col_w =
      std::min(k_col_w, std::max(220, width - k_margin * 2 - 160));
  const int page_w = std::max(320, width - k_margin * 2);
  const int top_y = tab_y + k_tab_h + 10;
  switch (hud.tab) {
    case PlayTab::Globe: {
      int y = place_inspector(hud, col_x, top_y, col_w);
      (void)place_overview(hud, col_x, y, col_w);
      break;
    }
    case PlayTab::Policy:
      hud.page_bottom = place_policy(hud, col_x, top_y, page_w);
      break;
    case PlayTab::Military:
      hud.page_bottom = place_info_card(hud, hud.military, col_x, top_y, page_w);
      break;
    case PlayTab::Diplomacy:
      hud.page_bottom = place_diplo(hud, col_x, top_y, page_w);
      break;
    case PlayTab::Trade:
      hud.page_bottom = place_info_card(hud, hud.trade, col_x, top_y, page_w);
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

  // Navy card, cyan title, muted keys with values in a column beside them.
  hud.inspector_panel = ui.add_panel({0, 0, 10, 10}, k_z_panel);
  (void)ui.set_fill(hud.inspector_panel, 14, 28, 44, 255);
  hud.insp_title = ui.add_label(0, 0, "Geospatial inspector", k_z_label,
                                TextStyle::Accent);
  hud.insp_name = ui.add_label(0, 0, "Name", k_z_label, TextStyle::Muted);
  hud.insp_iso = ui.add_label(0, 0, "ISO", k_z_label, TextStyle::Muted);
  hud.insp_region = ui.add_label(0, 0, "Region", k_z_label, TextStyle::Muted);
  hud.insp_coords = ui.add_label(0, 0, "Coords", k_z_label, TextStyle::Muted);
  hud.insp_name_val = ui.add_label(0, 0, "unavailable", k_z_label);
  hud.insp_iso_val = ui.add_label(0, 0, "unavailable", k_z_label);
  hud.insp_region_val = ui.add_label(0, 0, "unavailable", k_z_label);
  hud.insp_coords_val = ui.add_label(0, 0, "unavailable", k_z_label);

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
  hud.overview_stability_label = ui.add_label(0, 0, "Trust", k_z_label);
  hud.overview_stability_value = ui.add_label(0, 0, "unavailable", k_z_label);
  hud.overview_debt_label = ui.add_label(0, 0, "Debt", k_z_label);
  hud.overview_debt_value = ui.add_label(0, 0, "unavailable", k_z_label);
  hud.overview_army_label = ui.add_label(0, 0, "Army", k_z_label);
  hud.overview_army_value = ui.add_label(0, 0, "unavailable", k_z_label);
  hud.overview_upkeep_label = ui.add_label(0, 0, "Upkeep / yr", k_z_label);
  hud.overview_upkeep_value = ui.add_label(0, 0, "unavailable", k_z_label);
  hud.overview_unrest_label = ui.add_label(0, 0, "Unrest", k_z_label);
  hud.overview_unrest_value = ui.add_label(0, 0, "unavailable", k_z_label);
  hud.overview_resources_label = ui.add_label(0, 0, "Resources", k_z_label);
  hud.overview_resources_value = ui.add_label(0, 0, "unavailable", k_z_label);
  static constexpr const char* k_engine_names[] = {"Economy", "Legitimacy", "Military"};
  for (std::size_t k = 0; k < hud.overview_engine_labels.size(); ++k) {
    hud.overview_engine_labels[k] = ui.add_label(0, 0, k_engine_names[k], k_z_label);
    hud.overview_engine_values[k] = ui.add_label(0, 0, "unavailable", k_z_label);
  }
  hud.notice_label = ui.add_label(0, 0, "", k_z_label, TextStyle::Accent);
  hud.overview_banner = ui.add_panel({0, 0, 10, 10}, k_z_panel);
  (void)ui.set_fill(hud.overview_banner, 200, 110, 30, 255);
  hud.overview_banner_label =
      ui.add_label(0, 0, "", k_z_label, TextStyle::Heading);
  hud.back_to_player_btn = ui.add_button({0, 0, 10, 10}, "Back", k_z_button);

  hud.policy_title =
      ui.add_label(0, 0, "National policy", k_z_label, TextStyle::Heading);
  hud.policy_treasury = ui.add_label(0, 0, "Treasury  unavailable", k_z_label);
  static constexpr const char* k_names[] = {
      "Agriculture", "Energy",          "Materials",      "Research",
      "Infrastructure",
      "Tax rate",    "Public spending", "Debt repayment", "Military",
      "Policing",
      "Stability",   "Education",       "Healthcare",     "Welfare",
      "Anti-corruption",
  };
  static_assert(std::size(k_names) == std::tuple_size_v<decltype(hud.rows)>,
                "one name per policy row");
  for (std::size_t i = 0; i < hud.rows.size(); ++i) {
    auto& row = hud.rows[i];
    row.name = ui.add_label(0, 0, k_names[i], k_z_label);
    row.value = ui.add_label(0, 0, "0.00", k_z_label);
    row.minus = ui.add_button({0, 0, 10, 10}, "-", k_z_button);
    row.plus = ui.add_button({0, 0, 10, 10}, "+", k_z_button);
    row.track = ui.add_panel({0, 0, 10, 10}, k_z_label);
    row.fill = ui.add_panel({0, 0, 0, 0}, k_z_label);
    row.pipe = ui.add_panel({0, 0, 0, 0}, k_z_label);
    (void)ui.set_fill(row.fill, 96, 140, 200, 255);
    (void)ui.set_fill(row.pipe, 120, 170, 210, 255);
  }
  hud.laws.panel = ui.add_panel({0, 0, 10, 10}, k_z_panel);
  hud.laws.title = ui.add_label(0, 0, "Laws", k_z_label, TextStyle::Heading);
  hud.laws.icon = ui.add_icon(0, 0, hud.laws.glyph, gsg::text::cell_height(), k_z_label,
                              TextStyle::Heading);
  hud.laws.summary = ui.add_label(0, 0, "Political capital  unavailable", k_z_label,
                                  TextStyle::Muted);
  for (auto& law : hud.laws.rows) {
    law.name = ui.add_label(0, 0, "", k_z_label);
    law.status = ui.add_label(0, 0, "", k_z_label, TextStyle::Muted);
    law.action = ui.add_button({0, 0, 10, 10}, "Enact", k_z_button);
  }

  hud.diplo_panel = ui.add_panel({0, 0, 10, 10}, k_z_panel);
  hud.diplo_title = ui.add_label(0, 0, "Diplomatic actions", k_z_label,
                                 TextStyle::Heading);
  hud.diplo_target = ui.add_label(0, 0, "Target  unavailable", k_z_label);
  hud.diplo_status = ui.add_label(0, 0, "Sanctions off   War off", k_z_label,
                                  TextStyle::Muted);
  hud.diplo_stance = ui.add_label(0, 0, "", k_z_label);
  hud.diplo_crisis = ui.add_label(0, 0, "", k_z_label, TextStyle::Muted);
  hud.diplo_war = ui.add_label(0, 0, "", k_z_label, TextStyle::Muted);
  hud.sanction_btn = ui.add_button({0, 0, 10, 10}, "Impose sanctions", k_z_button);
  hud.lift_btn = ui.add_button({0, 0, 10, 10}, "Lift sanctions", k_z_button);
  hud.aid_btn = ui.add_button({0, 0, 10, 10}, "Send aid", k_z_button);
  hud.war_btn = ui.add_button({0, 0, 10, 10}, "Declare war", k_z_button);
  hud.peace_btn = ui.add_button({0, 0, 10, 10}, "Offer peace", k_z_button);
  hud.alliance_btn = ui.add_button({0, 0, 10, 10}, "Propose alliance", k_z_button);

  // A section is a card (panel and heading) over a run of the page's rows.
  struct SectionSpec {
    const char* title;
    gsg::text::Icon glyph;
    std::size_t first;
    std::size_t count;
  };
  auto make_sections = [&](std::vector<PlayCardSection>& out,
                           std::initializer_list<SectionSpec> specs) {
    for (const SectionSpec& spec : specs) {
      PlayCardSection sec;
      sec.panel = ui.add_panel({0, 0, 10, 10}, k_z_panel);
      sec.title = ui.add_label(0, 0, spec.title, k_z_label, TextStyle::Heading);
      sec.icon = ui.add_icon(0, 0, spec.glyph, gsg::text::cell_height(),
                             k_z_label, TextStyle::Heading);
      sec.glyph = spec.glyph;
      sec.first = spec.first;
      sec.count = spec.count;
      out.push_back(sec);
    }
  };
  make_sections(hud.policy_sections,
                {{"Economy", gsg::text::Icon::Factory, 0, 5},
                 {"Revenue & security", gsg::text::Icon::Coins, 5, 5},
                 {"Society", gsg::text::Icon::Users, 10, 5}});
  auto build_card = [&](PlayInfoCard& card,
                        std::initializer_list<SectionSpec> specs,
                        std::initializer_list<const char*> labels) {
    for (const char* label : labels) {
      card.rows.emplace_back(ui.add_label(0, 0, label, k_z_label),
                             ui.add_label(0, 0, "unavailable", k_z_label));
    }
    make_sections(card.sections, specs);
  };
  // P3c: doctrine and its veteran floor, credibility (what the AI reads),
  // war exhaustion and the companies that need to rotate out to heal.
  build_card(hud.military,
             {{"Strength", gsg::text::Icon::Shield, 0, 3},
              {"Spending", gsg::text::Icon::Cash, 3, 2},
              {"Posture", gsg::text::Icon::Flag, 5, 4}},
             {"Army strength", "Readiness", "Doctrine", "Military budget",
              "New companies start", "Credible defence", "Units tied down",
              "War exhaustion", "Need rotation"});
  // P3e: supply chains and resilience replace the placeholder resource pairs,
  // which the overview's external figures already cover.
  build_card(hud.trade,
             {{"Balance", gsg::text::Icon::Scale, 0, 2},
              {"Supply chains", gsg::text::Icon::Package, 2, 2},
              {"Resilience", gsg::text::Icon::Factory, 4, 2}},
             {"Trade balance / day", "Goods exp / imp", "Supply factor",
              "Inputs cut off", "Industrial depth", "Re-routed at once"});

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
               hud.insp_name, hud.insp_iso, hud.insp_region, hud.insp_coords,
               hud.insp_name_val, hud.insp_iso_val, hud.insp_region_val,
               hud.insp_coords_val, hud.overview_panel,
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
  for (std::size_t k = 0; k < hud.overview_engine_labels.size(); ++k) {
    add_members(PlayTab::Globe, {hud.overview_engine_labels[k], hud.overview_engine_values[k]});
  }
  add_members(PlayTab::Policy, {hud.policy_title, hud.policy_treasury});
  auto add_sections = [&](PlayTab page,
                          const std::vector<PlayCardSection>& sections) {
    for (const PlayCardSection& sec : sections) {
      add_members(page, {sec.panel, sec.title, sec.icon});
    }
  };
  add_sections(PlayTab::Policy, hud.policy_sections);
  for (const auto& row : hud.rows) {
    add_members(PlayTab::Policy, {row.name, row.value, row.minus, row.plus,
                                  row.track, row.fill, row.pipe});
  }
  add_members(PlayTab::Policy,
              {hud.laws.panel, hud.laws.title, hud.laws.icon, hud.laws.summary});
  for (const auto& law : hud.laws.rows) {
    add_members(PlayTab::Policy, {law.name, law.status, law.action});
  }
  add_sections(PlayTab::Military, hud.military.sections);
  for (const auto& [label, value] : hud.military.rows) {
    add_members(PlayTab::Military, {label, value});
  }
  add_members(PlayTab::Diplomacy,
              {hud.diplo_panel, hud.diplo_title, hud.diplo_target,
               hud.diplo_status, hud.diplo_stance, hud.diplo_crisis, hud.diplo_war,
               hud.sanction_btn, hud.lift_btn, hud.aid_btn,
               hud.war_btn, hud.peace_btn, hud.alliance_btn});
  add_sections(PlayTab::Trade, hud.trade.sections);
  for (const auto& [label, value] : hud.trade.rows) {
    add_members(PlayTab::Trade, {label, value});
  }

  // Hidden until the data behind them says otherwise.
  hud.content_hidden = {hud.overview_banner, hud.overview_banner_label,
                        hud.back_to_player_btn, hud.overview_gov_label,
                        hud.overview_gov_value,
                        hud.overview_leader_label, hud.overview_leader_value,
                        hud.lift_btn, hud.peace_btn, hud.notice_label};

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
  const bool same_target = m.open && m.target == target;
  close_country_menu(hud);
  m.open = true;
  m.target = std::string(target);
  m.anchor_x = x;
  m.anchor_y = y;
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
  const int h = band + k_body_gap + body_h + result_h;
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

  int ry = py + band + k_body_gap;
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
  return w && w->visible && w->bounds.contains(x, y);
}

void set_country_menu_result(PlayHud& hud, std::string_view text, bool good) {
  auto& m = hud.country_menu;
  (void)hud.ui.set_label_text(m.result, std::string(text));
  (void)hud.ui.set_label_style(m.result, good ? TextStyle::Good : TextStyle::Bad);
}

}  // namespace gsg::ui
