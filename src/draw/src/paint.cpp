#include "gsg/draw/paint.hpp"

#include "gsg/text/font.hpp"
#include "gsg/text/raster.hpp"
#include "gsg/ui/controls_legend.hpp"

#include <algorithm>
#include <vector>

namespace gsg::draw {
namespace {

Rgba button_face(const gsg::ui::Widget& w, const UiTheme& theme) noexcept {
  if (w.pressed) {
    return theme.button_pressed;
  }
  if (w.hovered) {
    return theme.button_hover;
  }
  return theme.button_normal;
}

void draw_text(Image& image, int x, int y, std::string_view text, Rgba color) {
  const auto metrics = gsg::text::measure(text);
  if (metrics.width <= 0 || metrics.height <= 0) {
    return;
  }
  gsg::text::CoverageBuffer coverage(metrics.width, metrics.height, 0);
  gsg::text::rasterize(text, coverage, 0, 0, 255);
  image.blit_coverage(x, y, coverage.width, coverage.height,
                      coverage.pixels.data(), color);
}

void paint_widget(Image& image, const gsg::ui::Widget& w,
                  const UiTheme& theme) {
  using gsg::ui::WidgetKind;
  switch (w.kind) {
    case WidgetKind::Panel:
      if (theme.panel_edge.a != 0 && w.bounds.width > 2 &&
          w.bounds.height > 2) {
        image.fill_rect(w.bounds.x, w.bounds.y, w.bounds.width,
                        w.bounds.height, theme.panel_edge);
        image.fill_rect(w.bounds.x + 1, w.bounds.y + 1, w.bounds.width - 2,
                        w.bounds.height - 2, theme.panel);
      } else {
        image.fill_rect(w.bounds.x, w.bounds.y, w.bounds.width,
                        w.bounds.height, theme.panel);
      }
      break;
    case WidgetKind::Label:
      draw_text(image, w.bounds.x, w.bounds.y, w.text, theme.label);
      break;
    case WidgetKind::Button: {
      image.fill_rect(w.bounds.x, w.bounds.y, w.bounds.width, w.bounds.height,
                     button_face(w, theme));
      const auto metrics = gsg::text::measure(w.text);
      const int tx =
          w.bounds.x +
          std::max(0, (w.bounds.width - metrics.width) / 2);
      const int ty =
          w.bounds.y +
          std::max(0, (w.bounds.height - metrics.height) / 2);
      draw_text(image, tx, ty, w.text, theme.button_text);
      break;
    }
  }
}

}  // namespace

void paint_ui(Image& image, const gsg::ui::Ui& ui,
              const UiTheme& theme) noexcept {
  std::vector<const gsg::ui::Widget*> order;
  order.reserve(ui.widgets().size());
  for (const auto& w : ui.widgets()) {
    if (w.visible) {
      order.push_back(&w);
    }
  }
  std::stable_sort(order.begin(), order.end(),
                   [](const gsg::ui::Widget* a, const gsg::ui::Widget* b) {
                     if (a->z != b->z) {
                       return a->z < b->z;
                     }
                     return a->id < b->id;
                   });
  for (const auto* w : order) {
    paint_widget(image, *w, theme);
  }
}

void paint_demo_scene(Image& image, const gsg::ui::PointerInput& pointer,
                      const UiTheme& theme) {
  image.clear(theme.background);

  gsg::ui::Ui ui;
  (void)ui.add_panel({8, 8, 200, 100}, /*z=*/0);
  (void)ui.add_label(16, 16, "Demo UI", /*z=*/1);
  (void)ui.add_button({16, 40, 72, 20}, "Start", /*z=*/2);
  ui.update(pointer);
  paint_ui(image, ui, theme);
}

void paint_controls_legend_scene(Image& image, bool legend_visible,
                                 const UiTheme& theme) {
  image.clear(theme.background);

  gsg::ui::Ui ui;
  // Match the live window: status top-left, legend bottom-right.
  (void)ui.add_panel({8, 8, 280, 92}, /*z=*/10);
  (void)ui.add_label(16, 12, "No selection", /*z=*/11);
  (void)ui.add_label(16, 28, "-", /*z=*/11);
  (void)ui.add_label(16, 44, "-", /*z=*/11);
  (void)ui.add_label(16, 60, "Regions OFF (R)", /*z=*/11);
  (void)ui.add_label(16, 76, "PAUSED  2000-01-01  1d/s", /*z=*/11);

  gsg::ui::ControlsLegend legend;
  gsg::ui::build_controls_legend(ui, legend, image.width(), image.height());
  gsg::ui::set_controls_legend_visible(ui, legend, legend_visible);
  paint_ui(image, ui, theme);
}

}  // namespace gsg::draw
