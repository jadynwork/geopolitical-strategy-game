#pragma once

// 2D drawing helpers for the battle HUD: translucent panels, crisp text
// (cached coverage from gsg::text), lines and small vector icons.

#include "gsg/draw/image.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>

namespace gsg::tactical::hud {

using gsg::draw::Image;
using gsg::draw::Rgba;

struct RectI {
  int x = 0, y = 0, w = 0, h = 0;
  [[nodiscard]] bool contains(int px, int py) const {
    return px >= x && py >= y && px < x + w && py < y + h;
  }
};

namespace color {
inline constexpr Rgba panel{10, 20, 30, 218};
inline constexpr Rgba panel_dark{6, 12, 20, 236};
inline constexpr Rgba edge{64, 104, 124, 255};
inline constexpr Rgba edge_bright{96, 210, 240, 255};
inline constexpr Rgba text{232, 238, 244, 255};
inline constexpr Rgba muted{150, 166, 180, 255};
inline constexpr Rgba cyan{96, 214, 244, 255};
inline constexpr Rgba green{110, 220, 140, 255};
inline constexpr Rgba red{240, 84, 70, 255};
inline constexpr Rgba amber{240, 190, 80, 255};
inline constexpr Rgba ally_green{60, 170, 120, 255};
}  // namespace color

/// Alpha-blend a filled rectangle (uses color.a).
void fill(Image& img, RectI r, Rgba c);
/// 1px (or `t` px) outline.
void frame(Image& img, RectI r, Rgba c, int t = 1);
/// Panel: translucent fill + outline.
void panel(Image& img, RectI r, Rgba fill_c = color::panel, Rgba edge_c = color::edge);
/// Anti-aliased line of width `w`.
void line(Image& img, float x0, float y0, float x1, float y1, Rgba c, float w = 1.f);
/// Filled convex polygon (alpha blended, anti-aliased edges).
void polygon(Image& img, const float* xy, int n, Rgba c);
/// Filled circle / ring.
void disc(Image& img, float cx, float cy, float r, Rgba c);
void ring(Image& img, float cx, float cy, float r, float w, Rgba c);

/// Load the battle HUD faces (monospaced). Falls back to gsg::text when not
/// loaded. Safe to call more than once.
bool load_battle_fonts(const char* regular_path, const char* bold_path);

class TextCache {
public:
  /// Draw text with its top-left at (x, y). `px` is pixel height. Returns the
  /// advance width.
  int draw(Image& img, int x, int y, std::string_view text, int px, Rgba c,
           bool bold = false);
  [[nodiscard]] int width(std::string_view text, int px);
  [[nodiscard]] int height(int px);
  void clear() { cache_.clear(); }

private:
  struct Entry {
    int w = 0;
    int h = 0;
    std::vector<std::uint8_t> cov;
  };
  const Entry& get(std::string_view text, int px, bool bold);
  std::unordered_map<std::string, Entry> cache_;
};

enum class Icon : std::uint8_t {
  Shield,
  Warning,
  Crosshair,
  Medic,
  Eye,
  Burst,
  Grenade,
  Medkit,
  Reload,
  Clock,
  Arrow,
  Boot,
  Chevrons,
  Swords,
  Ammo,
  Plus,
  Truck,
};

/// Small vector icon in a size x size box.
void icon(Image& img, Icon which, int x, int y, int size, Rgba c);

}  // namespace gsg::tactical::hud
