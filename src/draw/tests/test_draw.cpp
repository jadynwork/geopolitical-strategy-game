#include "gsg/draw/image.hpp"
#include "gsg/draw/paint.hpp"
#include "gsg/draw/ppm.hpp"
#include "gsg/text/raster.hpp"
#include "gsg/ui/play_hud.hpp"
#include "gsg/ui/ui.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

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

void test_clear_color() {
  gsg::draw::Image img(4, 3);
  const gsg::draw::Rgba c{10, 20, 30, 255};
  img.clear(c);
  bool all = true;
  for (int y = 0; y < 3; ++y) {
    for (int x = 0; x < 4; ++x) {
      all = all && (img.get(x, y) == c);
    }
  }
  expect(all, "clear fills every pixel");
}

void test_fill_rect_bounds_and_clip() {
  gsg::draw::Image img(8, 8, gsg::draw::Rgba{0, 0, 0, 255});
  const gsg::draw::Rgba red{255, 0, 0, 255};
  img.fill_rect(2, 2, 3, 2, red);

  expect(img.get(2, 2) == red, "rect top-left filled");
  expect(img.get(4, 3) == red, "rect bottom-right filled");
  expect(img.get(1, 2) != red, "left of rect unchanged");
  expect(img.get(5, 2) != red, "right of rect unchanged");
  expect(img.get(2, 4) != red, "below rect unchanged");

  // Clip at edges: oversized rect must not write outside or crash.
  img.fill_rect(-4, -4, 6, 6, red);
  expect(img.get(0, 0) == red, "clipped rect paints in-bounds corner");
  expect(img.get(1, 1) == red, "clipped rect paints inside overlap");

  gsg::draw::Image edge(4, 4, gsg::draw::Rgba{1, 2, 3, 255});
  edge.fill_rect(3, 3, 10, 10, red);
  expect(edge.get(3, 3) == red, "clip at bottom-right pixel");
  expect(edge.get(2, 3) != red, "pixel left of clipped fill stays");
  int outside_changed = 0;
  // Conceptual: only in-bounds indices exist; size stays 4x4.
  expect(edge.width() == 4 && edge.height() == 4, "image size unchanged");
  (void)outside_changed;
}

/// Whether `image` shows `larger` from (pad, pad) on.
bool is_part_of(const gsg::draw::Image& image, const gsg::draw::Image& larger, int pad) {
  for (int y = 0; y < image.height(); ++y) {
    for (int x = 0; x < image.width(); ++x) {
      if (image.get(x, y) != larger.get(x + pad, y + pad)) {
        return false;
      }
    }
  }
  return true;
}

/// Shapes and text that hang over an edge of the image, or miss it, look just
/// as on a larger image that holds all of them.
void test_what_hangs_over_the_edge() {
  constexpr int w = 13;
  constexpr int h = 9;
  constexpr int pad = 20;
  const gsg::draw::Rgba back{10, 20, 30, 40};
  const gsg::draw::Rgba ink{200, 101, 50, 128};
  // Every strength, from none to full.
  constexpr int cover_w = 16;
  constexpr int cover_h = 16;
  std::vector<std::uint8_t> cover;
  for (int i = 0; i < cover_w * cover_h; ++i) {
    cover.push_back(static_cast<std::uint8_t>(i * 7));
  }
  bool rects = true;
  bool texts = true;
  for (int y = -17; y <= h + 1; ++y) {
    for (int x = -17; x <= w + 1; ++x) {
      gsg::draw::Image image(w, h, back);
      gsg::draw::Image larger(w + 2 * pad, h + 2 * pad, back);
      image.fill_rect(x, y, 7, 5, ink);
      larger.fill_rect(x + pad, y + pad, 7, 5, ink);
      rects = rects && is_part_of(image, larger, pad);
      image.blit_coverage(x, y, cover_w, cover_h, cover.data(), ink);
      larger.blit_coverage(x + pad, y + pad, cover_w, cover_h, cover.data(), ink);
      texts = texts && is_part_of(image, larger, pad);
    }
  }
  expect(rects, "a rect over the edge is cut off there");
  expect(texts, "text over the edge is cut off there");

  gsg::draw::Image image(w, h, back);
  image.fill_rect(4, 4, 0, 3, ink);
  image.fill_rect(4, 4, 3, -1, ink);
  image.fill_rect(w, 0, 5, 5, ink);
  image.fill_rect(0, -5, 5, 5, ink);
  expect(is_part_of(image, gsg::draw::Image(w, h, back), 0), "rects without a pixel draw nothing");
  image.blit_coverage(0, 0, 3, 1, std::array<std::uint8_t, 3>{0, 255, 51}.data(), ink);
  expect(image.get(0, 0) == back, "no coverage leaves the pixel as it is");
  expect(image.get(1, 0) == gsg::draw::Rgba{200, 101, 50, 255}, "full coverage sets the colour");
  expect(image.get(2, 0) == gsg::draw::Rgba{48, 36, 34, 255}, "a fifth of it mixes in a fifth");
}

