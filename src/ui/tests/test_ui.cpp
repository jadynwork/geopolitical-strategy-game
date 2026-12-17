#include "gsg/text/font.hpp"
#include "gsg/text/raster.hpp"
#include "gsg/ui/controls_legend.hpp"
#include "gsg/ui/play_hud.hpp"
#include "gsg/ui/sim_time.hpp"
#include "gsg/ui/ui.hpp"

#include <algorithm>
#include <iostream>
#include <string>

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

void test_play_hud_layout() {
  auto hud = gsg::ui::build_play_hud(1280, 720);
  (void)hud.ui.set_label_text(hud.date_label, "2026-01-01");
  (void)hud.ui.set_label_text(hud.state_label, "PAUSED");
  (void)hud.ui.set_label_text(hud.adm1_label, "Regions OFF (R)");
  (void)hud.ui.set_label_text(hud.frame_label, "GPU frame 2.6 ms");
  gsg::ui::layout_play_hud(hud, 1280, 720);
  expect(hud.policy_open, "policy column starts open");

  const auto* top = hud.ui.find(hud.top_panel);
  const auto* inspector = hud.ui.find(hud.inspector_panel);
  const auto* policy = hud.ui.find(hud.policy_panel);
  const auto* diplo = hud.ui.find(hud.diplo_panel);
  const auto* pause = hud.ui.find(hud.pause_btn);
  const auto* day = hud.ui.find(hud.speed_day_btn);
  const auto* week = hud.ui.find(hud.speed_week_btn);
  const auto* month = hud.ui.find(hud.speed_month_btn);
  const auto* overview = hud.ui.find(hud.overview_panel);
  const auto* sanction = hud.ui.find(hud.sanction_btn);
  const auto* aid = hud.ui.find(hud.aid_btn);
  const auto* war = hud.ui.find(hud.war_btn);
  const auto* pop = hud.ui.find(hud.overview_pop_value);
  expect(top && inspector && overview && policy && diplo, "five panels exist");
  expect(pause && day && week && month, "pause and speed buttons exist");
  expect(sanction && aid && war, "sanction, aid, and war buttons exist");
  expect(pop && pop->text.find("unavailable") != std::string::npos,
         "population starts unavailable");

  expect(inspector->bounds.y >= top->bounds.y + top->bounds.height,
         "inspector sits below the top bar");
  expect(overview->bounds.y >= inspector->bounds.y + inspector->bounds.height,
         "overview sits below the inspector");
  expect(policy->bounds.y >= overview->bounds.y + overview->bounds.height,
         "policy sits below the overview");
  expect(diplo->bounds.y >= policy->bounds.y + policy->bounds.height,
         "diplomacy sits below policy");
  expect(diplo->bounds.y + diplo->bounds.height <= 720,
         "diplomacy stays inside a 720-tall window");
  expect(top->bounds.contains(pause->bounds.x, pause->bounds.y),
         "pause sits on the top bar");
  expect(top->bounds.contains(day->bounds.x, day->bounds.y),
         "1d/s sits on the top bar");
  expect(top->bounds.contains(month->bounds.x + month->bounds.width - 1,
                              month->bounds.y),
         "30d/s sits on the top bar");

  auto gap_before = [](const gsg::ui::Widget* left, const gsg::ui::Widget* right) {
    return right->bounds.x - (left->bounds.x + left->bounds.width);
  };
  const auto* date = hud.ui.find(hud.date_label);
  const auto* state = hud.ui.find(hud.state_label);
  const auto* regions = hud.ui.find(hud.adm1_label);
  const auto* frame = hud.ui.find(hud.frame_label);
  const auto* save = hud.ui.find(hud.save_btn);
  expect(date && state && regions && frame && save, "top bar labels exist");
  expect(date && state && gap_before(date, state) >= 12,
         "date and pause state have a gap");
  expect(state && pause && gap_before(state, pause) >= 8,
         "pause state does not touch the Play button");
  expect(pause && day && gap_before(pause, day) >= 8,
         "Play does not overlap the speed buttons");
  expect(day && week && gap_before(day, week) >= 8, "speed buttons have a gap");
  expect(week && month && gap_before(week, month) >= 8,
         "week and month speeds have a gap");
  expect(regions && frame && regions->bounds.y == frame->bounds.y,
         "regions and frame time share one line");
  expect(regions && frame && gap_before(regions, frame) >= 12,
         "regions does not wrap onto the frame time");
  expect(frame && save && gap_before(frame, save) >= 8,
         "frame time stays left of Save");

  const auto* row0 = hud.ui.find(hud.rows[0].name);
  const auto* row1 = hud.ui.find(hud.rows[1].name);
  const auto* minus = hud.ui.find(hud.rows[0].minus);
  const auto* plus = hud.ui.find(hud.rows[0].plus);
  expect(row0 && row0->text == "Agriculture", "first policy row is agriculture");
  expect(row0 && row1 && row1->bounds.y - row0->bounds.y >= 26,
         "policy rows have room between labels");
  expect(minus && plus && minus->bounds.width >= 34 &&
             minus->bounds.height >= 22 && plus->bounds.width >= 34 &&
             plus->bounds.height >= 22,
         "plus and minus are large enough to hit");
  expect(minus && plus &&
             plus->bounds.x >= minus->bounds.x + minus->bounds.width + 8,
         "plus and minus have a gap");
  const auto* level = hud.ui.find(hud.rows[0].value);
  const auto* policy_panel = hud.ui.find(hud.policy_panel);
  expect(level && policy_panel &&
             level->bounds.x + level->bounds.width / 2 >=
                 policy_panel->bounds.x + policy_panel->bounds.width / 2 - 24 &&
             level->bounds.x + level->bounds.width / 2 <=
                 policy_panel->bounds.x + policy_panel->bounds.width / 2 + 24,
         "policy level sits in the middle of the row");
  expect(minus && plus && plus->bounds.x > minus->bounds.x,
         "each policy row has minus then plus");
  expect(inspector && overview && diplo &&
             inspector->bounds.x + inspector->bounds.width <= 12 + 340 &&
             overview->bounds.x + overview->bounds.width <= 12 + 340 &&
             diplo->bounds.y + diplo->bounds.height <= 704,
         "left column does not cover more of the globe");
  expect(policy->bounds.contains(minus->bounds.x, minus->bounds.y),
         "policy buttons sit inside the policy panel");

  auto closed = hud;
  gsg::ui::set_play_policy_open(closed, false);
  expect(!closed.policy_open, "policy can close");
  const auto* hidden = closed.ui.find(closed.policy_panel);
  const auto* hidden_war = closed.ui.find(closed.war_btn);
  const auto* still_top = closed.ui.find(closed.top_panel);
  expect(hidden && !hidden->visible, "policy panel hides");
  expect(hidden_war && !hidden_war->visible, "war button hides with policy");
  expect(still_top && still_top->visible, "top bar stays when policy closes");
  const auto* overview_still = closed.ui.find(closed.overview_panel);
  expect(overview_still && overview_still->visible,
         "country overview stays open when policy closes");

  (void)hud.ui.set_visible(hud.overview_gov_label, true);
  (void)hud.ui.set_visible(hud.overview_gov_value, true);
  (void)hud.ui.set_visible(hud.overview_leader_label, true);
  (void)hud.ui.set_visible(hud.overview_leader_value, true);
  (void)hud.ui.set_label_text(hud.overview_gov_value, "Republic");
  (void)hud.ui.set_label_text(hud.overview_leader_value, "A. Leader");
  gsg::ui::layout_play_hud(hud, 1280, 800);
  const auto* gov_label = hud.ui.find(hud.overview_gov_label);
  const auto* gov_value = hud.ui.find(hud.overview_gov_value);
  const auto* leader_label = hud.ui.find(hud.overview_leader_label);
  const auto* leader_value = hud.ui.find(hud.overview_leader_value);
  const auto* ov_panel = hud.ui.find(hud.overview_panel);
  const auto* pop_label = hud.ui.find(hud.overview_pop_label);
  const auto* name = hud.ui.find(hud.overview_name);
  expect_inside(ov_panel, gov_label, "government label stays inside");
  expect_inside(ov_panel, gov_value, "government value stays inside");
  expect_inside(ov_panel, leader_label, "leader label stays inside");
  expect_inside(ov_panel, leader_value, "leader value stays inside");
  expect(name && gov_label && leader_label && pop_label &&
             gov_label->bounds.y == name->bounds.y + 16 &&
             leader_label->bounds.y == gov_label->bounds.y + 16 &&
             pop_label->bounds.y == leader_label->bounds.y + 16,
         "government and leader insert their own rows");
  expect(gov_value && pop_label &&
             gov_value->bounds.x == hud.ui.find(hud.overview_pop_value)->bounds.x,
         "government value uses the value column");
  expect_clear(gov_label, gov_value, "government label clears its value");
  expect_clear(leader_label, leader_value, "leader label clears its value");
  expect_clear(gov_label, leader_label, "government does not overlap leader");
}

