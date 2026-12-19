#include "gsg/text/font.hpp"
#include "gsg/text/icons.hpp"
#include "gsg/text/raster.hpp"
#include "gsg/ui/controls_legend.hpp"
#include "gsg/ui/play_hud.hpp"
#include "gsg/ui/sim_time.hpp"
#include "gsg/ui/ui.hpp"

#include <algorithm>
#include <iostream>
#include <string>
#include <vector>

namespace {

int g_failed = 0;

void expect(bool cond, const std::string& label) {
  if (!cond) {
    std::cerr << "FAIL: " << label << '\n';
    ++g_failed;
  } else {
    std::cout << "ok: " << label << '\n';
  }
}

void test_point_inside_outside_button() {
  gsg::ui::Ui ui;
  const auto id = ui.add_button({10, 20, 40, 16}, "Go");

  expect(ui.hit_test(10, 20) == id, "top-left pixel is inside");
  expect(ui.hit_test(49, 35) == id, "bottom-right inclusive edge inside");
  expect(!ui.hit_test(9, 20).has_value(), "left of button is outside");
  expect(!ui.hit_test(50, 20).has_value(), "right edge is outside (half-open)");
  expect(!ui.hit_test(10, 36).has_value(), "below button is outside");
  expect(!ui.hit_test(0, 0).has_value(), "far point misses button");
}

void test_hover_and_press() {
  gsg::ui::Ui ui;
  const auto id = ui.add_button({0, 0, 30, 12}, "OK");

  gsg::ui::PointerInput pointer{};
  pointer.x = 5;
  pointer.y = 5;
  pointer.primary_down = false;
  ui.update(pointer);

  const auto* btn = ui.find(id);
  expect(btn != nullptr, "button exists");
  expect(btn->hovered, "button hovered when pointer inside");
  expect(!btn->pressed, "not pressed when primary up");

  pointer.primary_down = true;
  ui.update(pointer);
  btn = ui.find(id);
  expect(btn->hovered && btn->pressed, "hovered and pressed when primary down");

  pointer.x = 100;
  pointer.y = 100;
  ui.update(pointer);
  btn = ui.find(id);
  expect(!btn->hovered && !btn->pressed,
         "outside clears hover and press even if button down");
}

void test_label_size_follows_text() {
  gsg::ui::Ui ui;
  const auto id = ui.add_label(8, 4, "Hi");
  const auto* label = ui.find(id);
  expect(label != nullptr, "label exists");

  const auto expected = gsg::text::measure("Hi");
  expect(label->bounds.x == 8 && label->bounds.y == 4, "label origin preserved");
  expect(label->bounds.width == expected.width, "label width matches measure");
  expect(label->bounds.height == expected.height,
         "label height matches measure");
  expect(gsg::text::truetype_enabled() ||
             expected.width == 2 * gsg::text::k_glyph_advance,
         "sanity: bitmap Hi is two advances");

  expect(ui.set_label_text(id, "Hello"), "set_label_text succeeds");
  label = ui.find(id);
  const auto hello = gsg::text::measure("Hello");
  expect(label->bounds.width == hello.width, "remeasured width after text change");
  expect(label->bounds.height == hello.height,
         "remeasured height after text change");
  expect(label->bounds.x == 8 && label->bounds.y == 4,
         "origin unchanged after remeasure");
}

void test_overlapping_topmost() {
  gsg::ui::Ui ui;
  const auto bottom = ui.add_panel({0, 0, 50, 50}, /*z=*/0);
  const auto top = ui.add_button({10, 10, 20, 20}, "Top", /*z=*/1);

  const auto hit = ui.hit_test(15, 15);
  expect(hit == top, "higher z wins over overlapping panel");
  expect(hit != bottom, "bottom panel not selected under button");

  // Same z: later insertion wins.
  const auto a = ui.add_button({100, 100, 10, 10}, "A", /*z=*/5);
  const auto b = ui.add_button({100, 100, 10, 10}, "B", /*z=*/5);
  expect(ui.hit_test(105, 105) == b, "same z: later widget is topmost");
  expect(ui.hit_test(105, 105) != a, "earlier same-z widget loses");

  // Lower z above in list still loses to higher z.
  const auto high = ui.add_panel({200, 200, 10, 10}, /*z=*/10);
  const auto low = ui.add_panel({200, 200, 10, 10}, /*z=*/1);
  expect(ui.hit_test(205, 205) == high, "higher z beats later lower z");
  expect(ui.hit_test(205, 205) != low, "later lower z is not topmost");
}

[[nodiscard]] bool rects_overlap(gsg::ui::Rect a, gsg::ui::Rect b) {
  return a.width > 0 && b.width > 0 && a.height > 0 && b.height > 0 &&
         a.x < b.x + b.width && b.x < a.x + a.width && a.y < b.y + b.height &&
         b.y < a.y + a.height;
}

[[nodiscard]] bool rect_inside(gsg::ui::Rect outer, gsg::ui::Rect inner) {
  return inner.x >= outer.x && inner.y >= outer.y &&
         inner.x + inner.width <= outer.x + outer.width &&
         inner.y + inner.height <= outer.y + outer.height;
}

void expect_inside(const gsg::ui::Widget* panel, const gsg::ui::Widget* child,
                   const std::string& label) {
  expect(panel && child && rect_inside(panel->bounds, child->bounds), label);
}

void expect_clear(const gsg::ui::Widget* a, const gsg::ui::Widget* b,
                  const std::string& label) {
  expect(a && b && !rects_overlap(a->bounds, b->bounds), label);
}

bool inside_widget(const gsg::ui::Widget* panel, const gsg::ui::Widget* child) {
  return panel && child && rect_inside(panel->bounds, child->bounds);
}

void test_controls_legend_toggle() {
  gsg::ui::Ui ui;
  gsg::ui::ControlsLegend legend;
  gsg::ui::build_controls_legend(ui, legend, /*width=*/640, /*height=*/360);

  expect(legend.panel != gsg::ui::k_invalid_id, "legend panel created");
  expect(legend.keys.size() == legend.labels.size(), "key and action pairs");
  expect(!legend.keys.empty(), "legend has keys");
  expect(!legend.visible, "legend starts hidden");

  const auto* panel = ui.find(legend.panel);
  const auto* first_key = ui.find(legend.keys.front());
  const auto* first_action = ui.find(legend.labels.front());
  expect(panel && !panel->visible, "panel hidden until H");
  expect(first_key && !first_key->visible, "keys hidden until H");
  expect(first_action && !first_action->visible, "actions hidden until H");

  // Bottom-right, clear of a top-left status panel.
  expect(panel->bounds.x > 280, "legend panel is right of status width");
  expect(panel->bounds.y > 92, "legend panel is below status height");

  const bool after_show = gsg::ui::toggle_controls_legend(ui, legend);
  expect(after_show && legend.visible, "H shows the legend");
  panel = ui.find(legend.panel);
  first_key = ui.find(legend.keys.front());
  expect(panel && panel->visible, "panel visible after H");
  expect(first_key && first_key->visible, "keys visible after H");

  for (std::size_t i = 0; i < legend.keys.size(); ++i) {
    const auto* key = ui.find(legend.keys[i]);
    const auto* action = ui.find(legend.labels[i]);
    expect(key && action && panel && rect_inside(panel->bounds, key->bounds),
           "legend key stays inside the panel");
    expect(key && action && panel && rect_inside(panel->bounds, action->bounds),
           "legend action stays inside the panel");
    expect(key && action && !rects_overlap(key->bounds, action->bounds),
           "legend key does not collide with its action");
    expect(key && action && key->bounds.y == action->bounds.y,
           "legend key shares a row only with its action");
    const int gap =
        key && action ? action->bounds.x - (key->bounds.x + key->bounds.width)
                      : 0;
    expect(gap >= 24, "legend key and action have a gap");
    if (i > 0) {
      expect_clear(ui.find(legend.keys[i - 1]), key,
                   "legend rows do not share a line");
    }
  }

  const bool after_hide = gsg::ui::toggle_controls_legend(ui, legend);
  expect(!after_hide && !legend.visible, "H hides the legend again");
  panel = ui.find(legend.panel);
  expect(panel && !panel->visible, "panel hidden after the second H");

  const auto rows = gsg::ui::controls_legend_rows();
  expect(rows.size() == legend.keys.size(), "one pair per control");
  bool mentions_h = false;
  bool mentions_x = false;
  for (const auto& row : rows) {
    if (row.key == "H") {
      mentions_h = true;
    }
    if (row.key == "X") {
      mentions_x = true;
    }
  }
  expect(mentions_h, "legend lists H");
  expect(mentions_x, "legend lists X");
}

bool shown_widget(const gsg::ui::PlayHud& hud, gsg::ui::WidgetId id) {
  const auto* w = hud.ui.find(id);
  return w && w->visible;
}

const gsg::ui::Widget* widget_of(const gsg::ui::PlayHud& hud,
                                 gsg::ui::WidgetId id) {
  return hud.ui.find(id);
}

// Sample text for every label, as the game sets it after a refresh.
void fill_sample_labels(gsg::ui::PlayHud& hud) {
  auto set_line = [&](gsg::ui::WidgetId id, const char* name,
                      const std::string& value) {
    std::string line = std::string(name) + "    " + value;
    if (line.size() > 50) {
      line.resize(50);
    }
    (void)hud.ui.set_label_text(id, std::move(line));
  };
  set_line(hud.insp_name, "Name", "Democratic Republic of the Congo");
  set_line(hud.insp_iso, "ISO", "COD");
  set_line(hud.insp_region, "Region", "Cuvette-Ouest");
  set_line(hud.insp_coords, "Coords", "+1.23, +15.28");
  (void)hud.ui.set_label_text(hud.overview_name,
                              "Democratic Republic of the Congo");
  (void)hud.ui.set_label_text(hud.overview_pop_value, "1000000");
  (void)hud.ui.set_label_text(hud.overview_gdp_value, "1000.0");
  (void)hud.ui.set_label_text(hud.overview_per_value, "0.00");
  (void)hud.ui.set_label_text(hud.overview_treasury_value, "100000.0");
  (void)hud.ui.set_label_text(hud.overview_approval_value, "0.500");
  (void)hud.ui.set_label_text(hud.overview_stability_value, "0.00");
  (void)hud.ui.set_label_text(hud.overview_debt_value, "0.0");
  (void)hud.ui.set_label_text(hud.overview_army_value, "10.0 rdy 0.25");
  (void)hud.ui.set_label_text(hud.overview_upkeep_value, "1.0");
  (void)hud.ui.set_label_text(hud.overview_unrest_value, "0.100");
  for (const auto id : hud.overview_engine_values) {
    (void)hud.ui.set_label_text(id, "0.42 +0.06/yr Sanction-resistant");
  }
  (void)hud.ui.set_label_text(hud.overview_resources_value,
                              "F 100.0  E 100.0  M 100.0");
  (void)hud.ui.set_label_text(hud.policy_title, "National policy");
  set_line(hud.policy_treasury, "Treasury", "100000.0");
  for (const auto& row : hud.rows) {
    (void)hud.ui.set_label_text(row.value, "0.00");
  }
  // Longest texts the game writes on the Policy page (P3a).
  (void)hud.ui.set_label_text(hud.policy_sections[1].title,
                              "Revenue & security  Doctrine 0.30  +0.06/yr");
  (void)hud.ui.set_label_text(hud.laws.summary,
                              "Capital 3.4 / 10   Next law in 120 d   Bandwidth 120%");
  for (auto& law : hud.laws.rows) {
    (void)hud.ui.set_label_text(law.name, "Strategic Reserves Act");
    (void)hud.ui.set_label_text(law.status, "Cooldown 120 d");
    (void)hud.ui.set_label_text(law.action, "Repeal");
  }
  set_line(hud.diplo_target, "Target", "Democratic Republic of the Congo");
  (void)hud.ui.set_label_text(hud.diplo_status, "Sanctions off   War off");
  (void)hud.ui.set_label_text(hud.diplo_stance, "Their stance: aligning with you (rising power)");
  (void)hud.ui.set_label_text(hud.diplo_crisis,
                              "Crisis: Ruritania threatens Borduria over a hostile border, 42 d left");
  (void)hud.ui.set_label_text(hud.diplo_war,
                              "War goal: 3 regions   Exhaustion you 12% / them 25%, peace at 30%");
  for (const auto& [label, value] : hud.military.rows) {
    (void)label;
    (void)hud.ui.set_label_text(value, "34%  Elite veteran doctrine");
  }
  for (const auto& [label, value] : hud.trade.rows) {
    (void)label;
    (void)hud.ui.set_label_text(value, "0.00");
  }
  (void)hud.ui.set_label_text(hud.date_label, "2026-01-01");
  (void)hud.ui.set_label_text(hud.state_label, "PAUSED");
  (void)hud.ui.set_label_text(hud.adm1_label, "Regions OFF (R)");
  (void)hud.ui.set_label_text(hud.frame_label, "GPU frame 2.6 ms");
}

void layout_at_720(gsg::ui::PlayHud& hud, gsg::ui::PlayTab tab) {
  gsg::ui::set_play_tab(hud, tab);
  gsg::ui::layout_play_hud(hud, 1280, 720);
}

void test_top_bar_tabs_and_badge() {
  auto hud = gsg::ui::build_play_hud(1280, 720);
  fill_sample_labels(hud);
  gsg::ui::set_player_badge(hud, "AFGHANISTAN  [AFG]", 176, 48, 48);
  gsg::ui::layout_play_hud(hud, 1280, 720);

  const auto* top = widget_of(hud, hud.top_panel);
  const auto* save = widget_of(hud, hud.save_btn);
  const auto* menu = widget_of(hud, hud.menu_btn);
  const auto* badge = widget_of(hud, hud.player_label);
  const auto* swatch = widget_of(hud, hud.player_swatch);
  const auto* regions = widget_of(hud, hud.adm1_label);
  expect(top && save && menu && badge && swatch,
         "top bar has the player badge, Save and Menu");
  expect_inside(top, badge, "player badge stays inside the top bar");
  expect(badge && save && badge->bounds.x + badge->bounds.width <= save->bounds.x,
         "player badge sits left of Save");
  expect(badge && swatch && swatch->bounds.x + swatch->bounds.width + 4 <=
             badge->bounds.x,
         "colour swatch sits before the player name");
  expect(badge && regions && (!regions->visible ||
                              regions->bounds.x + regions->bounds.width <=
                                  badge->bounds.x),
         "regions never run under the player badge");
  expect(menu && save && save->bounds.x + save->bounds.width <= menu->bounds.x,
         "Save sits left of Menu");

  // Tab bar: one row under the top bar, five labelled tabs that do not overlap.
  const gsg::ui::Widget* prev = nullptr;
  for (std::size_t i = 0; i < gsg::ui::k_play_tab_count; ++i) {
    const auto* tab = widget_of(hud, hud.tab_buttons[i]);
    expect(tab && top && tab->bounds.y >= top->bounds.y + top->bounds.height,
           "tab sits below the top bar");
    expect(tab && gsg::text::measure(tab->text).width <= tab->bounds.width,
           "tab label fits its button");
    if (prev) {
      expect_clear(prev, tab, "tabs do not overlap");
    }
    prev = tab;
  }
  expect(widget_of(hud, hud.tab_buttons[0]) &&
             widget_of(hud, hud.tab_buttons[0])->selected &&
             !widget_of(hud, hud.tab_buttons[1])->selected,
         "globe tab starts selected");
  expect(gsg::ui::tab_for_button(hud, hud.tab_buttons[3]) ==
             std::optional<gsg::ui::PlayTab>(gsg::ui::PlayTab::Diplomacy),
         "tab button maps to its page");
  expect(!gsg::ui::tab_for_button(hud, hud.save_btn).has_value(),
         "Save is not a tab");

  // Switching pages keeps the tab bar and the badge on screen.
  layout_at_720(hud, gsg::ui::PlayTab::Policy);
  expect(shown_widget(hud, hud.policy_sections[0].panel) &&
             !shown_widget(hud, hud.inspector_panel),
         "policy page shows policy, not the inspector");
  expect(widget_of(hud, hud.tab_buttons[1])->selected &&
             !widget_of(hud, hud.tab_buttons[0])->selected,
         "policy tab is selected");
  bool bar_visible = true;
  for (const auto id : hud.tab_buttons) {
    bar_visible = bar_visible && shown_widget(hud, id);
  }
  expect(bar_visible && shown_widget(hud, hud.player_label),
         "tab bar and player badge stay on every page");
}

void test_globe_page() {
  auto hud = gsg::ui::build_play_hud(1280, 720);
  fill_sample_labels(hud);
  gsg::ui::layout_play_hud(hud, 1280, 720);

  const auto* tab_bar = widget_of(hud, hud.tab_buttons[0]);
  const auto* inspector = widget_of(hud, hud.inspector_panel);
  const auto* overview = widget_of(hud, hud.overview_panel);
  expect(inspector && overview && tab_bar, "globe page cards exist");
  expect(shown_widget(hud, hud.inspector_panel) &&
             shown_widget(hud, hud.overview_panel),
         "globe page shows the inspector and the country card");
  expect(!shown_widget(hud, hud.policy_sections[0].panel) &&
             !shown_widget(hud, hud.diplo_panel) &&
             !shown_widget(hud, hud.military.sections[0].panel) &&
             !shown_widget(hud, hud.trade.sections[0].panel),
         "globe page hides the other pages' cards");
  expect(inspector && tab_bar &&
             inspector->bounds.y >= tab_bar->bounds.y + tab_bar->bounds.height,
         "inspector sits below the tab bar");
  expect(overview && inspector &&
             overview->bounds.y >= inspector->bounds.y + inspector->bounds.height,
         "country card sits below the inspector");
  expect(overview && overview->bounds.y + overview->bounds.height <= 720 - 12,
         "country card ends above the bottom margin at 720p");
  expect(!shown_widget(hud, hud.overview_gov_label) &&
             !shown_widget(hud, hud.overview_leader_label),
         "government and leader stay hidden without that data");

  // P3b: three engine lines inside the card, under the resources row, and the
  // milestone notice right of the tabs, hidden until there is one.
  const auto* resources = widget_of(hud, hud.overview_resources_label);
  for (std::size_t k = 0; k < hud.overview_engine_labels.size(); ++k) {
    const auto* label = widget_of(hud, hud.overview_engine_labels[k]);
    const auto* value = widget_of(hud, hud.overview_engine_values[k]);
    expect(shown_widget(hud, hud.overview_engine_labels[k]), "engine line is shown");
    expect_inside(overview, label, "engine label stays inside the country card");
    expect_inside(overview, value, "engine value stays inside the country card");
    expect(label && resources && label->bounds.y > resources->bounds.y,
           "engine lines sit under the resources row");
  }
  expect(!shown_widget(hud, hud.notice_label), "milestone notice hides while empty");
  (void)hud.ui.set_label_text(hud.notice_label,
                              "United Kingdom became an indispensable supplier");
  gsg::ui::set_content_visible(hud, hud.notice_label, true);
  gsg::ui::layout_play_hud(hud, 1280, 720);
  const auto* notice = widget_of(hud, hud.notice_label);
  expect(shown_widget(hud, hud.notice_label), "milestone notice shows once set");
  expect(notice && notice->bounds.x + notice->bounds.width <= 1280 - 12,
         "milestone notice ends inside the window");
  for (const auto id : hud.tab_buttons) {
    expect_clear(widget_of(hud, id), notice, "milestone notice does not cover a tab");
  }

  const auto* swatch = widget_of(hud, hud.overview_swatch);
  const auto* name = widget_of(hud, hud.overview_name);
  expect_inside(overview, swatch, "flag swatch stays inside the country card");
  expect_inside(overview, name, "country name stays inside the country card");
  expect(swatch && name &&
             swatch->bounds.x + swatch->bounds.width + 4 <= name->bounds.x,
         "country name sits right of the swatch");
  expect(swatch && swatch->fill_a == 255, "flag swatch has its own fill");
  expect(name && overview && name->bounds.y < overview->bounds.y +
                                             overview->bounds.height,
         "country name sits inside the card");

  // Left and right stat columns: each label shares a row with its value.
  const gsg::ui::WidgetId left_labels[] = {
      hud.overview_pop_label, hud.overview_per_label,
      hud.overview_approval_label, hud.overview_debt_label,
      hud.overview_unrest_label};
  const gsg::ui::WidgetId left_values[] = {
      hud.overview_pop_value, hud.overview_per_value,
      hud.overview_approval_value, hud.overview_debt_value,
      hud.overview_unrest_value};
  const gsg::ui::WidgetId right_labels[] = {
      hud.overview_gdp_label, hud.overview_treasury_label,
      hud.overview_stability_label, hud.overview_army_label,
      hud.overview_upkeep_label};
  const gsg::ui::WidgetId right_values[] = {
      hud.overview_gdp_value, hud.overview_treasury_value,
      hud.overview_stability_value, hud.overview_army_value,
      hud.overview_upkeep_value};
  for (std::size_t i = 0; i < std::size(left_labels); ++i) {
    const auto* label = widget_of(hud, left_labels[i]);
    const auto* value = widget_of(hud, left_values[i]);
    const auto* right_label = widget_of(hud, right_labels[i]);
    const auto* right_value = widget_of(hud, right_values[i]);
    expect_inside(overview, label, "stat label stays inside the card");
    expect_inside(overview, value, "stat value stays inside the card");
    expect_inside(overview, right_value, "right stat value stays inside");
    expect(label && value && label->bounds.y == value->bounds.y,
           "stat label and value share a row");
    expect(label && right_label && label->bounds.y == right_label->bounds.y,
           "left and right stats share a row");
    expect_clear(label, value, "stat label does not overlap its value");
    expect_clear(value, right_label, "stat value does not run into the right column");
    expect_clear(right_label, right_value, "right stat label does not overlap its value");
    if (i > 0) {
      const auto* above = widget_of(hud, left_labels[i - 1]);
      expect(above && label && label->bounds.x == above->bounds.x,
             "left stat labels share a column");
      expect_clear(above, label, "stat rows do not overlap");
    }
  }

  // Government shows only when its data is there, and only on this page.
  gsg::ui::set_content_visible(hud, hud.overview_gov_label, true);
  gsg::ui::set_content_visible(hud, hud.overview_gov_value, true);
  (void)hud.ui.set_label_text(hud.overview_gov_value, "Republic");
  gsg::ui::layout_play_hud(hud, 1280, 720);
  expect(shown_widget(hud, hud.overview_gov_label) &&
             shown_widget(hud, hud.overview_gov_value),
         "government row shows once its data is set");
  expect(widget_of(hud, hud.overview_gov_label)->bounds.y ==
             widget_of(hud, hud.overview_name)->bounds.y +
                 widget_of(hud, hud.overview_name)->bounds.height +
                     (widget_of(hud, hud.overview_gov_label)->bounds.y -
                      widget_of(hud, hud.overview_name)->bounds.y -
                      widget_of(hud, hud.overview_name)->bounds.height),
         "government row is the first row under the country name");
  layout_at_720(hud, gsg::ui::PlayTab::Policy);
  expect(!shown_widget(hud, hud.overview_gov_label),
         "government row hides when another page opens");
  layout_at_720(hud, gsg::ui::PlayTab::Globe);
  expect(shown_widget(hud, hud.overview_gov_label),
         "government row returns on the globe page while its data is set");
  gsg::ui::set_content_visible(hud, hud.overview_gov_label, false);
  gsg::ui::set_content_visible(hud, hud.overview_gov_value, false);
  expect(!shown_widget(hud, hud.overview_gov_label),
         "government row hides when its data is gone");
}

void test_policy_page() {
  auto hud = gsg::ui::build_play_hud(1280, 720);
  fill_sample_labels(hud);
  layout_at_720(hud, gsg::ui::PlayTab::Policy);

  const auto* title = widget_of(hud, hud.policy_title);
  const auto* treasury = widget_of(hud, hud.policy_treasury);
  expect(title && shown_widget(hud, hud.policy_title),
         "policy page shows its heading");
  expect_clear(title, treasury, "policy title does not run into treasury");
  expect(hud.policy_sections.size() == 3,
         "policy page has three section cards");

  std::size_t rows_seen = 0;
  for (const auto& sec : hud.policy_sections) {
    const auto* panel = widget_of(hud, sec.panel);
    expect(panel && shown_widget(hud, sec.panel),
           "policy section card is shown");
    expect(panel && panel->bounds.y + panel->bounds.height <= 720 - 12,
           "policy section card ends above the bottom margin at 720p");
    expect(panel && shown_widget(hud, sec.title) &&
               inside_widget(panel, widget_of(hud, sec.title)),
           "policy section heading stays inside its card");
    const gsg::ui::Widget* previous = nullptr;
    for (std::size_t r = sec.first; r < sec.first + sec.count; ++r) {
      ++rows_seen;
      const auto& row = hud.rows[r];
      const auto* name = widget_of(hud, row.name);
      const auto* value = widget_of(hud, row.value);
      const auto* minus = widget_of(hud, row.minus);
      const auto* plus = widget_of(hud, row.plus);
      expect_inside(panel, name, "policy name stays inside its card");
      expect_inside(panel, value, "policy value stays inside its card");
      expect_inside(panel, minus, "policy minus stays inside its card");
      expect_inside(panel, plus, "policy plus stays inside its card");
      expect_clear(name, value, "policy name does not overlap its value");
      expect_clear(value, minus, "policy value does not overlap minus");
      expect_clear(minus, plus, "policy minus does not overlap plus");
      expect(minus && plus &&
                 gsg::text::measure(minus->text).width <= minus->bounds.width &&
                 gsg::text::measure(plus->text).width <= plus->bounds.width,
             "policy button text fits the button");
      if (previous) {
        expect_clear(previous, name, "policy rows in a card do not overlap");
      }
      previous = name;
    }
  }
  expect(rows_seen == hud.rows.size(), "every policy row sits in a section");

  // Three columns, left to right, with no overlap between cards.
  const auto* first = widget_of(hud, hud.policy_sections[0].panel);
  const auto* second = widget_of(hud, hud.policy_sections[1].panel);
  const auto* third = widget_of(hud, hud.policy_sections[2].panel);
  expect(first && second && third && first->bounds.x < second->bounds.x &&
             second->bounds.x < third->bounds.x,
         "policy cards run left to right in three columns");
  expect(first && second && third &&
             first->bounds.x + first->bounds.width <= second->bounds.x &&
             second->bounds.x + second->bounds.width <= third->bounds.x,
         "policy cards do not overlap");
  expect(first && third &&
             third->bounds.x + third->bounds.width >= 1280 - 12 - 2,
         "policy cards run the full width of the page");
  expect(!shown_widget(hud, hud.inspector_panel) &&
             !shown_widget(hud, hud.diplo_panel),
         "policy page hides the globe and diplomacy cards");

  // A level bar fills its share of the track, and the track stays in its card.
  hud.rows[0].level = 0.5;
  gsg::ui::layout_play_hud(hud, 1280, 720);
  const auto* track = widget_of(hud, hud.rows[0].track);
  const auto* fill = widget_of(hud, hud.rows[0].fill);
  expect(track && fill && track->bounds.width > 0 &&
             fill->bounds.width == track->bounds.width / 2,
         "policy level bar fills half its track at level 0.5");
  expect(inside_widget(widget_of(hud, hud.policy_sections[0].panel), track),
         "policy level bar stays inside its card");
  hud.rows[0].level = 1.5;
  gsg::ui::layout_play_hud(hud, 1280, 720);
  fill = widget_of(hud, hud.rows[0].fill);
  expect(track && fill && fill->bounds.width == track->bounds.width,
         "policy level bar is clamped to its track");

  // The pipeline bar sits under the level bar and follows its own share.
  hud.rows[0].pipeline = 0.25;
  gsg::ui::layout_play_hud(hud, 1280, 720);
  const auto* pipe = widget_of(hud, hud.rows[0].pipe);
  expect(track && pipe && pipe->bounds.width == track->bounds.width / 4 &&
             pipe->bounds.y >= track->bounds.y + track->bounds.height,
         "pipeline bar fills a quarter of the track, under the level bar");
  hud.rows[0].pipeline = -1.0;
  gsg::ui::layout_play_hud(hud, 1280, 720);
  pipe = widget_of(hud, hud.rows[0].pipe);
  expect(pipe && pipe->bounds.width == 0, "pipeline bar hides for rows with no engine");

  // The Laws card runs full width under the policy columns, above 720p's
  // bottom with room for one graph row and one cause list below it.
  const auto* laws = widget_of(hud, hud.laws.panel);
  expect(laws && shown_widget(hud, hud.laws.panel), "policy page shows the Laws card");
  expect(laws && first && laws->bounds.y >= first->bounds.y + first->bounds.height,
         "Laws card sits under the policy columns");
  expect(laws && hud.page_bottom >= laws->bounds.y + laws->bounds.height &&
             hud.page_bottom + 120 + 8 + 34 + 6 * 18 <= 720 - 12,
         "the page's graph and cause list still fit under the Laws card at 720p");
  expect(inside_widget(laws, widget_of(hud, hud.laws.title)) &&
             inside_widget(laws, widget_of(hud, hud.laws.summary)),
         "Laws heading and summary stay inside the card");
  for (std::size_t i = 0; i < hud.laws.rows.size(); ++i) {
    const auto& law = hud.laws.rows[i];
    const auto* action = widget_of(hud, law.action);
    expect_inside(laws, widget_of(hud, law.name), "law name stays inside the card");
    expect_inside(laws, action, "law button stays inside the card");
    expect(action && gsg::text::measure("Repeal").width <= action->bounds.width,
           "law button text fits");
    expect_clear(widget_of(hud, law.status), action, "law status does not run into its button");
    if (i % 3 != 0) {
      expect_clear(widget_of(hud, hud.laws.rows[i - 1].name), widget_of(hud, law.name),
                   "law rows do not overlap");
    }
  }
}

// A Title label is the heading colour at the larger title size, so it is
// taller and wider than the same text as a heading.
void test_title_label_size() {
  gsg::ui::Ui ui;
  const auto heading = ui.add_label(0, 0, "Geopolitical Strategy Game", 0,
                                    gsg::ui::TextStyle::Heading);
  const auto title = ui.add_label(0, 0, "Geopolitical Strategy Game", 0,
                                  gsg::ui::TextStyle::Title);
  const auto* h = ui.find(heading);
  const auto* t = ui.find(title);
  expect(h && t, "both labels exist");
  if (!h || !t) {
    return;
  }
  if (gsg::text::truetype_enabled()) {
    expect(t->bounds.height > h->bounds.height, "title line box is taller than heading");
    expect(t->bounds.width > h->bounds.width, "title text is wider than heading");
  } else {
    expect(t->bounds.height == h->bounds.height, "bitmap face has one size");
  }
  expect(t->style == gsg::ui::TextStyle::Title, "title keeps its style");
}

// Each section heading gets its icon to the left of the title, inside the card,
// when the icon face loads. The title moves right to make room.
void test_section_icons() {
  if (!gsg::text::icon_font_enabled()) {
    std::cout << "skip: section icon layout (icon face not loaded)\n";
    return;
  }
  auto hud = gsg::ui::build_play_hud(1280, 720);
  fill_sample_labels(hud);

  auto check_page = [&](gsg::ui::PlayTab tab,
                        const std::vector<gsg::ui::PlayCardSection>& sections,
                        const char* name) {
    layout_at_720(hud, tab);
    bool shown = true;
    bool inside = true;
    bool before_title = true;
    for (const auto& sec : sections) {
      const auto* panel = widget_of(hud, sec.panel);
      const auto* icon = widget_of(hud, sec.icon);
      const auto* title = widget_of(hud, sec.title);
      shown = shown && icon && shown_widget(hud, sec.icon);
      inside = inside && icon && inside_widget(panel, icon);
      before_title = before_title && icon && title &&
                     icon->bounds.x + icon->bounds.width < title->bounds.x;
    }
    expect(shown, std::string(name) + " shows every section icon");
    expect(inside, std::string(name) + " keeps section icons inside their cards");
    expect(before_title, std::string(name) + " starts each title after its icon");
  };
  check_page(gsg::ui::PlayTab::Policy, hud.policy_sections, "policy page");
  check_page(gsg::ui::PlayTab::Military, hud.military.sections, "military page");
  check_page(gsg::ui::PlayTab::Trade, hud.trade.sections, "trade page");
}

void test_diplomacy_page() {
  auto hud = gsg::ui::build_play_hud(1280, 720);
  fill_sample_labels(hud);
  layout_at_720(hud, gsg::ui::PlayTab::Diplomacy);

  const auto* diplo = widget_of(hud, hud.diplo_panel);
  expect(diplo && shown_widget(hud, hud.diplo_panel),
         "diplomacy page shows the diplomacy card");
  const gsg::ui::WidgetId diplo_ids[] = {
      hud.diplo_title, hud.diplo_target, hud.diplo_status, hud.diplo_stance,
      hud.diplo_crisis, hud.diplo_war};
  for (const auto id : diplo_ids) {
    expect_inside(diplo, widget_of(hud, id), "diplomacy text stays inside");
  }
  expect(diplo && diplo->bounds.y + diplo->bounds.height <= 720 - 12,
         "diplomacy card ends above the bottom margin at 720p");
  expect(!shown_widget(hud, hud.peace_btn) && !shown_widget(hud, hud.lift_btn),
         "offer peace and lift sanctions stay hidden until they apply");
  expect(shown_widget(hud, hud.war_btn) && shown_widget(hud, hud.sanction_btn) &&
             shown_widget(hud, hud.aid_btn) && shown_widget(hud, hud.alliance_btn),
         "declare war, sanctions, aid and alliance show");
  expect(widget_of(hud, hud.war_btn)->text == "Declare war" &&
             widget_of(hud, hud.sanction_btn)->text == "Impose sanctions",
         "diplomacy buttons keep their fixed labels");

  // Applicable actions only, two to a row, nothing overlapping.
  const gsg::ui::WidgetId actions[] = {hud.sanction_btn, hud.aid_btn,
                                       hud.war_btn, hud.alliance_btn};
  for (const auto id : actions) {
    const auto* button = widget_of(hud, id);
    expect_inside(diplo, button, "diplomacy button stays inside the card");
    expect(button && gsg::text::measure(button->text).width <= button->bounds.width,
           "diplomacy button text fits the button");
  }
  for (std::size_t i = 0; i + 1 < std::size(actions); ++i) {
    expect_clear(widget_of(hud, actions[i]), widget_of(hud, actions[i + 1]),
                 "diplomacy buttons do not overlap");
  }
  expect_clear(widget_of(hud, hud.diplo_status), widget_of(hud, hud.war_btn),
               "diplomacy status does not overlap the buttons");
  for (const auto id : {hud.diplo_stance, hud.diplo_crisis, hud.diplo_war}) {
    for (const auto button : actions) {
      if (shown_widget(hud, button)) {
        expect_clear(widget_of(hud, id), widget_of(hud, button),
                     "diplomacy stance, crisis and war lines stay above the buttons");
      }
    }
  }
  expect_clear(widget_of(hud, hud.diplo_stance), widget_of(hud, hud.diplo_crisis),
               "diplomacy lines do not overlap");

  gsg::ui::set_content_visible(hud, hud.peace_btn, true);
  expect(shown_widget(hud, hud.peace_btn),
         "offer peace shows once the country is at war");
  layout_at_720(hud, gsg::ui::PlayTab::Globe);
  expect(!shown_widget(hud, hud.peace_btn),
         "diplomacy buttons hide on other pages");
  layout_at_720(hud, gsg::ui::PlayTab::Diplomacy);
  expect(shown_widget(hud, hud.peace_btn),
         "offer peace returns on the diplomacy page while it applies");
  gsg::ui::set_content_visible(hud, hud.peace_btn, false);
}

void test_country_menu() {
  auto hud = gsg::ui::build_play_hud(1280, 720);
  layout_at_720(hud, gsg::ui::PlayTab::Globe);
  const auto& m = hud.country_menu;
  expect(!m.open && !shown_widget(hud, m.panel), "country menu starts closed");

  std::vector<gsg::ui::CountryMenuEntry> entries;
  entries.push_back({"Trade", "", true, false, -1});
  entries.push_back({"Propose trade agreement", "+7.0/yr each", false, true, 3});
  entries.push_back({"Sell food", "Their food stores are full", false, false, 5});
  entries.push_back({"Pressure", "", true, false, -1});
  entries.push_back({"Declare war", "Ends alliance and trade", false, true, 16});
  // Near the bottom-right corner: the menu must move to stay on screen.
  gsg::ui::open_country_menu(hud, 1250, 700, 1280, 720, "fra", "France",
                             "Relations +0.00 (neutral)", entries);
  const auto* panel = widget_of(hud, m.panel);
  expect(m.open && shown_widget(hud, m.panel), "country menu opens");
  expect(panel && panel->bounds.x >= 0 && panel->bounds.y >= 0 &&
             panel->bounds.x + panel->bounds.width <= 1280 &&
             panel->bounds.y + panel->bounds.height <= 720,
         "country menu stays inside the window");
  expect(shown_widget(hud, m.rows[1].button) && !shown_widget(hud, m.rows[1].label),
         "an open action is a button");
  expect(!shown_widget(hud, m.rows[2].button) && shown_widget(hud, m.rows[2].label) &&
             shown_widget(hud, m.rows[2].detail),
         "a closed action is a grey line with its reason");
  expect(widget_of(hud, m.rows[2].detail)->text == "Their food stores are full",
         "the reason is shown");
  expect(shown_widget(hud, m.rows[0].label) && !shown_widget(hud, m.rows[0].button),
         "a header is a label");
  for (const int i : {1, 2, 4}) {
    expect_inside(panel, widget_of(hud, m.rows[static_cast<std::size_t>(i)].detail),
                  "menu details stay inside the menu");
  }
  expect(gsg::ui::country_menu_action(hud, m.rows[1].button) == 3,
         "clicking an action returns its code");
  expect(!gsg::ui::country_menu_action(hud, m.rows[2].button).has_value(),
         "a closed action returns nothing");
  const auto hit = hud.ui.hit_test(widget_of(hud, m.rows[4].button)->bounds.x + 2,
                                   widget_of(hud, m.rows[4].button)->bounds.y + 2);
  expect(hit && *hit == m.rows[4].button, "menu buttons sit above the page");
  expect(gsg::ui::country_menu_contains(hud, panel->bounds.x + 1, panel->bounds.y + 1),
         "the menu reports clicks inside it");

  gsg::ui::set_country_menu_result(hud, "France signed a trade agreement", true);
  gsg::ui::open_country_menu(hud, 100, 100, 1280, 720, "fra", "France", "x", entries);
  expect(widget_of(hud, m.result)->text == "France signed a trade agreement",
         "reopening the same country keeps the result line");
  gsg::ui::open_country_menu(hud, 100, 100, 1280, 720, "deu", "Germany", "x", entries);
  expect(widget_of(hud, m.result)->text.empty(), "a new country clears the result");

  layout_at_720(hud, gsg::ui::PlayTab::Policy);
  expect(shown_widget(hud, m.panel), "page layout does not hide the menu");
  gsg::ui::close_country_menu(hud);
  expect(!m.open && !shown_widget(hud, m.panel) && !shown_widget(hud, m.rows[1].button),
         "closing hides every menu widget");
  expect(!gsg::ui::country_menu_action(hud, m.rows[1].button).has_value(),
         "a closed menu returns no actions");
}

void test_military_and_trade_pages() {
  auto hud = gsg::ui::build_play_hud(1280, 720);
  fill_sample_labels(hud);
  for (const auto tab : {gsg::ui::PlayTab::Military, gsg::ui::PlayTab::Trade}) {
    layout_at_720(hud, tab);
    const auto& card = tab == gsg::ui::PlayTab::Military ? hud.military : hud.trade;
    expect(!card.sections.empty(), "info page has section cards");
    for (const auto& sec : card.sections) {
      const auto* panel = widget_of(hud, sec.panel);
      expect(panel && shown_widget(hud, sec.panel),
             "info section card is shown");
      expect(panel && panel->bounds.y + panel->bounds.height <= 720 - 12,
             "info section card ends above the bottom margin at 720p");
      expect(panel && shown_widget(hud, sec.title) &&
                 inside_widget(panel, widget_of(hud, sec.title)),
             "info section heading stays inside its card");
      const gsg::ui::Widget* previous = nullptr;
      for (std::size_t r = sec.first; r < sec.first + sec.count; ++r) {
        const auto& [label, value] = card.rows[r];
        const auto* l = widget_of(hud, label);
        const auto* v = widget_of(hud, value);
        expect_inside(panel, l, "info label stays inside its card");
        expect_inside(panel, v, "info value stays inside its card");
        expect_clear(l, v, "info label does not overlap its value");
        expect(l && v && l->bounds.y == v->bounds.y,
               "info label and value share a row");
        if (previous) {
          expect_clear(previous, l, "info rows in a card do not overlap");
        }
        previous = l;
      }
    }
    expect(!shown_widget(hud, hud.policy_sections[0].panel) &&
               !shown_widget(hud, hud.inspector_panel),
           "info page hides the other pages' cards");
  }
}

void test_legend_clear_of_cards() {
  auto hud = gsg::ui::build_play_hud(1280, 720);
  fill_sample_labels(hud);
  gsg::ui::ControlsLegend legend;
  gsg::ui::build_controls_legend(hud.ui, legend, 1280, 720);
  (void)gsg::ui::toggle_controls_legend(hud.ui, legend);

  const gsg::ui::PlayTab tabs[] = {
      gsg::ui::PlayTab::Globe, gsg::ui::PlayTab::Policy,
      gsg::ui::PlayTab::Military, gsg::ui::PlayTab::Diplomacy,
      gsg::ui::PlayTab::Trade};
  std::vector<gsg::ui::WidgetId> cards = {hud.inspector_panel,
                                          hud.overview_panel, hud.diplo_panel};
  for (const auto& sec : hud.policy_sections) {
    cards.push_back(sec.panel);
  }
  for (const auto& sec : hud.military.sections) {
    cards.push_back(sec.panel);
  }
  for (const auto& sec : hud.trade.sections) {
    cards.push_back(sec.panel);
  }
  for (const auto tab : tabs) {
    layout_at_720(hud, tab);
    gsg::ui::layout_controls_legend(hud.ui, legend, 1280, 720);
    const auto* legend_panel = widget_of(hud, legend.panel);
    expect(legend_panel && legend_panel->visible,
           "open legend shows on every page");
    expect(legend_panel &&
               legend_panel->bounds.x + legend_panel->bounds.width <= 1280 &&
               legend_panel->bounds.y + legend_panel->bounds.height <= 720,
           "legend stays inside 1280x720");
    for (const auto id : cards) {
      if (shown_widget(hud, id)) {
        expect(!rects_overlap(legend_panel->bounds, widget_of(hud, id)->bounds),
               "legend does not cover a visible card");
      }
    }
    expect(legend_panel && !rects_overlap(legend_panel->bounds,
                                          widget_of(hud, hud.top_panel)->bounds),
           "legend stays below the top bar");
  }
}

void test_play_hud_layout() {
  test_top_bar_tabs_and_badge();
  test_globe_page();
  test_policy_page();
  test_title_label_size();
  test_section_icons();
  test_diplomacy_page();
  test_country_menu();
  test_military_and_trade_pages();
  test_legend_clear_of_cards();
}

void test_sim_time_starts_paused() {
  gsg::ui::SimTimeController sim;
  expect(sim.clock().paused(), "sim time starts paused");
  expect(sim.clock().speed() == gsg::ui::SimTimeController::k_speed_day,
         "default speed is 1 day/sec");
  expect(sim.clock().day_index() == 0, "starts at day index 0");
  expect(sim.update(1.0) == 0, "paused update advances 0 days");
  expect(sim.clock().day_index() == 0, "still day 0 while paused");
  expect(sim.status_line().find("PAUSED") != std::string::npos,
         "status line shows PAUSED");
}

void test_sim_time_resume_and_speed() {
  gsg::ui::SimTimeController sim(gsg::CalendarDate{2000, 1, 1});
  sim.resume();
  expect(!sim.clock().paused(), "resume clears paused");
  expect(sim.status_line().find("PLAY") != std::string::npos,
         "status line shows PLAY");

  // 1 day/sec: one second → one day.
  expect(sim.update(1.0) == 1, "1s at 1d/s advances one day");
  expect(sim.clock().current_date() == gsg::CalendarDate{2000, 1, 2},
         "date is 2000-01-02");

  sim.set_speed_days_per_second(gsg::ui::SimTimeController::k_speed_week);
  expect(sim.clock().speed() == 7, "key-3 speed is 7d/s");
  expect(sim.update(1.0) == 7, "1s at 7d/s advances seven days");
  expect(sim.clock().current_date() == gsg::CalendarDate{2000, 1, 9},
         "date is 2000-01-09");

  sim.set_speed_days_per_second(gsg::ui::SimTimeController::k_speed_month);
  expect(sim.clock().speed() == 30, "key-4 speed is 30d/s");
  expect(sim.update(1.0) == 30, "1s at 30d/s advances thirty days");

  sim.pause();
  const auto paused_day = sim.clock().day_index();
  expect(sim.update(5.0) == 0, "pause stops further advances");
  expect(sim.clock().day_index() == paused_day, "day index frozen while paused");
}

void test_sim_time_speed_cycle_and_toggle() {
  gsg::ui::SimTimeController sim;
  expect(sim.clock().speed() == 1, "cycle starts at 1d/s");
  sim.cycle_speed_faster();
  expect(sim.clock().speed() == 7, "faster → 7d/s");
  sim.cycle_speed_faster();
  expect(sim.clock().speed() == 30, "faster → 30d/s");
  sim.cycle_speed_faster();
  expect(sim.clock().speed() == 30, "faster clamps at 30d/s");
  sim.cycle_speed_slower();
  expect(sim.clock().speed() == 7, "slower → 7d/s");
  sim.cycle_speed_slower();
  expect(sim.clock().speed() == 1, "slower → 1d/s");
  sim.cycle_speed_slower();
  expect(sim.clock().speed() == 1, "slower clamps at 1d/s");

  expect(sim.clock().paused(), "still paused until toggled");
  sim.toggle_pause();
  expect(!sim.clock().paused(), "Space toggles to play");
  sim.toggle_pause();
  expect(sim.clock().paused(), "Space toggles back to pause");

  expect(sim.status_line().find("1d/s") != std::string::npos,
         "status includes speed");
  expect(sim.status_line().find(sim.clock().current_date().to_string()) !=
             std::string::npos,
         "status includes date");
}

}  // namespace

int main() {
#ifdef GSG_UI_TEST_FONT
  // Lay out with the shipped TrueType face when it loads; bitmap otherwise.
  const bool tt = gsg::text::load_font_file(GSG_UI_TEST_FONT);
  std::cout << (tt ? "font: TrueType\n" : "font: bitmap\n");
#endif
#ifdef GSG_UI_TEST_ICON_FONT
  const bool icons = gsg::text::load_icon_font_file(GSG_UI_TEST_ICON_FONT);
  std::cout << (icons ? "icons: Tabler\n" : "icons: none\n");
#endif
  test_point_inside_outside_button();
  test_hover_and_press();
  test_label_size_follows_text();
  test_overlapping_topmost();
  test_controls_legend_toggle();
  test_play_hud_layout();
  test_sim_time_starts_paused();
  test_sim_time_resume_and_speed();
  test_sim_time_speed_cycle_and_toggle();

  if (g_failed != 0) {
    std::cerr << g_failed << " assertion(s) failed\n";
    return 1;
  }
  std::cout << "all ui tests passed\n";
  return 0;
}
