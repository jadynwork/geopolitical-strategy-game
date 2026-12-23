#pragma once

#include "gsg/draw/image.hpp"
#include "gsg/globe/border_overlay.hpp"
#include "gsg/globe/ground_view.hpp"
#include "gsg/globe/math.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace gsg::globe {

/// A closed outline in pixels.
using PixelRing = std::vector<std::array<float, 2>>;

/// Region outlines for drawing over the map on every frame.
///
/// A real coast comes with thousands of islets: Ontario has 37,206 rings and
/// 3.8 million points. Nearly all of them are out of view or too small to
/// see, so each region's rings are sized up once, largest first, and a frame
/// only touches the ones that show. `outlines` holds each region's rings by
/// id and must outlive this. Not for use from several threads at once.
class RegionShapes {
public:
  using Outlines = std::unordered_map<std::string, std::vector<LatLonRing>>;

  explicit RegionShapes(const Outlines& outlines) : outlines_(&outlines) {}

  /// The region's rings to draw as a highlight. Islets that would only be a
  /// dot are left out, unless there is little else of the region to see. A
  /// ring that runs past the horizon or far off the image is left out whole.
  [[nodiscard]] std::vector<PixelRing> outline(const std::string& region, const GroundView& view);

  /// Fills the region's ground with one translucent colour, up to the edge of
  /// the image or the horizon. See shade_polygons.
  void shade(gsg::draw::Image& image, const std::string& region, const GroundView& view,
             gsg::draw::Rgba color);

private:
  struct Point {
    Vec3 unit;
    LatLon at;
  };
  struct Ring {
    Vec3 center;        // unit vector to the middle of its box
    float radius = 0.f; // to its farthest point, at most
    float across_deg = 0.f;
    std::uint32_t index = 0;
    /// Its points, for when it shows large, small and tiny. Picked once needed.
    std::array<std::vector<Point>, 3> kept;
  };
  struct Shape {
    const std::vector<LatLonRing>* outline = nullptr;
    std::vector<Ring> rings; // largest first
  };
  struct Detail {
    float least_px;   // smaller rings are left out,
    float enough_px;  // once the rings drawn add up to this
    std::size_t most; // no more rings than this
    float step_px;    // between points
    bool whole;       // leave a ring out if part of it is out of sight
  };

  [[nodiscard]] Shape* shape_of(const std::string& region);
  /// The ring's points, at least `steps_across` of them across it if it has
  /// that much detail.
  [[nodiscard]] static std::span<const Point> points_of(const Shape& shape, Ring& ring,
                                                        float steps_across);
  [[nodiscard]] static std::vector<PixelRing> in_view(Shape& shape, const GroundView& view,
                                                      const Detail& detail);

  const Outlines* outlines_;
  std::unordered_map<std::string, Shape> shapes_;
};

} // namespace gsg::globe
