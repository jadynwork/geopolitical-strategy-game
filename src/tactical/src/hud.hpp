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

/// Alpha-blend a filled rectangle (uses color.a).
void fill(Image& img, RectI r, Rgba c);
/// 1px (or `t` px) outline.
void frame(Image& img, RectI r, Rgba c, int t = 1);
/// Anti-aliased line of width `w`.
void line(Image& img, float x0, float y0, float x1, float y1, Rgba c, float w = 1.f);
/// Filled convex polygon (alpha blended, anti-aliased edges).
void polygon(Image& img, const float* xy, int n, Rgba c);
/// Filled circle / ring.
void disc(Image& img, float cx, float cy, float r, Rgba c);
void ring(Image& img, float cx, float cy, float r, float w, Rgba c);

/// `p` scaled into `r`. `light` darkens it; `grey` takes its colour away.
void picture(Image& img, RectI r, const Image& p, float light = 1.f, bool grey = false);

/// Text in the game's UI face (gsg::text::Face::Ui). The face has one weight:
/// bold text is struck twice.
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
  const Entry& get(std::string_view text, int px);
  std::unordered_map<std::string, Entry> cache_;
};

enum class Icon : std::uint8_t {
  Arrow,      ///< move
  Crosshair,  ///< shoot
  Burst,      ///< pin down
  Eye,        ///< watch
  Grenade,
  Medkit,
  Reload,
  Skip,       ///< end the turn
  Shield,     ///< cover
  Flag,
  Star,       ///< squad leader
  Rocket,
};

/// Small vector icon in a size x size box.
void icon(Image& img, Icon which, int x, int y, int size, Rgba c);

}  // namespace gsg::tactical::hud