void test_text_drawing_changes_pixels() {
  gsg::draw::Image img(40, 12, gsg::draw::Rgba{0, 0, 0, 255});
  gsg::text::CoverageBuffer cov(40, 12, 0);
  gsg::text::rasterize("A", cov, 0, 0, 255);
  img.blit_coverage(0, 0, cov.width, cov.height, cov.pixels.data(),
                    gsg::draw::Rgba{255, 255, 255, 255});

  int changed = 0;
  for (int y = 0; y < img.height(); ++y) {
    for (int x = 0; x < img.width(); ++x) {
      if (img.get(x, y) != gsg::draw::Rgba{0, 0, 0, 255}) {
        ++changed;
      }
    }
  }
  expect(changed > 0, "text blit changes pixels");
}

void test_controls_legend_scene_paints() {
  gsg::draw::Image shown(320, 200);
  gsg::draw::Image hidden(320, 200);
  gsg::draw::UiTheme theme{};
  theme.panel = {28, 32, 38, 255};
  theme.label = {230, 230, 230, 255};
  theme.background = {12, 14, 18, 255};

  gsg::draw::paint_controls_legend_scene(shown, /*legend_visible=*/true, theme);
  gsg::draw::paint_controls_legend_scene(hidden, /*legend_visible=*/false,
                                         theme);

  expect(shown.get(10, 10) == theme.panel, "status panel paints top-left");
  const int sx = shown.width() - 20;
  const int sy = shown.height() - 40;
  expect(shown.get(sx, sy) == theme.panel, "legend panel paints when shown");
  expect(hidden.get(sx, sy) == theme.background,
         "hidden legend does not cover the corner");
  expect(hidden.get(hidden.width() - 12, hidden.height() - 12) ==
             theme.background,
         "hidden legend leaves the corner clear");
  expect(shown.bytes() != hidden.bytes(),
         "show vs hide legend changes the framebuffer");
}

void test_button_states_differ() {
  auto paint_button = [](gsg::ui::PointerInput pointer) {
    gsg::draw::Image img(80, 40);
    gsg::draw::UiTheme theme{};
    img.clear(theme.background);
    gsg::ui::Ui ui;
    (void)ui.add_button({10, 10, 40, 16}, "Go", 0);
    ui.update(pointer);
    gsg::draw::paint_ui(img, ui, theme);
    return img;
  };

  gsg::ui::PointerInput normal{};
  normal.x = -1;
  normal.y = -1;
  normal.primary_down = false;

  gsg::ui::PointerInput hover{};
  hover.x = 12;
  hover.y = 12;
  hover.primary_down = false;

  gsg::ui::PointerInput pressed = hover;
  pressed.primary_down = true;

  const auto n = paint_button(normal);
  const auto h = paint_button(hover);
  const auto p = paint_button(pressed);

  const auto sample = [](const gsg::draw::Image& img) {
    return img.get(12, 12);  // inside button face
  };

  expect(sample(n) != sample(h), "hover color differs from normal");
  expect(sample(h) != sample(p), "pressed color differs from hover");
  expect(sample(n) != sample(p), "pressed color differs from normal");

  expect(sample(n) == gsg::draw::UiTheme{}.button_normal,
         "normal uses button_normal");
  expect(sample(h) == gsg::draw::UiTheme{}.button_hover,
         "hover uses button_hover");
  expect(sample(p) == gsg::draw::UiTheme{}.button_pressed,
         "pressed uses button_pressed");
  expect(n.get(10, 12) == gsg::draw::UiTheme{}.button_edge,
         "normal button has a quiet edge");
  expect(h.get(10, 12) == gsg::draw::UiTheme{}.button_edge_hover,
         "hover uses a lighter edge");
  expect(n.get(10, 12) != h.get(10, 12), "hover edge differs from normal");

  gsg::draw::Image selected(80, 40);
  selected.clear(gsg::draw::UiTheme{}.background);
  gsg::ui::Ui ui;
  const auto id = ui.add_button({10, 10, 40, 16}, "Go", 0);
  if (auto* button = ui.find(id)) {
    button->selected = true;
  }
  gsg::draw::paint_ui(selected, ui, {});
  expect(selected.get(12, 12) == gsg::draw::UiTheme{}.button_selected,
         "selected uses button_selected");
  expect(selected.get(12, 12) != sample(h), "selected color differs from hover");
  expect(selected.get(10, 12) == gsg::draw::UiTheme{}.button_edge_selected,
         "selected button has a gold edge");
}

