#include "gsg/text/font.hpp"
#include "gsg/text/icons.hpp"
#include "gsg/text/raster.hpp"
#include "gsg/ui/controls_legend.hpp"
#include "gsg/ui/play_hud.hpp"
#include "gsg/ui/sim_time.hpp"
#include "gsg/ui/ui.hpp"

#include <algorithm>
#include <iostream>
#include <iterator>
#include <optional>
#include <string>
#include <utility>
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
  gsg::ui::build_controls_legend(ui, legend, /*width=*/1280, /*height=*/720);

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

  // Bottom-right, clear of the left column and of the tab bar.
  expect(panel->bounds.x > 460, "legend panel is right of the page's left column");
  expect(panel->bounds.y > 92, "legend panel is below the tab bar");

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

// The longest text each widget has to hold, as the game sets it after a refresh.
void fill_sample_labels(gsg::ui::PlayHud& hud) {
  using gsg::ui::TextStyle;
  gsg::ui::MeterView meter;
  meter.value = "100%";
  meter.level = 0.5;
  meter.ghost = 0.7;
  meter.mark = 0.9;
  meter.trend = gsg::ui::Trend::UpGood;
  meter.note = "Next: Indispensable supplier";
  const auto fill_card = [&](const gsg::ui::PlayCard& card) {
    for (const auto& tile : card.tiles) {
      gsg::ui::set_tile(hud, tile, "$123,456");
    }
    for (const auto& m : card.meters) {
      gsg::ui::set_meter(hud, m, meter);
    }
  };
  gsg::ui::set_player_badge(hud, "Democratic Republic of the Congo", 120, 230, 150);
  for (std::size_t i = 0; i < hud.top_stats.size(); ++i) {
    gsg::ui::set_top_stat(hud, i, "-$999B", TextStyle::Bad, gsg::ui::Trend::DownBad);
  }
  (void)hud.ui.set_label_text(hud.date_label, "30 September 2026");
  (void)hud.ui.set_label_text(hud.state_label, "Paused");
  (void)hud.ui.set_label_text(hud.country.title, "Democratic Republic of the Congo");
  (void)hud.ui.set_label_text(hud.country_note,
                              "Parliamentary republic, led by A Leader With A Long Name (President)");
  fill_card(hud.country);
  (void)hud.ui.set_label_text(hud.region.title, "Newfoundland and Labrador");
  fill_card(hud.region);
  for (const auto& card : hud.policy_sections) fill_card(card);
  for (const auto& card : hud.military) fill_card(card);
  for (const auto& card : hud.trade) fill_card(card);
  for (const auto& row : hud.rows) {
    (void)hud.ui.set_label_text(row.value, "100%");
  }
  (void)hud.ui.set_label_text(hud.laws.summary,
                              "Political capital 3.4 of 10     Next law in 120 days");
  for (auto& law : hud.laws.rows) {
    (void)hud.ui.set_label_text(law.name, "Strategic Reserves Act");
    (void)hud.ui.set_label_text(law.status, "Costs 3");
  }
  (void)hud.ui.set_label_text(hud.diplo_title, "Democratic Republic of the Congo");
  gsg::ui::set_meter(hud, hud.diplo_stance, meter);
  for (const auto& m : hud.diplo_exhaustion) gsg::ui::set_meter(hud, m, meter);
  gsg::ui::set_diplo_lines(
      hud, {{"Democratic Republic of the Congo threatens Central African Republic over a hostile "
             "border, 42 days left", TextStyle::Warning},
            {"They would refuse peace: it is still defending itself", TextStyle::Muted}});
  (void)hud.ui.set_label_text(hud.diplo_status, "They signed a trade agreement");
}

void layout_at_720(gsg::ui::PlayHud& hud, gsg::ui::PlayTab tab) {
  gsg::ui::set_play_tab(hud, tab);
  gsg::ui::layout_play_hud(hud, 1280, 720);
}

void expect_in_window(const gsg::ui::Widget* w, const std::string& label) {
  expect(w && w->bounds.x >= 0 && w->bounds.y >= 0 && w->bounds.x + w->bounds.width <= 1280 - 12 &&
             w->bounds.y + w->bounds.height <= 720 - 12,
         label);
}

// Everything on a card stays inside it and nothing on it overlaps.
void expect_card(const gsg::ui::PlayHud& hud, const gsg::ui::PlayCard& card,
                 const std::string& name) {
  const auto* panel = widget_of(hud, card.panel);
  expect(shown_widget(hud, card.panel), name + " card is shown");
  expect_in_window(panel, name + " card fits a 1280x720 window");
  expect_inside(panel, widget_of(hud, card.title), name + " title stays inside its card");
  for (std::size_t i = 0; i < card.tiles.size(); ++i) {
    const auto& t = card.tiles[i];
    expect_inside(panel, widget_of(hud, t.value), name + " number stays inside its card");
    expect_inside(panel, widget_of(hud, t.label), name + " caption stays inside its card");
    expect_clear(widget_of(hud, t.value), widget_of(hud, t.label),
                 name + " caption sits clear of its number");
    if (i > 0) {
      expect_clear(widget_of(hud, card.tiles[i - 1].value), widget_of(hud, t.value),
                   name + " numbers do not overlap");
      expect_clear(widget_of(hud, card.tiles[i - 1].label), widget_of(hud, t.label),
                   name + " captions do not overlap");
    }
  }
  for (std::size_t i = 0; i < card.meters.size(); ++i) {
    const auto& m = card.meters[i];
    expect_inside(panel, widget_of(hud, m.bar), name + " bar stays inside its card");
    expect_inside(panel, widget_of(hud, m.value), name + " level stays inside its card");
    expect_clear(widget_of(hud, m.label), widget_of(hud, m.note), name + " note is clear of the name");
    expect_clear(widget_of(hud, m.note), widget_of(hud, m.trend), name + " note is clear of the arrow");
    expect_clear(widget_of(hud, m.trend), widget_of(hud, m.value), name + " arrow is clear of the level");
    expect_clear(widget_of(hud, m.value), widget_of(hud, m.bar), name + " level is clear of the bar");
    if (i > 0) {
      expect_clear(widget_of(hud, card.meters[i - 1].bar), widget_of(hud, m.label),
                   name + " meters do not overlap");
    }
  }
}

