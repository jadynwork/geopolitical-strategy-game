#pragma once

#include "gsg/ui/types.hpp"

#include <optional>
#include <vector>

namespace gsg::ui {

/// Small retained rectangle UI: panels, labels, buttons.
/// CPU-only; no GPU upload and no window message pumping.
class Ui {
public:
  Ui() = default;

  /// `divider` is a 1px rule this many pixels from the panel top (0 = none).
  [[nodiscard]] WidgetId add_panel(Rect bounds, int z = 0, int divider = 0);
  /// Label bounds size is taken from `gsg::text::measure(text)`.
  [[nodiscard]] WidgetId add_label(int x, int y, std::string text, int z = 0,
                                   TextStyle style = TextStyle::Body);
  [[nodiscard]] WidgetId add_button(Rect bounds, std::string text, int z = 0);
  /// Icon of `size` pixels at (x, y), colored by `style`. Hidden-by-default
  /// is the caller's choice; the bounds are set with set_bounds.
  [[nodiscard]] WidgetId add_icon(int x, int y, gsg::text::Icon icon, int size,
                                  int z = 0, TextStyle style = TextStyle::Body);

  /// Bar over `bounds` (see WidgetKind::Bar). Empty until its level is set.
  [[nodiscard]] WidgetId add_bar(Rect bounds, int z = 0,
                                 TextStyle style = TextStyle::Body);

  /// Replace label text and remeasure bounds (origin preserved).
  bool set_label_text(WidgetId id, std::string text);

  bool set_bounds(WidgetId id, Rect bounds);
  bool set_z(WidgetId id, int z);
  bool set_visible(WidgetId id, bool visible);
  /// Change the colour role of a label, icon or bar. False for other kinds.
  bool set_label_style(WidgetId id, TextStyle style);
  /// Text height of a label in pixels; 0 goes back to its style's size.
  bool set_text_size(WidgetId id, int px);
  /// Opaque panel fill. Used for the country color swatch.
  bool set_fill(WidgetId id, std::uint8_t r, std::uint8_t g, std::uint8_t b,
                std::uint8_t a);

  [[nodiscard]] const Widget* find(WidgetId id) const noexcept;
  [[nodiscard]] Widget* find(WidgetId id) noexcept;

  /// Window pixels per layout pixel. Widgets are placed in layout pixels; the
  /// painter and the pointer calls below convert, so a page laid out for a
  /// small window fills a large one instead of leaving it empty.
  void set_scale(double scale) noexcept { scale_ = scale > 0.0 ? scale : 1.0; }
  [[nodiscard]] double scale() const noexcept { return scale_; }
  /// A window pixel in layout pixels.
  [[nodiscard]] int to_layout(int window_px) const noexcept;

  [[nodiscard]] const std::vector<Widget>& widgets() const noexcept {
    return widgets_;
  }

  /// Topmost visible widget under the window pixel (x, y). Ties broken by
  /// higher `z`, then by later insertion order (deterministic).
  [[nodiscard]] std::optional<WidgetId> hit_test(int x, int y) const noexcept;

  /// Apply pointer state: refresh button hover/pressed from hit testing.
  void update(const PointerInput& pointer);

private:
  [[nodiscard]] WidgetId add_widget(Widget widget);
  void refresh_label_size(Widget& widget);

  std::vector<Widget> widgets_;
  WidgetId next_id_ = 1;
  double scale_ = 1.0;
};

/// Scale for a window: 1 up to 1280 x 720, then growing with the window in
/// quarter steps, so text keeps its size relative to the screen.
[[nodiscard]] double scale_for_window(int width, int height) noexcept;

}  // namespace gsg::ui
