#include "gsg/draw/paint.hpp"

#include "gsg/text/font.hpp"
#include "gsg/text/icons.hpp"
#include "gsg/text/raster.hpp"
#include "gsg/ui/controls_legend.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace gsg::draw {
namespace {

Rgba button_face(const gsg::ui::Widget& w, const UiTheme& theme) noexcept {
  if (w.pressed) {
    return theme.button_pressed;
  }
  if (w.fill_a != 0) {
    // A coloured button gets a little lighter under the pointer.
    const int lift = w.hovered ? 24 : 0;
    const auto up = [lift](std::uint8_t v) {
      return static_cast<std::uint8_t>(std::min(255, v + lift));
    };
    return {up(w.fill_r), up(w.fill_g), up(w.fill_b), w.fill_a};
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

Rgba bar_color(const gsg::ui::Widget& w, const UiTheme& theme) noexcept {
  using gsg::ui::TextStyle;
  if (w.fill_a != 0) {
    return {w.fill_r, w.fill_g, w.fill_b, w.fill_a};
  }
  switch (w.style) {
    case TextStyle::Good:
    case TextStyle::Warning:
    case TextStyle::Bad:
      return label_color(w, theme);
    default:
      return theme.bar;
  }
}

[[nodiscard]] int scaled(int v, double scale) noexcept {
  return static_cast<int>(std::lround(v * scale));
}

/// Window rectangle of a layout rectangle. Edges are rounded, not sizes, so
/// neighbours keep touching.
[[nodiscard]] gsg::ui::Rect scaled(const gsg::ui::Rect& r, double scale) noexcept {
  const int x = scaled(r.x, scale);
  const int y = scaled(r.y, scale);
  return {x, y, scaled(r.x + r.width, scale) - x, scaled(r.y + r.height, scale) - y};
}

/// Pixel height for text of layout size `px` (0 = the default size).
[[nodiscard]] int scaled_text(int px, double scale) noexcept {
  if (scale == 1.0) {
    return px;
  }
  return scaled(px > 0 ? px : gsg::text::default_pixel_size(), scale);
}

/// `color` at `share` (0 to 1) over `under`.
Rgba mix(Rgba color, Rgba under, double share) noexcept {
  const auto one = [share](std::uint8_t a, std::uint8_t b) {
    return static_cast<std::uint8_t>(std::lround(a * share + b * (1.0 - share)));
  };
  return {one(color.r, under.r), one(color.g, under.g), one(color.b, under.b), 255};
}

void paint_bar(Image& image, const gsg::ui::Widget& w, const UiTheme& theme,
               double scale) {
  const auto b = scaled(w.bounds, scale);
  const int tick = scaled(2, scale);
  if (b.width <= 0 || b.height <= 0) {
    return;
  }
  const Rgba fill = bar_color(w, theme);
  image.fill_rect(b.x, b.y, b.width, b.height, theme.bar_track);
  if (w.centered) {
    const double level = std::clamp(w.level, -1.0, 1.0);
    const int mid = b.x + b.width / 2;
    const int len = static_cast<int>(std::lround(std::abs(level) * (b.width / 2)));
    image.fill_rect(level < 0.0 ? mid - len : mid, b.y, len, b.height, fill);
    image.fill_rect(mid - tick / 2, b.y - tick, tick, b.height + 2 * tick,
                    theme.label_muted);
    return;
  }
  const auto to_px = [&](double v) {
    return static_cast<int>(std::lround(std::clamp(v, 0.0, 1.0) * b.width));
  };
  const int filled = to_px(w.level);
  const int heading_for = w.ghost >= 0.0 ? to_px(w.ghost) : 0;
  if (heading_for > filled) {
    image.fill_rect(b.x + filled, b.y, heading_for - filled, b.height,
                    mix(fill, theme.bar_track, 0.4));
  }
  image.fill_rect(b.x, b.y, filled, b.height, fill);
  if (w.mark >= 0.0) {
    image.fill_rect(b.x + std::min(to_px(w.mark), b.width - tick), b.y - tick, tick,
                    b.height + 2 * tick, theme.label_heading);
  }
}

void paint_widget(Image& image, const gsg::ui::Widget& w,
                  const UiTheme& theme, double scale) {
  using gsg::ui::WidgetKind;
  const auto b = scaled(w.bounds, scale);
  switch (w.kind) {
    case WidgetKind::Panel: {
      const Rgba face = w.fill_a != 0
                            ? Rgba{w.fill_r, w.fill_g, w.fill_b, w.fill_a}
                            : theme.panel;
      if (theme.panel_edge.a != 0 && b.width > 2 &&
          b.height > 2) {
        image.fill_rect(b.x, b.y, b.width,
                        b.height, theme.panel_edge);
        image.fill_rect(b.x + 1, b.y + 1, b.width - 2,
                        b.height - 2, face);
      } else {
        image.fill_rect(b.x, b.y, b.width,
                        b.height, face);
      }
      const int divider = scaled(w.divider, scale);
      if (theme.separator.a != 0 && divider > 1 &&
          divider < b.height - 1 && b.width > 2) {
        image.fill_rect(b.x + 1, b.y + divider,
                        b.width - 2, 1, theme.separator);
      }
      break;
    }
    case WidgetKind::Label: {
      const Rgba ink = label_color(w, theme);
      const int px = scaled_text(gsg::ui::text_pixel_size(w), scale);
      draw_text(image, b.x, b.y, w.text, ink, px);
      // Same glyphs, one extra pixel of weight, so a heading reads heavier
      // without a second font size in the column.
      // Big figures (Widget::px) are heavy in every colour.
      if (w.style == gsg::ui::TextStyle::Heading || w.px > 0) {
        const int weight = std::max(1, static_cast<int>(std::lround(scale * 0.6)));
        for (int dx = 1; dx <= weight; ++dx) {
          draw_text(image, b.x + dx, b.y, w.text, ink, px);
        }
      }
      break;
    }
    case WidgetKind::Icon: {
      if (b.height > 0) {
        draw_icon(image, b.x, b.y, w.icon, b.height,
                  label_color(w, theme));
      }
      break;
    }
    case WidgetKind::Bar:
      paint_bar(image, w, theme, scale);
      break;
    case WidgetKind::Button: {
      const Rgba edge = button_edge(w, theme);
      if (edge.a != 0 && b.width > 2 && b.height > 2) {
        image.fill_rect(b.x, b.y, b.width, b.height,
                        edge);
        image.fill_rect(b.x + 1, b.y + 1, b.width - 2,
                        b.height - 2, button_face(w, theme));
      } else {
        image.fill_rect(b.x, b.y, b.width, b.height,
                        button_face(w, theme));
      }
      const int px = scaled_text(0, scale);
      const auto metrics = gsg::text::measure(w.text, px);
      const int icon_px = metrics.height;
      const bool icon = w.has_icon && gsg::text::icon_font_enabled();
      const int icon_w =
          icon ? gsg::text::measure_icon(w.icon, icon_px).width + scaled(6, scale) : 0;
      const int tx =
          b.x + icon_w +
          std::max(0, (b.width - metrics.width - icon_w) / 2);
      const int ty =
          b.y +
          std::max(0, (b.height - metrics.height) / 2);
      if (icon) {
        draw_icon(image, tx - icon_w, ty, w.icon, icon_px, theme.button_text);
      }
      draw_text(image, tx, ty, w.text, theme.button_text, px);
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
    paint_widget(image, *w, theme, ui.scale());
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
