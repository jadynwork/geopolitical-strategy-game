#include "gsg/ui/ui.hpp"

#include "gsg/text/raster.hpp"

#include <algorithm>
#include <cmath>

namespace gsg::ui {
namespace {

bool is_label(const Widget& w) noexcept {
  return w.kind == WidgetKind::Label;
}

}  // namespace

WidgetId Ui::add_widget(Widget widget) {
  widget.id = next_id_++;
  widgets_.push_back(std::move(widget));
  return widgets_.back().id;
}

void Ui::refresh_label_size(Widget& widget) {
  const auto metrics =
      gsg::text::measure(widget.text, text_pixel_size(widget));
  widget.bounds.width = metrics.width;
  widget.bounds.height = metrics.height;
}

WidgetId Ui::add_panel(Rect bounds, int z, int divider) {
  Widget w{};
  w.kind = WidgetKind::Panel;
  w.bounds = bounds;
  w.z = z;
  w.divider = divider;
  return add_widget(std::move(w));
}

WidgetId Ui::add_label(int x, int y, std::string text, int z, TextStyle style) {
  Widget w{};
  w.kind = WidgetKind::Label;
  w.bounds.x = x;
  w.bounds.y = y;
  w.text = std::move(text);
  w.z = z;
  w.style = style;
  refresh_label_size(w);
  return add_widget(std::move(w));
}

WidgetId Ui::add_icon(int x, int y, gsg::text::Icon icon, int size, int z,
                      TextStyle style) {
  Widget w{};
  w.kind = WidgetKind::Icon;
  w.bounds.x = x;
  w.bounds.y = y;
  w.bounds.width = gsg::text::measure_icon(icon, size).width;
  w.bounds.height = size;
  w.icon = icon;
  w.z = z;
  w.style = style;
  return add_widget(std::move(w));
}

WidgetId Ui::add_bar(Rect bounds, int z, TextStyle style) {
  Widget w{};
  w.kind = WidgetKind::Bar;
  w.bounds = bounds;
  w.z = z;
  w.style = style;
  return add_widget(std::move(w));
}

WidgetId Ui::add_button(Rect bounds, std::string text, int z) {
  Widget w{};
  w.kind = WidgetKind::Button;
  w.bounds = bounds;
  w.text = std::move(text);
  w.z = z;
  return add_widget(std::move(w));
}

bool Ui::set_label_text(WidgetId id, std::string text) {
  Widget* w = find(id);
  if (!w || !is_label(*w)) {
    return false;
  }
  w->text = std::move(text);
  refresh_label_size(*w);
  return true;
}

bool Ui::set_bounds(WidgetId id, Rect bounds) {
  Widget* w = find(id);
  if (!w) {
    return false;
  }
  // Labels keep size from text; only move origin when set_bounds is used.
  if (is_label(*w)) {
    w->bounds.x = bounds.x;
    w->bounds.y = bounds.y;
    refresh_label_size(*w);
  } else {
    w->bounds = bounds;
  }
  return true;
}

bool Ui::set_z(WidgetId id, int z) {
  Widget* w = find(id);
  if (!w) {
    return false;
  }
  w->z = z;
  return true;
}

bool Ui::set_visible(WidgetId id, bool visible) {
  Widget* w = find(id);
  if (!w) {
    return false;
  }
  w->visible = visible;
  return true;
}

bool Ui::set_label_style(WidgetId id, TextStyle style) {
  Widget* w = find(id);
  if (!w || w->kind == WidgetKind::Panel || w->kind == WidgetKind::Button) {
    return false;
  }
  w->style = style;
  if (is_label(*w)) {
    refresh_label_size(*w);
  }
  return true;
}

bool Ui::set_text_size(WidgetId id, int px) {
  Widget* w = find(id);
  if (!w || !is_label(*w)) {
    return false;
  }
  w->px = px;
  refresh_label_size(*w);
  return true;
}

bool Ui::set_fill(WidgetId id, std::uint8_t r, std::uint8_t g, std::uint8_t b,
                  std::uint8_t a) {
  Widget* w = find(id);
  if (!w) {
    return false;
  }
  w->fill_r = r;
  w->fill_g = g;
  w->fill_b = b;
  w->fill_a = a;
  return true;
}

const Widget* Ui::find(WidgetId id) const noexcept {
  for (const auto& w : widgets_) {
    if (w.id == id) {
      return &w;
    }
  }
  return nullptr;
}

Widget* Ui::find(WidgetId id) noexcept {
  return const_cast<Widget*>(static_cast<const Ui*>(this)->find(id));
}

int Ui::to_layout(int window_px) const noexcept {
  return static_cast<int>(std::floor(window_px / scale_));
}

double scale_for_window(int width, int height) noexcept {
  const double fit = std::min(width / 1280.0, height / 720.0);
  return std::clamp(std::floor(fit * 4.0) / 4.0, 1.0, 4.0);
}

std::optional<WidgetId> Ui::hit_test(int x, int y) const noexcept {
  x = to_layout(x);
  y = to_layout(y);
  const Widget* best = nullptr;
  for (const auto& w : widgets_) {
    if (!w.visible || w.click_through || !w.bounds.contains(x, y)) {
      continue;
    }
    if (!best) {
      best = &w;
      continue;
    }
    if (w.z > best->z) {
      best = &w;
    } else if (w.z == best->z) {
      // Later insertion wins — widgets_ is append-only in id order.
      if (w.id > best->id) {
        best = &w;
      }
    }
  }
  if (!best) {
    return std::nullopt;
  }
  return best->id;
}

void Ui::update(const PointerInput& pointer) {
  const auto hit = hit_test(pointer.x, pointer.y);
  for (auto& w : widgets_) {
    if (w.kind != WidgetKind::Button) {
      w.hovered = false;
      w.pressed = false;
      continue;
    }
    const bool over = hit.has_value() && *hit == w.id;
    w.hovered = over;
    w.pressed = over && pointer.primary_down;
  }
}

}  // namespace gsg::ui
