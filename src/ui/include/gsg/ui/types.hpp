#pragma once

#include "gsg/text/icons.hpp"

#include <cstdint>
#include <string>

namespace gsg::ui {

using WidgetId = std::int32_t;

inline constexpr WidgetId k_invalid_id = -1;

struct Rect {
  int x = 0;
  int y = 0;
  int width = 0;
  int height = 0;

  [[nodiscard]] constexpr bool contains(int px, int py) const noexcept {
    return px >= x && py >= y && px < x + width && py < y + height;
  }
};

/// Pointer state supplied by the window/platform layer — this UI never reads
/// Win32 (or any OS) input APIs itself.
struct PointerInput {
  int x = 0;
  int y = 0;
  bool primary_down = false;  ///< e.g. left mouse button held
};

/// Icon draws `icon` in its bounds height; its color comes from `style`.
/// Bar draws a level from 0 to 1 (see Widget::level); its fill follows `style`.
enum class WidgetKind : std::uint8_t { Panel, Label, Button, Icon, Bar };

/// One bitmap face. Heading, body, and muted are roles on that face
/// (weight and color), not a second font.
/// Title is the same colour as Heading at a larger pixel size (see
/// style_pixel_size); the other styles use the default size. Accent is the
/// cyan used for panel titles.
enum class TextStyle : std::uint8_t { Body, Heading, Muted, Good, Warning, Bad, Title, Accent };

/// Pixel height for a label's text: 0 is the text module's default size.
inline constexpr int k_title_px = 22;
[[nodiscard]] constexpr int style_pixel_size(TextStyle style) noexcept {
  return style == TextStyle::Title ? k_title_px : 0;
}

struct Widget {
  WidgetId id = k_invalid_id;
  WidgetKind kind = WidgetKind::Panel;
  Rect bounds{};
  std::string text;
  int z = 0;           ///< Higher draws/hits above lower
  bool visible = true;
  TextStyle style = TextStyle::Body;
  /// Glyph for an Icon widget, or for a button with `has_icon`.
  gsg::text::Icon icon = gsg::text::Icon::Target;
  /// Buttons only: draw `icon` before the text.
  bool has_icon = false;
  /// Text height in pixels for a label. 0 uses the style's own size.
  int px = 0;
  /// Bar only. `level` is the filled share. `ghost` is where the level is
  /// heading, drawn paler past the fill. `mark` is a tick on the bar, such as
  /// the next milestone. Below 0 hides the ghost or the mark.
  double level = 0.0;
  double ghost = -1.0;
  double mark = -1.0;
  /// Bar only: `level` runs from -1 to 1 and fills from the middle.
  bool centered = false;
  /// Clicks and hovers go to whatever is under it (text on a card that is a
  /// button).
  bool click_through = false;
  /// Pixels from the top of a panel to a 1px rule. 0 draws none.
  int divider = 0;

  /// Updated each `Ui::update` for buttons (false for other kinds).
  bool hovered = false;
  bool pressed = false;
  /// Sticky selection (active speed, open policy). `update` does not clear it.
  bool selected = false;
  /// Panel, bar or button fill override. Alpha 0 keeps the theme color.
  std::uint8_t fill_r = 0;
  std::uint8_t fill_g = 0;
  std::uint8_t fill_b = 0;
  std::uint8_t fill_a = 0;
};

/// Pixel height a label's text is measured and drawn at (0 = default).
[[nodiscard]] inline int text_pixel_size(const Widget& w) noexcept {
  return w.px > 0 ? w.px : style_pixel_size(w.style);
}

}  // namespace gsg::ui