void test_top_bar_and_tabs() {
  auto hud = gsg::ui::build_play_hud(1280, 720);
  fill_sample_labels(hud);
  gsg::ui::layout_play_hud(hud, 1280, 720);
  const auto* top = widget_of(hud, hud.top_panel);

  // Left to right: country, key figures, date, state, buttons.
  std::vector<gsg::ui::WidgetId> order = {hud.player_swatch, hud.player_label};
  for (const auto& s : hud.top_stats) {
    order.insert(order.end(), {s.icon, s.value, s.trend});
  }
  order.insert(order.end(), {hud.date_label, hud.state_label, hud.pause_btn, hud.speed_day_btn,
                             hud.speed_week_btn, hud.speed_month_btn, hud.save_btn, hud.menu_btn});
  for (std::size_t i = 0; i < order.size(); ++i) {
    const auto* w = widget_of(hud, order[i]);
    expect_inside(top, w, "top bar item stays inside the bar");
    if (i > 0) {
      const auto* before = widget_of(hud, order[i - 1]);
      expect(before && w && before->bounds.x + before->bounds.width <= w->bounds.x,
             "top bar items run left to right without overlap");
    }
  }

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
  expect(widget_of(hud, hud.tab_buttons[0])->selected && !widget_of(hud, hud.tab_buttons[1])->selected,
         "map tab starts selected");
  expect(gsg::ui::tab_for_button(hud, hud.tab_buttons[3]) ==
             std::optional<gsg::ui::PlayTab>(gsg::ui::PlayTab::Diplomacy),
         "tab button maps to its page");
  expect(!gsg::ui::tab_for_button(hud, hud.save_btn).has_value(), "Save is not a tab");

  // The key figures stay up on every page.
  for (const auto tab : {gsg::ui::PlayTab::Policy, gsg::ui::PlayTab::Military,
                         gsg::ui::PlayTab::Diplomacy, gsg::ui::PlayTab::Trade}) {
    layout_at_720(hud, tab);
    expect(shown_widget(hud, hud.top_stats[0].value) && shown_widget(hud, hud.tab_buttons[0]) &&
               shown_widget(hud, hud.player_label),
           "key figures, tabs and country stay on every page");
    expect(!shown_widget(hud, hud.country.panel), "other pages hide the country card");
  }

  // The milestone tag and the last message share the tab row.
  expect(!shown_widget(hud, hud.notice_panel), "milestone tag hides while empty");
  gsg::ui::set_notice(hud, "United Kingdom became an indispensable supplier");
  (void)hud.ui.set_label_text(hud.message_label, "Saved gsg_save.txt");
  gsg::ui::layout_play_hud(hud, 1280, 720);
  const auto* tag = widget_of(hud, hud.notice_panel);
  expect(shown_widget(hud, hud.notice_panel) && shown_widget(hud, hud.notice_label),
         "milestone tag shows once set");
  expect_in_window(tag, "milestone tag ends inside the window");
  expect_inside(tag, widget_of(hud, hud.notice_label), "milestone text stays inside its tag");
  expect_clear(widget_of(hud, hud.message_label), tag, "last message is clear of the milestone tag");
  expect(shown_widget(hud, hud.message_panel), "the last message has a plate to read it on");
  expect_inside(widget_of(hud, hud.message_panel), widget_of(hud, hud.message_label),
                "last message stays inside its plate");
  expect_clear(widget_of(hud, hud.message_panel), tag, "and the plate is clear of the tag");
  (void)hud.ui.set_label_text(hud.message_label, std::string(300, 'm'));
  gsg::ui::layout_play_hud(hud, 1280, 720);
  expect_clear(widget_of(hud, hud.message_panel), widget_of(hud, hud.notice_panel),
               "a long message is cut before the tag");
  (void)hud.ui.set_label_text(hud.message_label, "");
  gsg::ui::layout_play_hud(hud, 1280, 720);
  expect(!shown_widget(hud, hud.message_panel), "no message, no plate");
  (void)hud.ui.set_label_text(hud.message_label, "Saved gsg_save.txt");
  gsg::ui::layout_play_hud(hud, 1280, 720);
  for (const auto id : hud.tab_buttons) {
    expect_clear(widget_of(hud, id), tag, "milestone tag does not cover a tab");
    expect_clear(widget_of(hud, id), widget_of(hud, hud.message_label),
                 "last message does not cover a tab");
  }
  gsg::ui::set_notice(hud, "");
  expect(!shown_widget(hud, hud.notice_panel), "milestone tag hides again");

  // A question to answer with a key stands in the middle, over the cards.
  expect(!shown_widget(hud, hud.prompt_panel), "no question yet");
  gsg::ui::set_prompt(hud, "Press X again to quit", "This game is not saved");
  gsg::ui::layout_play_hud(hud, 1280, 720);
  const auto* ask = widget_of(hud, hud.prompt_panel);
  expect(shown_widget(hud, hud.prompt_panel) && shown_widget(hud, hud.prompt_title), "the question shows");
  expect_inside(ask, widget_of(hud, hud.prompt_title), "the question is inside its card");
  expect_inside(ask, widget_of(hud, hud.prompt_note), "and so is the line under it");
  expect(ask->bounds.x * 2 + ask->bounds.width >= 1278 && ask->bounds.x * 2 + ask->bounds.width <= 1282,
         "in the middle of the window");
  expect(ask->z > widget_of(hud, hud.decision.panel)->z, "over every card");
  gsg::ui::set_prompt(hud, "", "");
  expect(!shown_widget(hud, hud.prompt_panel) && !shown_widget(hud, hud.prompt_title),
         "and goes again");
}

void test_globe_page() {
  auto hud = gsg::ui::build_play_hud(1280, 720);
  fill_sample_labels(hud);
  layout_at_720(hud, gsg::ui::PlayTab::Globe);
  expect_card(hud, hud.country, "country");
  const auto* country = widget_of(hud, hud.country.panel);
  expect_inside(country, widget_of(hud, hud.country_swatch), "flag swatch stays inside the card");
  expect_inside(country, widget_of(hud, hud.country_note), "government line stays inside the card");
  expect_clear(widget_of(hud, hud.country_swatch), widget_of(hud, hud.country.title),
               "country name sits clear of the swatch");
  expect_clear(widget_of(hud, hud.country_note), widget_of(hud, hud.country.tiles[0].value),
               "government line sits above the numbers");
  expect(!shown_widget(hud, hud.region.panel) && !shown_widget(hud, hud.region.meters[0].bar),
         "region card hides until a region is selected");
  expect(!shown_widget(hud, hud.back_to_player_btn), "no way back while the player's country is up");
  expect(!shown_widget(hud, hud.policy_sections[0].panel) && !shown_widget(hud, hud.diplo_panel) &&
             !shown_widget(hud, hud.military[0].panel) && !shown_widget(hud, hud.trade[0].panel),
         "map page hides the other pages' cards");

  gsg::ui::set_region_card(hud, true);
  gsg::ui::set_back_to_player(hud, true, "Back to Democratic Republic of the Congo");
  gsg::ui::layout_play_hud(hud, 1280, 720);
  expect_card(hud, hud.region, "region");
  expect_clear(country, widget_of(hud, hud.region.panel), "region card is clear of the country card");
  const auto* back = widget_of(hud, hud.back_to_player_btn);
  expect(shown_widget(hud, hud.back_to_player_btn), "way back shows for another country");
  expect_in_window(back, "way back fits a 1280x720 window");
  expect_clear(widget_of(hud, hud.region.panel), back, "way back is clear of the region card");
  expect(back && gsg::text::measure(back->text).width <= back->bounds.width,
         "way back text fits its button");

  layout_at_720(hud, gsg::ui::PlayTab::Policy);
  expect(!shown_widget(hud, hud.region.panel) && !shown_widget(hud, hud.back_to_player_btn),
         "region card hides on other pages");
  layout_at_720(hud, gsg::ui::PlayTab::Globe);
  expect(shown_widget(hud, hud.region.panel), "region card returns with the map page");
}