void test_play_hud_paints_readable_panels() {
  const auto hud = gsg::ui::build_play_hud(1280, 720);
  gsg::draw::Image image(1280, 720);
  image.clear({8, 12, 18, 255});
  gsg::draw::UiTheme theme{};
  theme.panel = {18, 32, 46, 255};
  theme.panel_edge = {48, 78, 102, 255};
  theme.label = {214, 224, 230, 255};
  theme.button_normal = {36, 64, 84, 255};
  theme.button_text = {232, 238, 242, 255};
  gsg::draw::paint_ui(image, hud.ui, theme);

  const auto* panel = hud.ui.find(hud.country.panel);
  const auto* title = hud.ui.find(hud.country.meters.front().label);
  expect(panel && title, "country card widgets exist for paint");
  if (!panel || !title) {
    return;
  }
  expect(image.get(panel->bounds.x, panel->bounds.y) == theme.panel_edge,
         "panel edge is the softer outline");
  expect(image.get(panel->bounds.x + 4, panel->bounds.y + 4) == theme.panel,
         "card interior is the panel fill");

  bool found_ink = false;
  const int x1 = title->bounds.x + title->bounds.width;
  const int y1 = title->bounds.y + title->bounds.height;
  for (int y = title->bounds.y; y < y1 && !found_ink; ++y) {
    for (int x = title->bounds.x; x < x1; ++x) {
      const auto px = image.get(x, y);
      if (px.g >= 180 && px.b >= 180) {
        found_ink = true;
      }
    }
  }
  expect(found_ink, "card text paints bright on the panel");
}

void test_bars() {
  const gsg::draw::UiTheme theme{};
  gsg::draw::Image image(120, 40);
  image.clear(theme.background);
  gsg::ui::Ui ui;
  const auto id = ui.add_bar({10, 10, 100, 8});
  auto* bar = ui.find(id);
  expect(bar != nullptr, "bar exists");
  if (!bar) {
    return;
  }
  bar->level = 0.4;
  bar->ghost = 0.6;
  bar->mark = 0.8;
  gsg::draw::paint_ui(image, ui, theme);
  expect(image.get(20, 14) == theme.bar, "bar is filled up to its level");
  expect(image.get(60, 14) != theme.bar && image.get(60, 14) != theme.bar_track,
         "where the level is heading is a paler part");
  expect(image.get(80, 14) == theme.bar_track, "the rest is the empty track");
  expect(image.get(90, 9) == theme.label_heading, "the milestone is a tick across the bar");

  // From the middle out: a negative level fills to the left.
  bar->centered = true;
  bar->level = -0.5;
  bar->style = gsg::ui::TextStyle::Bad;
  image.clear(theme.background);
  gsg::draw::paint_ui(image, ui, theme);
  expect(image.get(45, 14) == theme.label_bad && image.get(20, 14) == theme.bar_track &&
             image.get(90, 14) == theme.bar_track,
         "a centred bar fills from the middle");

  // On a large window everything is drawn at the page's scale.
  gsg::draw::Image large(240, 80);
  large.clear(theme.background);
  bar->centered = false;
  bar->level = 0.4;
  bar->ghost = -1.0;
  bar->mark = -1.0;
  bar->style = gsg::ui::TextStyle::Body;
  ui.set_scale(2.0);
  gsg::draw::paint_ui(large, ui, theme);
  expect(large.get(98, 34) == theme.bar && large.get(102, 34) == theme.bar_track &&
             large.get(218, 34) == theme.bar_track && large.get(222, 34) == theme.background,
         "bars scale with the page");
}

void test_ppm_roundtrip() {
  gsg::draw::Image img(3, 2);
  img.set(0, 0, {255, 0, 0, 255});
  img.set(1, 0, {0, 255, 0, 255});
  img.set(2, 0, {0, 0, 255, 255});
  img.set(0, 1, {1, 2, 3, 255});
  img.set(1, 1, {4, 5, 6, 255});
  img.set(2, 1, {7, 8, 9, 255});

  const fs::path path =
      fs::temp_directory_path() / "gsg_draw_test.ppm";
  expect(gsg::draw::write_ppm(img, path.string()), "write_ppm succeeds");

  gsg::draw::Image loaded;
  expect(gsg::draw::read_ppm(path.string(), loaded), "read_ppm succeeds");
  expect(loaded.width() == 3 && loaded.height() == 2, "ppm size matches");
  expect(loaded.get(0, 0) == gsg::draw::Rgba{255, 0, 0, 255}, "ppm rgb 0,0");
  expect(loaded.get(2, 1) == gsg::draw::Rgba{7, 8, 9, 255}, "ppm rgb 2,1");
}

}  // namespace

int main() {
  test_clear_color();
  test_fill_rect_bounds_and_clip();
  test_what_hangs_over_the_edge();
  test_text_drawing_changes_pixels();
  test_controls_legend_scene_paints();
  test_button_states_differ();
  test_play_hud_paints_readable_panels();
  test_bars();
  test_ppm_roundtrip();

  if (g_failed != 0) {
    std::cerr << g_failed << " assertion(s) failed\n";
    return 1;
  }
  std::cout << "all draw tests passed\n";
  return 0;
}
