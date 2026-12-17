#include "gsg/draw/paint.hpp"

#include "gsg/text/font.hpp"
#include "gsg/text/icons.hpp"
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
  if (w.selected && w.hovered) {
    return theme.button_selected_hover;
  }
  if (w.selected) {
    return theme.button_selected;
  }
  if (w.hovered) {
    return theme.button_hover;
  }
  return theme.button_normal;
}

Rgba button_edge(const gsg::ui::Widget& w, const UiTheme& theme) noexcept {
  if (w.selected) {
    return theme.button_edge_selected;
  }
  if (w.hovered || w.pressed) {
    return theme.button_edge_hover;
  }
  return theme.button_edge;
}

Rgba label_color(const gsg::ui::Widget& w, const UiTheme& theme) noexcept {
  using gsg::ui::TextStyle;
  switch (w.style) {
    case TextStyle::Heading:
    case TextStyle::Title:
      return theme.label_heading;
    case TextStyle::Muted:
      return theme.label_muted;
    case TextStyle::Accent:
      return theme.label_accent;
    case TextStyle::Body:
      return theme.label;
    case TextStyle::Good:
      return theme.label_good;
    case TextStyle::Warning:
      return theme.label_warning;
    case TextStyle::Bad:
      return theme.label_bad;
  }
  return theme.label;
}

void draw_text(Image& image, int x, int y, std::string_view text, Rgba color,
               int pixel_size = 0) {
  const auto metrics = gsg::text::measure(text, pixel_size);
  if (metrics.width <= 0 || metrics.height <= 0) {
    return;
  }
  gsg::text::CoverageBuffer coverage(metrics.width, metrics.height, 0);
  gsg::text::rasterize(text, coverage, 0, 0, 255, pixel_size);
  image.blit_coverage(x, y, coverage.width, coverage.height,
                      coverage.pixels.data(), color);
}

void draw_icon(Image& image, int x, int y, gsg::text::Icon icon, int size,
               Rgba color) {
  const auto metrics = gsg::text::measure_icon(icon, size);
  if (metrics.width <= 0 || metrics.height <= 0) {
    return;
  }
  gsg::text::CoverageBuffer coverage(metrics.width, metrics.height, 0);
  gsg::text::rasterize_icon(icon, size, coverage, 0, 0, 255);
  image.blit_coverage(x, y, coverage.width, coverage.height,
                      coverage.pixels.data(), color);
}

void paint_widget(Image& image, const gsg::ui::Widget& w,
                  const UiTheme& theme) {
  using gsg::ui::WidgetKind;
  switch (w.kind) {
    case WidgetKind::Panel: {
      const Rgba face = w.fill_a != 0
                            ? Rgba{w.fill_r, w.fill_g, w.fill_b, w.fill_a}
                            : theme.panel;
      if (theme.panel_edge.a != 0 && w.bounds.width > 2 &&
          w.bounds.height > 2) {
        image.fill_rect(w.bounds.x, w.bounds.y, w.bounds.width,
                        w.bounds.height, theme.panel_edge);
        image.fill_rect(w.bounds.x + 1, w.bounds.y + 1, w.bounds.width - 2,
                        w.bounds.height - 2, face);
      } else {
        image.fill_rect(w.bounds.x, w.bounds.y, w.bounds.width,
                        w.bounds.height, face);
      }
      if (theme.separator.a != 0 && w.divider > 1 &&
          w.divider < w.bounds.height - 1 && w.bounds.width > 2) {
        image.fill_rect(w.bounds.x + 1, w.bounds.y + w.divider,
                        w.bounds.width - 2, 1, theme.separator);
      }
      break;
    }
    case WidgetKind::Label: {
      const Rgba ink = label_color(w, theme);
      const int px = gsg::ui::style_pixel_size(w.style);
      draw_text(image, w.bounds.x, w.bounds.y, w.text, ink, px);
      // Same glyphs, one extra pixel of weight, so a heading reads heavier
      // without a second font size in the column.
      if (w.style == gsg::ui::TextStyle::Heading) {
        draw_text(image, w.bounds.x + 1, w.bounds.y, w.text, ink);
      }
      break;
    }
    case WidgetKind::Icon: {
      if (w.bounds.height > 0) {
        draw_icon(image, w.bounds.x, w.bounds.y, w.icon, w.bounds.height,
                  label_color(w, theme));
      }
      break;
    }
    case WidgetKind::Button: {
      const Rgba edge = button_edge(w, theme);
      if (edge.a != 0 && w.bounds.width > 2 && w.bounds.height > 2) {
        image.fill_rect(w.bounds.x, w.bounds.y, w.bounds.width, w.bounds.height,
                        edge);
        image.fill_rect(w.bounds.x + 1, w.bounds.y + 1, w.bounds.width - 2,
                        w.bounds.height - 2, button_face(w, theme));
      } else {
        image.fill_rect(w.bounds.x, w.bounds.y, w.bounds.width, w.bounds.height,
                        button_face(w, theme));
      }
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