void test_policy_page() {
  auto hud = gsg::ui::build_play_hud(1280, 720);
  fill_sample_labels(hud);
  for (const auto& why : hud.policy_why) {
    (void)hud.ui.set_label_text(why.lead, "A year:");
    (void)hud.ui.set_label_text(why.causes[0], "-12.5 Too many programs at once");
    (void)hud.ui.set_label_text(why.causes[1], "-10.5 Fading without spending");
  }
  layout_at_720(hud, gsg::ui::PlayTab::Policy);
  expect(hud.policy_sections.size() == 3, "policy page has three cards");
  const gsg::ui::Widget* left = nullptr;
  for (std::size_t k = 0; k < hud.policy_sections.size(); ++k) {
    const auto& card = hud.policy_sections[k];
    expect_card(hud, card, "policy");
    const auto* panel = widget_of(hud, card.panel);
    if (left) {
      expect(panel && left->bounds.x + left->bounds.width <= panel->bounds.x,
             "policy cards run left to right");
    }
    left = panel;
    const gsg::ui::Widget* above = widget_of(hud, card.meters[0].bar);
    const auto& why = hud.policy_why[k];
    for (const auto id : {why.lead, why.causes[0], why.causes[1]}) {
      expect_inside(panel, widget_of(hud, id), "the reasons stay inside their card");
      expect_clear(above, widget_of(hud, id), "the reasons sit under the strength");
    }
    expect_clear(widget_of(hud, why.lead), widget_of(hud, why.causes[0]), "reasons do not overlap");
    expect_clear(widget_of(hud, why.causes[0]), widget_of(hud, why.causes[1]),
                 "reasons do not overlap");
    above = widget_of(hud, why.lead);
    for (std::size_t r = k * 5; r < k * 5 + 5; ++r) {
      const auto& row = hud.rows[r];
      const gsg::ui::WidgetId items[] = {row.name, row.bar, row.value, row.minus, row.plus};
      for (std::size_t i = 0; i < std::size(items); ++i) {
        expect_inside(panel, widget_of(hud, items[i]), "policy row stays inside its card");
        expect_clear(above, widget_of(hud, items[i]), "policy rows do not overlap");
        if (i > 0) {
          expect_clear(widget_of(hud, items[i - 1]), widget_of(hud, items[i]),
                       "policy row items do not overlap");
        }
      }
      expect(widget_of(hud, row.bar)->bounds.width >= 60, "policy bar is long enough to read");
      above = widget_of(hud, row.name);
    }
  }

  const auto* laws = widget_of(hud, hud.laws.panel);
  expect(laws && shown_widget(hud, hud.laws.panel), "policy page shows the Laws card");
  expect_clear(widget_of(hud, hud.policy_sections[0].panel), laws, "Laws card sits under the policy cards");
  expect(laws && hud.page_bottom >= laws->bounds.y + laws->bounds.height &&
             hud.page_end - hud.page_bottom >= 220,
         "the report cards still fit under the Laws card at 720p");
  expect(inside_widget(laws, widget_of(hud, hud.laws.title)) &&
             inside_widget(laws, widget_of(hud, hud.laws.summary)),
         "Laws heading and summary stay inside the card");
  expect_clear(widget_of(hud, hud.laws.title), widget_of(hud, hud.laws.summary),
               "Laws summary is clear of its title");
  for (std::size_t i = 0; i < hud.laws.rows.size(); ++i) {
    const auto& law = hud.laws.rows[i];
    const auto* action = widget_of(hud, law.action);
    expect_inside(laws, widget_of(hud, law.name), "law name stays inside the card");
    expect_inside(laws, action, "law button stays inside the card");
    expect(action && gsg::text::measure("Enact (3)").width <= action->bounds.width &&
               gsg::text::measure("Repeal").width <= action->bounds.width,
           "law button text fits");
    expect_clear(widget_of(hud, law.name), widget_of(hud, law.status), "law status is clear of its name");
    expect_clear(widget_of(hud, law.status), action, "law status is clear of its button");
    if (i % 3 != 0) {
      expect_clear(widget_of(hud, hud.laws.rows[i - 1].action), action, "law rows do not overlap");
    }
  }
}

