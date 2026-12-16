#include "gsg/text/font.hpp"
#include "gsg/text/raster.hpp"
#include "gsg/ui/ui.hpp"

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
  expect(expected.width == 2 * gsg::text::k_glyph_advance,
         "sanity: Hi is two advances");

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

}  // namespace

int main() {
  test_point_inside_outside_button();
  test_hover_and_press();
  test_label_size_follows_text();
  test_overlapping_topmost();

  if (g_failed != 0) {
    std::cerr << g_failed << " assertion(s) failed\n";
    return 1;
  }
  std::cout << "all ui tests passed\n";
  return 0;
}
