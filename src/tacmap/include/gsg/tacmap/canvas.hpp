#pragma once

// Anti-aliased vector drawing on a gsg::draw::Image: filled polygons, thick
// polylines, dashed lines, rings, rounded rectangles, glows, and text in the
// map faces. In-house rasterizer (scanline with 4 sub-rows and exact
// horizontal coverage), no third-party code.

#include "gsg/draw/image.hpp"
#include "gsg/text/raster.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace gsg::tacmap {

using draw::Rgba;

struct Pt {
  float x = 0.f;
  float y = 0.f;
};

[[nodiscard]] inline Pt operator+(Pt a, Pt b) noexcept { return {a.x + b.x, a.y + b.y}; }
[[nodiscard]] inline Pt operator-(Pt a, Pt b) noexcept { return {a.x - b.x, a.y - b.y}; }
[[nodiscard]] inline Pt operator*(Pt a, float s) noexcept { return {a.x * s, a.y * s}; }

struct RectF {
  float x = 0.f;
  float y = 0.f;
  float w = 0.f;
  float h = 0.f;
  [[nodiscard]] bool contains(float px, float py) const noexcept {
    return px >= x && py >= y && px < x + w && py < y + h;
  }
  [[nodiscard]] bool overlaps(const RectF& o) const noexcept {
    return x < o.x + o.w && o.x < x + w && y < o.y + o.h && o.y < y + h;
  }
};

[[nodiscard]] Rgba with_alpha(Rgba c, float alpha01) noexcept;
[[nodiscard]] Rgba mix(Rgba a, Rgba b, float t) noexcept;

/// One closed polygon (or several: a compound path, non-zero winding).
using Polygon = std::vector<Pt>;

class Canvas {
public:
  /// Everything drawn is multiplied by `scale`, so a card laid out for a
  /// small window can be painted larger on a big one.
  explicit Canvas(draw::Image& image, float scale = 1.f) noexcept
      : image_(image), scale_(scale > 0.f ? scale : 1.f) {}

  [[nodiscard]] draw::Image& image() noexcept { return image_; }
  /// Size of the image in the units things are drawn in.
  [[nodiscard]] float width() const noexcept { return static_cast<float>(image_.width()) / scale_; }
  [[nodiscard]] float height() const noexcept { return static_cast<float>(image_.height()) / scale_; }

  /// Non-zero fill of one or more closed contours.
  void fill(const std::vector<Polygon>& contours, Rgba color);
  void fill(const Polygon& polygon, Rgba color);
  /// Polyline of `width` px with round joins and caps (closed: last to first).
  void stroke(const std::vector<Pt>& points, float width, Rgba color, bool closed = false);
  /// Dashed polyline; dash and gap in px along the line, `phase` shifts it.
  void dashed(const std::vector<Pt>& points, float width, float dash, float gap, Rgba color,
              float phase = 0.f);
  /// Soft halo: the same stroke drawn wider at falling opacity.
  void glow_stroke(const std::vector<Pt>& points, float width, Rgba color, float spread,
                   bool closed = false);
  void circle(Pt c, float r, Rgba color);
  void ring(Pt c, float r, float width, Rgba color);
  /// Ellipse ring (ground marker seen at an angle).
  void ellipse_ring(Pt c, float rx, float ry, float width, Rgba color);
  void ellipse(Pt c, float rx, float ry, Rgba color);
  /// Arc of an ellipse ring, angles in radians.
  void ellipse_arc(Pt c, float rx, float ry, float a0, float a1, float width, Rgba color);
  void rect(RectF r, Rgba color);
  void rect_outline(RectF r, float width, Rgba color);
  /// Translucent panel: fill + 1px edge, optional glowing edge.
  void panel(RectF r, Rgba fill, Rgba edge, float glow = 0.f);
  /// Arrow head pointing along (from -> tip).
  void arrow_head(Pt from, Pt tip, float length, float half_width, Rgba color);

  /// Text in a map face (Mono / MonoBold; falls back to the UI face).
  /// `y` is the top of the line box. Returns the advance width.
  int text(std::string_view s, float x, float y, int px, Rgba color,
           text::Face face = text::Face::MonoBold, bool shadow = true);
  [[nodiscard]] static int text_width(std::string_view s, int px,
                                      text::Face face = text::Face::MonoBold);
  [[nodiscard]] static int line_height(int px, text::Face face = text::Face::MonoBold);

private:
  void blit(const text::CoverageBuffer& cov, int x0, int y0, Rgba color);
  draw::Image& image_;
  float scale_ = 1.f;
};

/// Smooth curve through points (Catmull-Rom), `steps` samples per segment.
[[nodiscard]] std::vector<Pt> smooth_path(const std::vector<Pt>& points, int steps = 8);

/// Upper-case copy (ASCII letters only).
[[nodiscard]] std::string upper(std::string_view s);

} // namespace gsg::tacmap