void test_left_panels_and_legend_at_1280() {
  auto hud = gsg::ui::build_play_hud(1280, 720);
  gsg::ui::ControlsLegend legend;
  gsg::ui::build_controls_legend(hud.ui, legend, 1280, 720);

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
  (void)hud.ui.set_label_text(hud.overview_resources_value,
                              "F 100.0  E 100.0  M 100.0");
  (void)hud.ui.set_label_text(hud.policy_title, "National policy  ABCDEFGH");
  set_line(hud.policy_treasury, "Treasury", "100000.0");
  for (const auto& row : hud.rows) {
    (void)hud.ui.set_label_text(row.value, "0.00");
  }
  set_line(hud.diplo_target, "Target", "Democratic Republic of the Congo");
  (void)hud.ui.set_label_text(hud.diplo_status, "Sanctions off   War off");
  (void)hud.ui.set_label_text(hud.date_label, "2026-01-01");
  (void)hud.ui.set_label_text(hud.state_label, "PAUSED");
  (void)hud.ui.set_label_text(hud.adm1_label, "Regions OFF (R)");
  (void)hud.ui.set_label_text(hud.frame_label, "GPU frame 2.6 ms");
  gsg::ui::layout_play_hud(hud, 1280, 720);

  const auto* top = hud.ui.find(hud.top_panel);
  const auto* inspector = hud.ui.find(hud.inspector_panel);
  const auto* overview = hud.ui.find(hud.overview_panel);
  const auto* policy = hud.ui.find(hud.policy_panel);
  const auto* diplo = hud.ui.find(hud.diplo_panel);
  int min_x = 0;
  for (const auto* panel : {inspector, overview, policy, diplo}) {
    if (panel) {
      min_x = std::max(min_x, panel->bounds.x + panel->bounds.width);
    }
  }
  const int min_y = top ? top->bounds.y + top->bounds.height : 0;

  const gsg::ui::WidgetId insp_ids[] = {
      hud.insp_title, hud.insp_name, hud.insp_iso, hud.insp_region,
      hud.insp_coords};
  for (std::size_t i = 0; i < std::size(insp_ids); ++i) {
    expect_inside(inspector, hud.ui.find(insp_ids[i]),
                  "inspector line stays inside the panel");
    if (i > 0) {
      expect_clear(hud.ui.find(insp_ids[i - 1]), hud.ui.find(insp_ids[i]),
                   "inspector lines do not overlap");
    }
  }

  const auto* swatch = hud.ui.find(hud.overview_swatch);
  const auto* ov_name = hud.ui.find(hud.overview_name);
  expect_inside(overview, swatch, "flag swatch stays inside the overview");
  expect_inside(overview, ov_name, "country name stays inside the overview");
  expect(swatch && ov_name &&
             swatch->bounds.x + swatch->bounds.width + 4 <= ov_name->bounds.x &&
             ov_name->bounds.y >= swatch->bounds.y &&
             ov_name->bounds.y < swatch->bounds.y + swatch->bounds.height,
         "name sits to the right of the flag swatch");
  expect(swatch && swatch->fill_a == 255, "flag swatch has its own fill");
  const auto* gov = hud.ui.find(hud.overview_gov_label);
  const auto* leader = hud.ui.find(hud.overview_leader_label);
  expect(gov && leader && !gov->visible && !leader->visible,
         "government and leader stay hidden without those fields");

  const gsg::ui::WidgetId left_labels[] = {
      hud.overview_pop_label,      hud.overview_per_label,
      hud.overview_approval_label, hud.overview_debt_label,
      hud.overview_unrest_label,   hud.overview_resources_label};
  const gsg::ui::WidgetId left_values[] = {
      hud.overview_pop_value,      hud.overview_per_value,
      hud.overview_approval_value, hud.overview_debt_value,
      hud.overview_unrest_value,   hud.overview_resources_value};
  const gsg::ui::WidgetId right_labels[] = {
      hud.overview_gdp_label, hud.overview_treasury_label,
      hud.overview_stability_label, hud.overview_army_label,
      hud.overview_upkeep_label};
  const gsg::ui::WidgetId right_values[] = {
      hud.overview_gdp_value, hud.overview_treasury_value,
      hud.overview_stability_value, hud.overview_army_value,
      hud.overview_upkeep_value};
  expect(ov_name && hud.ui.find(left_labels[0]) &&
             hud.ui.find(left_labels[0])->bounds.y ==
                 ov_name->bounds.y + 16,
         "hidden government rows take no space");
  for (std::size_t i = 0; i < std::size(left_labels); ++i) {
    const auto* label = hud.ui.find(left_labels[i]);
    const auto* value = hud.ui.find(left_values[i]);
    expect_inside(overview, label, "overview label stays inside the panel");
    expect_inside(overview, value, "overview value stays inside the panel");
    expect_clear(label, value, "overview label does not overlap its value");
    expect(label && value && label->bounds.y == value->bounds.y,
           "overview label and value share a row");
    if (i > 0) {
      const auto* above = hud.ui.find(left_labels[i - 1]);
      expect(above && label && label->bounds.x == above->bounds.x,
             "overview labels share a column");
      expect(hud.ui.find(left_values[i - 1]) && value &&
                 value->bounds.x == hud.ui.find(left_values[i - 1])->bounds.x,
             "overview values share a column");
      expect_clear(above, label, "overview rows do not overlap");
    }
    if (i < std::size(right_labels)) {
      const auto* right_label = hud.ui.find(right_labels[i]);
      const auto* right_value = hud.ui.find(right_values[i]);
      expect_inside(overview, right_label, "overview right label stays inside");
      expect_inside(overview, right_value, "overview right value stays inside");
      expect(label && right_label && label->bounds.y == right_label->bounds.y,
             "overview pair shares a row");
      expect_clear(value, right_label,
                   "overview value does not run into the next label");
      expect_clear(right_label, right_value,
                   "overview right label does not overlap its value");
      if (i > 0) {
        expect(hud.ui.find(right_labels[0]) && right_label &&
                   right_label->bounds.x == hud.ui.find(right_labels[0])->bounds.x &&
                   right_value && hud.ui.find(right_values[0]) &&
                   right_value->bounds.x == hud.ui.find(right_values[0])->bounds.x,
               "overview right column stays aligned");
      }
    }
  }

  expect_inside(policy, hud.ui.find(hud.policy_title),
                "policy title stays inside the panel");
  expect_inside(policy, hud.ui.find(hud.policy_treasury),
                "policy treasury stays inside the panel");
  expect_clear(hud.ui.find(hud.policy_title), hud.ui.find(hud.policy_treasury),
               "policy title does not run into treasury");
  const gsg::ui::Widget* previous_row = nullptr;
  for (const auto& row : hud.rows) {
    const auto* name = hud.ui.find(row.name);
    const auto* value = hud.ui.find(row.value);
    const auto* minus = hud.ui.find(row.minus);
    const auto* plus = hud.ui.find(row.plus);
    expect_inside(policy, name, "policy name stays inside the panel");
    expect_inside(policy, value, "policy value stays inside the panel");
    expect_inside(policy, minus, "policy minus stays inside the panel");
    expect_inside(policy, plus, "policy plus stays inside the panel");
    expect_clear(name, value, "policy name does not overlap its value");
    expect_clear(value, minus, "policy value does not overlap minus");
    expect_clear(minus, plus, "policy minus does not overlap plus");
    const int minus_text = gsg::text::measure(minus->text).width;
    const int plus_text = gsg::text::measure(plus->text).width;
    expect(minus_text <= minus->bounds.width && plus_text <= plus->bounds.width,
           "policy button text fits the button");
    if (previous_row) {
      expect_clear(previous_row, name, "policy rows do not overlap");
    }
    previous_row = name;
  }

  const gsg::ui::WidgetId diplo_ids[] = {
      hud.diplo_title, hud.diplo_target, hud.diplo_status, hud.sanction_btn,
      hud.lift_btn,    hud.aid_btn,      hud.war_btn,      hud.peace_btn,
      hud.alliance_btn};
  for (const auto id : diplo_ids) {
    expect_inside(diplo, hud.ui.find(id), "diplomacy control stays inside");
  }
  expect(hud.ui.find(hud.war_btn) &&
             hud.ui.find(hud.war_btn)->text == "Declare war" &&
             hud.ui.find(hud.war_btn)->visible,
         "declare war has a fixed label");
  expect(hud.ui.find(hud.peace_btn) &&
             hud.ui.find(hud.peace_btn)->text == "Offer peace" &&
             !hud.ui.find(hud.peace_btn)->visible,
         "offer peace is hidden until at war");
  expect(hud.ui.find(hud.alliance_btn) &&
             hud.ui.find(hud.alliance_btn)->text == "Propose alliance" &&
             hud.ui.find(hud.alliance_btn)->visible,
         "propose alliance has a fixed label");
  expect(hud.ui.find(hud.sanction_btn) &&
             hud.ui.find(hud.sanction_btn)->text == "Impose sanctions" &&
             hud.ui.find(hud.sanction_btn)->visible,
         "impose sanctions has a fixed label");
  expect(hud.ui.find(hud.lift_btn) &&
             hud.ui.find(hud.lift_btn)->text == "Lift sanctions" &&
             !hud.ui.find(hud.lift_btn)->visible,
         "lift sanctions is hidden until sanctions are on");
  expect(hud.ui.find(hud.aid_btn) && hud.ui.find(hud.aid_btn)->text == "Send aid",
         "send aid has a fixed label");
  expect_clear(hud.ui.find(hud.diplo_status), hud.ui.find(hud.war_btn),
               "diplomacy status does not overlap the buttons");
  expect_clear(hud.ui.find(hud.war_btn), hud.ui.find(hud.alliance_btn),
               "diplomacy button rows do not overlap");
  expect_clear(hud.ui.find(hud.alliance_btn), hud.ui.find(hud.sanction_btn),
               "alliance does not overlap sanctions");
  expect_clear(hud.ui.find(hud.sanction_btn), hud.ui.find(hud.aid_btn),
               "sanctions does not overlap send aid");
  for (const auto id : {hud.sanction_btn, hud.aid_btn, hud.war_btn,
                        hud.alliance_btn}) {
    const auto* button = hud.ui.find(id);
    expect(button && button->visible &&
               gsg::text::measure(button->text).width <= button->bounds.width,
           "diplomacy button text fits the button");
  }

  expect(!legend.visible, "legend stays hidden over the globe");
  const auto* legend_panel = hud.ui.find(legend.panel);
  expect(legend_panel && !legend_panel->visible,
         "hidden legend draws no panel");
  gsg::ui::layout_controls_legend(hud.ui, legend, 1280, 720);
  (void)gsg::ui::toggle_controls_legend(hud.ui, legend);
  legend_panel = hud.ui.find(legend.panel);
  expect(legend_panel && legend_panel->bounds.x > min_x,
         "open legend stays clear of the left panels");
  expect(legend_panel && legend_panel->bounds.y > min_y,
         "open legend stays below the top bar");
  expect(legend_panel &&
             legend_panel->bounds.x + legend_panel->bounds.width <= 1280 &&
             legend_panel->bounds.y + legend_panel->bounds.height <= 720,
         "legend stays inside 1280x720");
  expect_clear(legend_panel, inspector, "legend does not cover the inspector");
  expect_clear(legend_panel, policy, "legend does not cover policy");
  expect_clear(legend_panel, diplo, "legend does not cover diplomacy");
  expect_clear(legend_panel, top, "legend does not cover the top bar");
  for (std::size_t i = 0; i < legend.keys.size(); ++i) {
    const auto* key = hud.ui.find(legend.keys[i]);
    const auto* action = hud.ui.find(legend.labels[i]);
    expect_inside(legend_panel, key, "legend key stays inside its panel");
    expect_inside(legend_panel, action, "legend action stays inside its panel");
    expect_clear(key, action, "legend key does not collide with its action");
    expect(key && action && key->bounds.y == action->bounds.y,
           "legend key shares a row only with its action");
    const int gap =
        key && action ? action->bounds.x - (key->bounds.x + key->bounds.width)
                      : 0;
    expect(gap >= 24, "legend key and action have a gap");
    if (i > 0) {
      const auto* above = hud.ui.find(legend.keys[i - 1]);
      expect_clear(above, key, "legend rows do not share a line");
      expect(above && key && above->bounds.y != key->bounds.y,
             "each control has its own row");
    }
  }
  bool mentions_h = false;
  for (const auto& row : gsg::ui::controls_legend_rows()) {
    if (row.key == "H") {
      mentions_h = true;
    }
  }
  expect(mentions_h, "H still shows the legend");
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
  test_point_inside_outside_button();
  test_hover_and_press();
  test_label_size_follows_text();
  test_overlapping_topmost();
  test_controls_legend_toggle();
  test_play_hud_layout();
  test_left_panels_and_legend_at_1280();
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
