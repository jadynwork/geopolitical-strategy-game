#pragma once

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

enum class WidgetKind : std::uint8_t { Panel, Label, Button };

struct Widget {
  WidgetId id = k_invalid_id;
  WidgetKind kind = WidgetKind::Panel;
  Rect bounds{};
  std::string text;
  int z = 0;           ///< Higher draws/hits above lower
  bool visible = true;

  /// Updated each `Ui::update` for buttons (false for other kinds).
  bool hovered = false;
  bool pressed = false;
};

}  // namespace gsg::ui