// Arrows, tones and bar levels follow what the caller sets.
void test_meters_and_trends() {
  auto hud = gsg::ui::build_play_hud(1280, 720);
  const auto& m = hud.country.meters[0];
  gsg::ui::MeterView view;
  view.value = "42%";
  view.level = 0.42;
  view.tone = gsg::ui::TextStyle::Warning;
  view.trend = gsg::ui::Trend::DownBad;
  gsg::ui::set_meter(hud, m, view);
  const auto* bar = widget_of(hud, m.bar);
  const auto* arrow = widget_of(hud, m.trend);
  expect(bar && bar->level == 0.42 && bar->style == gsg::ui::TextStyle::Warning,
         "a meter's bar takes its level and tone");
  expect(widget_of(hud, m.value)->text == "42%", "a meter shows its value");
  expect(arrow && arrow->bounds.height > 0 && arrow->icon == gsg::text::Icon::TrendingDown &&
             arrow->style == gsg::ui::TextStyle::Bad,
         "a bad fall is a red arrow down");
  gsg::ui::set_trend(hud, m.trend, gsg::ui::Trend::DownGood);
  expect(arrow && arrow->style == gsg::ui::TextStyle::Good, "a good fall is green");
  gsg::ui::set_trend(hud, m.trend, gsg::ui::Trend::None);
  gsg::ui::layout_play_hud(hud, 1280, 720);
  expect(arrow && arrow->bounds.height == 0, "no trend draws no arrow");

  const std::string cut = gsg::ui::elide("Democratic Republic of the Congo", 80);
  expect(cut.size() < 32 && cut.ends_with("...") && gsg::text::measure(cut).width <= 80,
         "long text is cut to its width");
  expect(gsg::ui::elide("Chad", 80) == "Chad", "short text is left alone");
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

// Each card heading gets its icon to the left of the title when the icon face
// loads. The title moves right to make room.
void test_section_icons() {
  if (!gsg::text::icon_font_enabled()) {
    std::cout << "skip: card icon layout (icon face not loaded)\n";
    return;
  }
  auto hud = gsg::ui::build_play_hud(1280, 720);
  fill_sample_labels(hud);
  const auto check_page = [&](gsg::ui::PlayTab tab, const std::vector<gsg::ui::PlayCard>& cards) {
    layout_at_720(hud, tab);
    for (const auto& card : cards) {
      const auto* icon = widget_of(hud, card.icon);
      const auto* title = widget_of(hud, card.title);
      expect(shown_widget(hud, card.icon), "card icon is shown");
      expect_inside(widget_of(hud, card.panel), icon, "card icon stays inside its card");
      expect(icon && title && icon->bounds.width > 0 &&
                 icon->bounds.x + icon->bounds.width < title->bounds.x,
             "card title starts after its icon");
    }
  };
  check_page(gsg::ui::PlayTab::Policy, hud.policy_sections);
  check_page(gsg::ui::PlayTab::Military, hud.military);
  check_page(gsg::ui::PlayTab::Trade, hud.trade);
}

void test_diplomacy_page() {
  auto hud = gsg::ui::build_play_hud(1280, 720);
  fill_sample_labels(hud);
  for (const auto& m : hud.diplo_exhaustion) gsg::ui::set_meter_visible(hud, m, true);
  layout_at_720(hud, gsg::ui::PlayTab::Diplomacy);
  const auto* card = widget_of(hud, hud.diplo_panel);
  expect(card && shown_widget(hud, hud.diplo_panel), "diplomacy page shows its card");
  expect_in_window(card, "diplomacy card fits a 1280x720 window");
  expect(card && card->bounds.width <= 1280 / 2, "diplomacy card leaves the globe in view");
  expect(!shown_widget(hud, hud.peace_btn) && !shown_widget(hud, hud.lift_btn),
         "offer peace and lift sanctions stay hidden until they apply");

  const gsg::ui::WidgetId stack[] = {hud.diplo_title, hud.diplo_stance.bar,
                                     hud.diplo_exhaustion[0].bar, hud.diplo_exhaustion[1].bar,
                                     hud.diplo_lines[0], hud.diplo_lines[1], hud.diplo_status,
                                     hud.aid_btn, hud.sanction_btn};
  for (std::size_t i = 0; i < std::size(stack); ++i) {
    expect_inside(card, widget_of(hud, stack[i]), "diplomacy content stays inside the card");
    if (i > 0) {
      const auto* above = widget_of(hud, stack[i - 1]);
      const auto* here = widget_of(hud, stack[i]);
      expect(above && here && above->bounds.y + above->bounds.height <= here->bounds.y,
             "diplomacy content stacks top to bottom");
    }
  }
  const gsg::ui::WidgetId actions[] = {hud.aid_btn, hud.alliance_btn, hud.sanction_btn, hud.war_btn};
  for (std::size_t i = 0; i < std::size(actions); ++i) {
    const auto* button = widget_of(hud, actions[i]);
    expect(shown_widget(hud, actions[i]), "aid, alliance, sanctions and war show");
    expect_inside(card, button, "diplomacy button stays inside the card");
    expect(button && gsg::text::measure(button->text).width <= button->bounds.width,
           "diplomacy button text fits the button");
    if (i > 0) {
      expect_clear(widget_of(hud, actions[i - 1]), button, "diplomacy buttons do not overlap");
    }
  }

  // Lines and meters with nothing to say take no room.
  const int tall = card ? card->bounds.height : 0;
  for (const auto& m : hud.diplo_exhaustion) gsg::ui::set_meter_visible(hud, m, false);
  gsg::ui::set_diplo_lines(hud, {});
  gsg::ui::layout_play_hud(hud, 1280, 720);
  expect(card && card->bounds.height < tall, "diplomacy card shrinks when there is less to say");

  // The peace card at its fullest still fits a 720p window under a full
  // Diplomacy card, and nothing on it overlaps.
  fill_sample_labels(hud);
  for (const auto& m : hud.diplo_exhaustion) gsg::ui::set_meter_visible(hud, m, true);
  gsg::ui::set_peace_card(hud, true);
  for (std::size_t i = 0; i < hud.peace.rows.size(); ++i) {
    gsg::ui::set_peace_row(hud, i, "R" + std::to_string(i),
                           "Provincia Autonoma di Trento e del Lago Maggiore", "They keep",
                           "Give back", i % 2 == 0);
  }
  (void)hud.ui.set_label_text(hud.peace.more_label, "6 to 10 of 12 regions");
  gsg::ui::set_meter_visible(hud, hud.peace.ask, true);
  for (const auto id : {hud.peace.more_label, hud.peace.more_btn, hud.peace.best_btn, hud.peace_btn}) {
    gsg::ui::set_content_visible(hud, id, true);
  }
  layout_at_720(hud, gsg::ui::PlayTab::Diplomacy);
  const auto* peace_panel = widget_of(hud, hud.peace.panel);
  expect(peace_panel && card && peace_panel->bounds.y >= card->bounds.y + card->bounds.height,
         "the peace card sits under the Diplomacy card");
  expect_in_window(peace_panel, "the peace card fits a 1280x720 window");
  for (const auto& row : hud.peace.rows) {
    const auto* name = widget_of(hud, row.name);
    const auto* keep = widget_of(hud, row.keep_btn);
    const auto* back = widget_of(hud, row.back_btn);
    expect_clear(keep, back, "the two choices do not overlap");
    expect(name && keep &&
               name->bounds.x + gsg::text::measure(name->text).width <= keep->bounds.x,
           "a long region name stops before the choices");
  }
  expect_clear(widget_of(hud, hud.peace.best_btn), widget_of(hud, hud.peace_btn),
               "best deal and offer peace do not overlap");
  gsg::ui::set_peace_card(hud, false);
  expect(!shown_widget(hud, hud.peace.panel) && !shown_widget(hud, hud.peace_btn),
         "the peace card hides whole");

  gsg::ui::set_content_visible(hud, hud.peace_btn, true);
  expect(shown_widget(hud, hud.peace_btn), "offer peace shows once the country is at war");
  layout_at_720(hud, gsg::ui::PlayTab::Globe);
  expect(!shown_widget(hud, hud.peace_btn), "diplomacy buttons hide on other pages");
  layout_at_720(hud, gsg::ui::PlayTab::Diplomacy);
  expect(shown_widget(hud, hud.peace_btn), "offer peace returns while it applies");
}

void test_offers_card() {
  auto hud = gsg::ui::build_play_hud(1280, 720);
  layout_at_720(hud, gsg::ui::PlayTab::Diplomacy);
  const auto& card = hud.offers;
  expect(!shown_widget(hud, card.panel), "no offers, no card");
  gsg::ui::set_offers(hud, {{"Canada: trade agreement", "55 days", gsg::ui::TextStyle::Muted},
                            {"Bosnia and Herzegovina: buys your materials", "9 days",
                             gsg::ui::TextStyle::Warning}});
  gsg::ui::layout_play_hud(hud, 1280, 720);
  const auto* panel = widget_of(hud, card.panel);
  expect(shown_widget(hud, card.panel), "offers show on the Diplomacy page");
  expect_in_window(panel, "offers card fits the window");
  expect_clear(widget_of(hud, hud.diplo_panel), panel, "offers sit under the Diplomacy card");
  for (std::size_t i = 0; i < 2; ++i) {
    const auto& row = card.rows[i];
    for (const auto id : {row.swatch, row.text, row.when, row.button}) {
      expect_inside(panel, widget_of(hud, id), "offer row stays inside its card");
    }
    expect_clear(widget_of(hud, row.text), widget_of(hud, row.when), "offer text clears its days");
    expect(gsg::ui::offer_row_for_button(hud, row.button) == i, "a row's button names the row");
  }
  expect(!shown_widget(hud, card.rows[2].button), "unused rows stay hidden");
  expect(widget_of(hud, hud.tab_buttons[3])->text == "Diplomacy (2)", "the tab counts offers");
  layout_at_720(hud, gsg::ui::PlayTab::Globe);
  expect(!shown_widget(hud, card.panel), "offers hide on other pages");
  gsg::ui::set_offers(hud, {});
  expect(widget_of(hud, hud.tab_buttons[3])->text == "Diplomacy", "no offers, no count");
}

void test_decision_card() {
  auto hud = gsg::ui::build_play_hud(1280, 720);
  const auto& d = hud.decision;
  expect(!d.open && !shown_widget(hud, d.panel), "decision card starts closed");
  gsg::ui::DecisionView view;
  view.who = "Canada";
  view.when = "60 days to answer";
  view.title = "Proposes an alliance";
  view.reason = "They want an army like yours on their side";
  view.lines = {{gsg::text::Icon::Shield, "Their army helps deter an attack on you",
                 gsg::ui::TextStyle::Good},
                {gsg::text::Icon::Target, "Your companies may cross their land", gsg::ui::TextStyle::Good}};
  view.note = "Saying no cools relations a little";
  gsg::ui::open_decision(hud, 7, view);
  for (const auto& [w, h] : {std::pair{1024, 640}, std::pair{1280, 720}, std::pair{1920, 1080}}) {
    gsg::ui::layout_play_hud(hud, w, h);
    const auto* panel = widget_of(hud, d.panel);
    expect(shown_widget(hud, d.panel) && d.subject == 7, "decision card opens");
    expect(panel && panel->bounds.x >= 0 && panel->bounds.y >= 0 &&
               (panel->bounds.y + panel->bounds.height) * hud.ui.scale() <= h &&
               (panel->bounds.x + panel->bounds.width) * hud.ui.scale() <= w,
           "decision card fits the window");
    for (const auto id : {d.who, d.when, d.title, d.reason, d.lines[0].text, d.lines[1].text,
                          d.note, d.accept_btn, d.decline_btn, d.later_btn}) {
      expect_inside(panel, widget_of(hud, id), "decision content stays inside the card");
    }
    expect_clear(widget_of(hud, d.note), widget_of(hud, d.accept_btn), "the note clears the buttons");
    const auto& b = panel->bounds;
    const auto px = [&](int v) { return static_cast<int>(v * hud.ui.scale()) + 1; };
    expect(gsg::ui::decision_contains(hud, px(b.x + 5), px(b.y + 5)) &&
               !gsg::ui::decision_contains(hud, px(b.x - 9), px(b.y + 5)),
           "clicks on the card and beside it are told apart");
  }
  expect(!shown_widget(hud, d.lines[2].text), "unused lines stay hidden");
  gsg::ui::close_decision(hud);
  expect(!d.open && !shown_widget(hud, d.panel) && !shown_widget(hud, d.accept_btn),
         "decision card closes");
}

gsg::ui::CrisisCardView sample_crisis() {
  gsg::ui::CrisisCardView v;
  v.title = "Democratic Republic of the Congo threatens Central African Republic";
  v.cause = "You are on hostile terms. Better relations would end it";
  v.defence_label = "Central African Republic's defence";
  v.risk = {"35%", 0.35, -1.0, -1.0, gsg::ui::TextStyle::Bad, gsg::ui::Trend::None,
            "42 days left", gsg::ui::TextStyle::Muted};
  v.defence = {"40%", 0.40, -1.0, -1.0, gsg::ui::TextStyle::Body, gsg::ui::Trend::None,
               "At 100% they back down", gsg::ui::TextStyle::Muted};
  v.actions[0] = {{"Hold talks", "Risk 35% to 23%", gsg::ui::TextStyle::Good,
                   "0.5 political capital", true, false},
                  {"Pay them off", "Risk 35% to 0%", gsg::ui::TextStyle::Good,
                   "$7.6B, costs approval", true, false}};
  v.actions[1] = {{"Mobilise the army", "Risk 35% to 45%", gsg::ui::TextStyle::Bad,
                   "1.0 political capital, $1.5B", true, false},
                  {"Call their bluff", "90% risk of war today", gsg::ui::TextStyle::Bad,
                   "Or they back down for a year", true, true}};
  v.reply = "Your army is ready, but Netherlands is not impressed";
  v.others = {"Croatia threatens Slovenia", "Tanzania threatens Malawi", "Algeria threatens Libya",
              "one too many"};
  return v;
}

void test_crisis_card() {
  auto hud = gsg::ui::build_play_hud(1280, 720);
  fill_sample_labels(hud);
  for (const auto& m : hud.diplo_exhaustion) gsg::ui::set_meter_visible(hud, m, true);
  const auto& card = hud.crisis;
  layout_at_720(hud, gsg::ui::PlayTab::Diplomacy);
  expect(!shown_widget(hud, card.panel), "no crisis card while the world is calm");

  for (const auto& [w, h] : {std::pair{1280, 720}, std::pair{1024, 640}, std::pair{1920, 1080}}) {
    gsg::ui::set_crisis_card(hud, sample_crisis());
    gsg::ui::layout_play_hud(hud, w, h);
    const auto* panel = widget_of(hud, card.panel);
    expect(shown_widget(hud, card.panel), "crisis card shows");
    expect(panel && panel->bounds.x + panel->bounds.width <= hud.ui.to_layout(w) - 12 &&
               panel->bounds.y + panel->bounds.height <= hud.ui.to_layout(h) - 12,
           "crisis card fits the window");
    expect_clear(panel, widget_of(hud, hud.diplo_panel), "crisis card is clear of the other card");
    std::vector<gsg::ui::WidgetId> parts = {card.title, card.cause, card.risk.bar,
                                            card.defence.bar, card.reply, card.others[2]};
    for (const auto& side : card.actions) {
      for (const auto& a : side) {
        parts.insert(parts.end(), {a.button, a.effect, a.cost});
        const auto* b = widget_of(hud, a.button);
        expect(b && gsg::text::measure(b->text).width <= b->bounds.width,
               "crisis button text fits");
        const auto* cost = widget_of(hud, a.cost);
        expect(cost && !cost->text.ends_with("..."), "what an answer costs is never cut");
      }
    }
    for (std::size_t i = 0; i < parts.size(); ++i) {
      expect_inside(panel, widget_of(hud, parts[i]), "crisis content stays inside its card");
      for (std::size_t j = 0; j < i; ++j) {
        expect_clear(widget_of(hud, parts[j]), widget_of(hud, parts[i]),
                     "crisis content does not overlap");
      }
    }
  }

  // A closed answer is a grey name and a reason, not a button.
  auto view = sample_crisis();
  view.actions[0][0].enabled = false;
  view.actions[0][0].cost = "Next round in 12 days";
  view.others.clear();
  gsg::ui::set_crisis_card(hud, view);
  layout_at_720(hud, gsg::ui::PlayTab::Diplomacy);
  expect(!shown_widget(hud, card.actions[0][0].button) &&
             widget_of(hud, card.actions[0][0].effect)->text == "Hold talks",
         "a closed answer is not a button");
  expect(!shown_widget(hud, card.others[0]), "no list without other crises");
  layout_at_720(hud, gsg::ui::PlayTab::Policy);
  expect(!shown_widget(hud, card.panel), "crisis card stays on its page");
  layout_at_720(hud, gsg::ui::PlayTab::Diplomacy);
  gsg::ui::hide_crisis_card(hud);
  expect(!shown_widget(hud, card.panel) && !shown_widget(hud, card.actions[1][1].button),
         "crisis card goes when the crisis does");

  gsg::ui::set_notice(hud, "Netherlands threatens you, 42 days left", gsg::ui::TextStyle::Bad);
  const int red = widget_of(hud, hud.notice_panel)->fill_r;
  expect(gsg::ui::is_notice(hud, hud.notice_label) && !gsg::ui::is_notice(hud, hud.menu_btn),
         "the tag can be clicked");
  gsg::ui::set_notice(hud, "United Kingdom became a trusted borrower");
  expect(widget_of(hud, hud.notice_panel)->fill_r < red, "good news is not red");
}

gsg::ui::TopicCardView sample_topic() {
  using gsg::text::Icon;
  using gsg::ui::TextStyle;
  gsg::ui::TopicCardView v;
  v.country = true;
  v.title = "Democratic Republic of the Congo";
  const gsg::ui::MeterView level{"46%", 0.46, -1.0, 0.6, TextStyle::Body, gsg::ui::Trend::UpGood,
                                 "Their guard keeps you below 44%", TextStyle::Muted};
  v.meters = {{"Your reach", level, false}, {"Their guard", level, false}};
  v.lines = {{Icon::AlertTriangle, "They are preparing a crisis: about 120 days", TextStyle::Bad},
             {Icon::Users, "They have spies in your country", TextStyle::Warning},
             {Icon::Target, "Your agents stole technology from Democratic Republic of the Congo",
              TextStyle::Good}};
  for (const char* name :
       {"Steal technology", "Leak their war plans", "Sabotage industry", "Stir up unrest"}) {
    v.actions.push_back({name, "Works 49%, traced 38%", TextStyle::Warning,
                         "0.5 political capital, $3.2B", true, false});
  }
  v.actions.push_back({"Pull out", "It fades over a year", TextStyle::Body, "Saves $1.6B a year",
                       true, false});
  v.reply = "Your agents in Democratic Republic of the Congo are at work";
  return v;
}

void test_topic_card() {
  using gsg::ui::DiploTopic;
  auto hud = gsg::ui::build_play_hud(1280, 720);
  fill_sample_labels(hud);
  const auto& card = hud.topic_card;
  layout_at_720(hud, gsg::ui::PlayTab::Diplomacy);
  expect(shown_widget(hud, hud.diplo_panel) && !shown_widget(hud, card.panel),
         "the page opens on relations");
  expect(widget_of(hud, hud.topic_buttons[0])->selected, "and the strip says so");
  expect(gsg::ui::topic_for_button(hud, hud.topic_buttons[1]) == DiploTopic::Intelligence &&
             !gsg::ui::topic_for_button(hud, hud.war_btn),
         "each button of the strip opens its topic");

  gsg::ui::set_diplo_topic(hud, DiploTopic::Intelligence);
  gsg::ui::set_topic_card(hud, sample_topic());
  gsg::ui::set_crisis_card(hud, sample_crisis());
  gsg::ui::set_offers(hud, {{"Kiribati: trade agreement", "50 days"}});
  for (const auto& [w, h] : {std::pair{1280, 720}, std::pair{1920, 1080}}) {
    gsg::ui::layout_play_hud(hud, w, h);
    const auto* panel = widget_of(hud, card.panel);
    const auto* offers = widget_of(hud, hud.offers.panel);
    expect(shown_widget(hud, card.panel) && !shown_widget(hud, hud.diplo_panel) &&
               !shown_widget(hud, hud.war_btn),
           "one topic at a time");
    expect(offers && offers->bounds.y + offers->bounds.height <= hud.ui.to_layout(h) - 12,
           "the topic card and the offers under it fit the window");
    expect_clear(panel, widget_of(hud, hud.crisis.panel), "topic card is clear of the crisis");
    expect_clear(panel, offers, "topic card is clear of the offers");
    for (const auto id : hud.topic_buttons) {
      const auto* b = widget_of(hud, id);
      expect_clear(panel, b, "topic card is clear of the strip");
      expect(b && gsg::text::measure(b->text).width + 40 <= b->bounds.width,
             "topic names fit their buttons");
    }
    std::vector<gsg::ui::WidgetId> parts = {card.title, card.meters[0].bar, card.meters[1].bar,
                                            card.reply};
    for (std::size_t i = 0; i < 3; ++i) parts.push_back(card.lines[i].text);
    for (std::size_t i = 0; i < 5; ++i) {
      const auto& a = card.actions[i];
      parts.insert(parts.end(), {a.button, a.effect, a.cost});
      expect(!widget_of(hud, a.cost)->text.ends_with("..."), "what an action costs is never cut");
    }
    for (std::size_t i = 0; i < parts.size(); ++i) {
      expect_inside(panel, widget_of(hud, parts[i]), "topic content stays inside its card");
      for (std::size_t j = 0; j < i; ++j) {
        expect_clear(widget_of(hud, parts[j]), widget_of(hud, parts[i]),
                     "topic content does not overlap");
      }
    }
  }
  expect(!shown_widget(hud, card.actions[5].button) && !shown_widget(hud, card.meters[2].bar),
         "unused parts stay hidden");
  expect(gsg::ui::topic_action_for_button(hud, card.actions[3].button) == 3u,
         "a button knows its action");
  layout_at_720(hud, gsg::ui::PlayTab::Trade);
  expect(!shown_widget(hud, card.panel) && !shown_widget(hud, hud.topic_buttons[0]),
         "topics stay on their page");
  layout_at_720(hud, gsg::ui::PlayTab::Diplomacy);
  gsg::ui::set_diplo_topic(hud, DiploTopic::Relations);
  expect(shown_widget(hud, hud.war_btn) && !shown_widget(hud, card.actions[0].button),
         "and back");
}

/// The fullest council card: the seats, four meters, two lines, three actions.
gsg::ui::TopicCardView sample_council() {
  using gsg::ui::TextStyle;
  gsg::ui::TopicCardView v = sample_topic();
  const gsg::ui::MeterView votes{"11, needs 9", 0.73, -1.0, 0.6, TextStyle::Body,
                                 gsg::ui::Trend::None, "United Kingdom vetoes it", TextStyle::Bad};
  v.seats_head = "How they would vote to condemn them";
  for (std::size_t i = 0; i < gsg::ui::k_council_seats; ++i) {
    v.seats.push_back({"MMM", i % 3 == 0   ? TextStyle::Good
                              : i % 3 == 1 ? TextStyle::Bad
                                           : TextStyle::Body});
  }
  v.meters = {{"Case against them", votes, false},
              {"Condemn them", votes, false},
              {"Sanctions", votes, false},
              {"A mandate for war", votes, false}};
  v.lines.resize(2);
  v.actions.resize(3);
  return v;
}

void test_council_seats() {
  auto hud = gsg::ui::build_play_hud(1280, 720);
  fill_sample_labels(hud);
  const auto& card = hud.topic_card;
  layout_at_720(hud, gsg::ui::PlayTab::Diplomacy);
  gsg::ui::set_diplo_topic(hud, gsg::ui::DiploTopic::Bodies);
  gsg::ui::set_topic_card(hud, sample_council());
  gsg::ui::set_crisis_card(hud, sample_crisis());
  gsg::ui::set_offers(hud, {{"Kiribati: trade agreement", "50 days"}});
  gsg::ui::layout_play_hud(hud, 1280, 720);
  const auto* offers = widget_of(hud, hud.offers.panel);
  expect(offers->bounds.y + offers->bounds.height <= hud.ui.to_layout(720) - 12,
         "the council card and the offers under it fit the window");
  for (std::size_t i = 0; i < card.seats.size(); ++i) {
    const auto* tile = widget_of(hud, card.seats[i].tile);
    expect(shown_widget(hud, card.seats[i].tile) && shown_widget(hud, card.seats[i].text),
           "every seat shows");
    expect_inside(widget_of(hud, card.panel), tile, "a seat stays inside the card");
    expect_inside(tile, widget_of(hud, card.seats[i].text), "its country fits the tile");
    expect_clear(tile, widget_of(hud, card.meters[0].label), "seats are clear of the meters");
    expect_clear(tile, widget_of(hud, card.seats_head), "and of the line above them");
    for (std::size_t j = 0; j < i; ++j) {
      expect_clear(widget_of(hud, card.seats[j].tile), tile, "seats do not overlap");
    }
  }
  expect(widget_of(hud, card.seats[0].tile)->bounds.y < widget_of(hud, card.seats[5].tile)->bounds.y,
         "the permanent seats have their own row");
  gsg::ui::set_topic_card(hud, sample_topic());
  expect(!shown_widget(hud, card.seats[0].tile) && !shown_widget(hud, card.seats_head),
         "other topics have no seats");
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

void test_company_list() {
  auto hud = gsg::ui::build_play_hud(1280, 720);
  gsg::ui::set_play_tab(hud, gsg::ui::PlayTab::Military);
  gsg::ui::layout_play_hud(hud, 1280, 720);
  expect(!shown_widget(hud, hud.roster.panel), "no company list without companies");
  const int without = hud.page_bottom;
  std::vector<gsg::ui::RosterEntry> rows(10);
  for (auto& row : rows) {
    row.name = "12th Mechanized Infantry of the Northern Border Guard";
    row.tier = "Veteran";
    row.place = "Provence-Alpes-Cote d'Azur";
  }
  gsg::ui::set_roster(hud, rows, "2 more on the map");
  gsg::ui::layout_play_hud(hud, 1280, 720);
  expect(hud.roster.shown == gsg::ui::k_roster_rows, "a full list shows");
  expect(shown_widget(hud, hud.roster.rows.back().name), "with its last row");
  expect(hud.page_bottom > without, "and makes room for itself");
  const auto right = [&](gsg::ui::WidgetId id) {
    const auto* w = hud.ui.find(id);
    return w->bounds.x + w->bounds.width;
  };
  for (const auto& row : hud.roster.rows) {
    expect(right(row.name) <= hud.ui.find(row.tier)->bounds.x, "the name ends before the tier");
    expect(right(row.bar) <= hud.ui.find(row.place)->bounds.x, "the bar ends before the place");
    expect(right(row.place) <= right(hud.roster.panel), "the place stays on the card");
  }
  rows.resize(1);
  gsg::ui::set_roster(hud, rows, "");
  expect(!shown_widget(hud, hud.roster.rows[1].bar), "unused rows are hidden");
}

void test_military_and_trade_pages() {
  auto hud = gsg::ui::build_play_hud(1280, 720);
  fill_sample_labels(hud);
  for (const auto tab : {gsg::ui::PlayTab::Military, gsg::ui::PlayTab::Trade}) {
    layout_at_720(hud, tab);
    const auto& cards = tab == gsg::ui::PlayTab::Military ? hud.military : hud.trade;
    expect(cards.size() == (tab == gsg::ui::PlayTab::Military ? 2u : 1u), "page has its cards");
    for (std::size_t i = 0; i < cards.size(); ++i) {
      expect_card(hud, cards[i], tab == gsg::ui::PlayTab::Military ? "military" : "trade");
      if (i > 0) {
        expect_clear(widget_of(hud, cards[i - 1].panel), widget_of(hud, cards[i].panel),
                     "cards on a page do not overlap");
      }
    }
    expect(!shown_widget(hud, hud.policy_sections[0].panel) && !shown_widget(hud, hud.country.panel),
           "page hides the other pages' cards");
  }
}

/// A Market page as full as it gets, with long names.
gsg::ui::MarketView full_market(std::size_t items) {
  gsg::ui::MarketView view;
  for (std::size_t i = 0; i < items; ++i) {
    view.items.push_back({gsg::text::Icon::Tank, "Self-propelled artillery", "You have 1,240",
                          gsg::ui::TextStyle::Muted, "$12.4B",
                          "from Democratic Republic of the Congo"});
  }
  view.title = "Self-propelled artillery";
  view.note = "Hits hard from far away and keeps up with the tanks it covers";
  for (std::size_t i = 0; i < gsg::ui::k_market_rows; ++i) {
    gsg::ui::MarketRowView row;
    row.who = "Democratic Republic of the Congo";
    row.what = "Partner, 120 men, 180 days";
    if (i % 2 == 0) {
      row.price = "$12.4B";
      row.action = "Hire";
    } else {
      row.reason = "You are fighting their friend";
    }
    view.rows.push_back(row);
  }
  view.more = "1 to 8 of 24";
  for (std::size_t i = 0; i < gsg::ui::k_market_deals; ++i) {
    view.deals.push_back({gsg::text::Icon::Squad, gsg::ui::TextStyle::Accent,
                          "3rd Mechanized Company, from Democratic Republic of the Congo",
                          "180 days", "Send home"});
  }
  return view;
}

void test_market_page() {
  auto hud = gsg::ui::build_play_hud(1280, 720);
  fill_sample_labels(hud);
  const auto& page = hud.market;
  using What = gsg::ui::MarketClick::What;
  for (const std::size_t items : {std::size_t{1}, std::size_t{3}, std::size_t{6},
                                  gsg::ui::k_market_items}) {
    gsg::ui::set_market(hud, full_market(items));
    layout_at_720(hud, gsg::ui::PlayTab::Trade);
    const auto* counter = widget_of(hud, page.counter);
    const auto* deals = widget_of(hud, page.deals_panel);
    expect_in_window(counter, "market counter fits a 1280x720 window");
    expect_in_window(deals, "agreed deals fit a 1280x720 window");
    expect_clear(counter, deals, "agreed deals sit under the counter");
    expect_clear(widget_of(hud, hud.trade[0].panel), deals, "trade figures sit beside the deals");
    for (const auto id : page.aisles) {
      expect_in_window(widget_of(hud, id), "aisles fit the window");
      expect_clear(widget_of(hud, id), widget_of(hud, page.buy_btn), "aisles are clear of Buy");
    }
    for (std::size_t i = 0; i < page.items.size(); ++i) {
      const auto& item = page.items[i];
      const auto* card = widget_of(hud, item.button);
      expect(shown_widget(hud, item.button) == (i < items), "only cards with something show");
      if (i >= items) continue;
      expect_clear(card, counter, "shelf is clear of the counter");
      const gsg::ui::WidgetId stack[] = {item.name, item.have, item.price, item.from};
      for (std::size_t k = 0; k < std::size(stack); ++k) {
        expect_inside(card, widget_of(hud, stack[k]), "card text stays inside its card");
        expect_clear(widget_of(hud, item.icon), widget_of(hud, stack[k]), "card text is clear of the icon");
        if (k > 0) {
          expect_clear(widget_of(hud, stack[k - 1]), widget_of(hud, stack[k]),
                       "card lines do not overlap");
        }
      }
      if (i > 0) {
        expect_clear(widget_of(hud, page.items[i - 1].button), card, "cards do not overlap");
      }
      // The text on a card does not take the click from it.
      const auto& name = widget_of(hud, item.name)->bounds;
      const auto hit = hud.ui.hit_test(name.x + 2, name.y + 2);
      const auto click = hit ? gsg::ui::market_click(hud, *hit) : std::nullopt;
      expect(click && click->what == What::Item && click->index == i, "a card is one button");
    }
    for (const auto& row : page.rows) {
      const bool open = shown_widget(hud, row.button);
      expect(open != shown_widget(hud, row.reason), "a row has a button or the reason it is closed");
      const auto* last = widget_of(hud, open ? row.price : row.lock);
      const auto* end = widget_of(hud, open ? row.button : row.reason);
      expect_inside(counter, end, "rows stay inside the counter");
      expect_clear(widget_of(hud, row.who), widget_of(hud, row.what), "who and what are apart");
      expect_clear(widget_of(hud, row.what), last, "what is clear of the price");
      expect_clear(last, end, "price is clear of the button");
      expect_clear(end, widget_of(hud, page.more_btn), "rows are clear of More");
    }
    for (const auto& deal : page.deals) {
      expect_inside(deals, widget_of(hud, deal.button), "deals stay inside their card");
      expect_clear(widget_of(hud, deal.text), widget_of(hud, deal.when), "deal text is clear of its days");
      expect_clear(widget_of(hud, deal.when), widget_of(hud, deal.button), "days are clear of the button");
    }
  }

  auto view = full_market(2);
  view.rows.clear();
  view.more.clear();
  view.deals.clear();
  view.none = "Nobody is selling";
  gsg::ui::set_market(hud, view);
  layout_at_720(hud, gsg::ui::PlayTab::Trade);
  expect(!shown_widget(hud, page.rows[0].button) && !shown_widget(hud, page.more_btn) &&
             !shown_widget(hud, page.deals[0].text),
         "an empty counter shows no rows");
  expect(widget_of(hud, page.none)->text == "Nobody is selling", "and says why");
  layout_at_720(hud, gsg::ui::PlayTab::Policy);
  expect(!shown_widget(hud, page.counter) && !shown_widget(hud, page.items[0].button),
         "the market stays on its own page");
}

void test_window_scale() {
  using gsg::ui::scale_for_window;
  expect(scale_for_window(1024, 640) == 1.0 && scale_for_window(1280, 720) == 1.0,
         "small windows draw at full size");
  expect(scale_for_window(1600, 900) == 1.25 && scale_for_window(1920, 1080) == 1.5 &&
             scale_for_window(3840, 2160) == 3.0,
         "the page grows with the window");
  expect(scale_for_window(3840, 720) == 1.0, "the shorter side decides");

  // At 1080p the page is laid out as at 720p, and clicks land where the
  // larger button is drawn.
  auto hud = gsg::ui::build_play_hud(1280, 720);
  const auto small = widget_of(hud, hud.save_btn)->bounds;
  gsg::ui::layout_play_hud(hud, 1920, 1080);
  const auto large = widget_of(hud, hud.save_btn)->bounds;
  expect(large.x == small.x && large.y == small.y, "layout is the same at both sizes");
  const auto hit = hud.ui.hit_test(static_cast<int>((small.x + small.width / 2) * 1.5),
                                   static_cast<int>((small.y + small.height / 2) * 1.5));
  expect(hit && *hit == hud.save_btn, "a click on the drawn button hits it");
}

void test_hidden_parts_close_up() {
  auto hud = gsg::ui::build_play_hud(1280, 720);
  const auto& card = hud.country;
  const int tall = widget_of(hud, card.panel)->bounds.height;
  const auto third = widget_of(hud, card.tiles[2].value)->bounds;
  gsg::ui::set_tile_visible(hud, card.tiles[2], false);
  gsg::ui::set_tile_visible(hud, card.tiles[4], false);
  gsg::ui::set_meter_visible(hud, card.meters[0], false);
  gsg::ui::layout_play_hud(hud, 1280, 720);
  expect(!shown_widget(hud, card.tiles[2].value), "a hidden tile is not drawn");
  const auto moved = widget_of(hud, card.tiles[3].value)->bounds;
  expect(moved.x == third.x && moved.y == third.y, "the next tile takes its place");
  expect(widget_of(hud, card.panel)->bounds.height < tall, "the card shrinks with it");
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
  std::vector<gsg::ui::WidgetId> cards = {hud.country.panel, hud.region.panel, hud.diplo_panel};
  for (const auto& sec : hud.policy_sections) {
    cards.push_back(sec.panel);
  }
  for (const auto& sec : hud.military) {
    cards.push_back(sec.panel);
  }
  for (const auto& sec : hud.trade) {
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
  test_top_bar_and_tabs();
  test_globe_page();
  test_policy_page();
  test_meters_and_trends();
  test_title_label_size();
  test_section_icons();
  test_diplomacy_page();
  test_offers_card();
  test_decision_card();
  test_crisis_card();
  test_topic_card();
  test_council_seats();
  test_country_menu();
  test_company_list();
  test_military_and_trade_pages();
  test_market_page();
  test_window_scale();
  test_hidden_parts_close_up();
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

void test_sim_time_days_worked_out_elsewhere() {
  gsg::ui::SimTimeController sim(gsg::CalendarDate{2000, 1, 1});
  expect(!sim.day_due(5.0), "no day is owed while paused");
  sim.resume();
  sim.set_speed_days_per_second(gsg::ui::SimTimeController::k_speed_month);
  expect(!sim.day_due(0.02), "20 ms at 30d/s is not a day yet");
  expect(sim.day_due(0.02), "40 ms at 30d/s is");
  expect(sim.clock().day_index() == 0, "the clock waits for the day to be done");
  sim.finish_day();
  expect(sim.clock().day_index() == 1, "then moves on");
  expect(!sim.day_due(0.0), "and the day is paid for");

  // Three seconds behind: the arrears are dropped, not worked off in a burst.
  int days = 0;
  bool due = sim.day_due(3.0);
  while (due && days < 100) {
    sim.finish_day();
    ++days;
    due = sim.day_due(0.0);
  }
  expect(days == 2, "at most two days are owed at once");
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
  test_sim_time_days_worked_out_elsewhere();
  test_sim_time_speed_cycle_and_toggle();

  if (g_failed != 0) {
    std::cerr << g_failed << " assertion(s) failed\n";
    return 1;
  }
  std::cout << "all ui tests passed\n";
  return 0;
}
