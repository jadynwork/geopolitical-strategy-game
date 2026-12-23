#include "gsg/globe/region_shapes.hpp"

#include "gsg/globe/map_view.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace gsg::globe {
namespace {

/// Steps across a ring between the points kept of it. Full outlines run to a
/// million points, far more than there are pixels to put them in.
constexpr std::array<float, 3> k_steps_across{400.f, 100.f, 25.f};

/// The box around a ring, in degrees.
struct Box {
  float south = 90.f;
  float north = -90.f;
  float west = 180.f;
  float east = -180.f;
};

[[nodiscard]] Box box_of(const LatLonRing& ring) {
  Box b;
  for (const auto& p : ring.points) {
    b.south = std::min(b.south, p.latitude_deg);
    b.north = std::max(b.north, p.latitude_deg);
    b.west = std::min(b.west, p.longitude_deg);
    b.east = std::max(b.east, p.longitude_deg);
  }
  return b;
}

} // namespace

RegionShapes::Shape* RegionShapes::shape_of(const std::string& region) {
  const auto known = shapes_.find(region);
  if (known != shapes_.end()) return &known->second;
  const auto it = outlines_->find(region);
  if (it == outlines_->end()) return nullptr;
  Shape shape;
  shape.outline = &it->second;
  shape.rings.reserve(it->second.size());
  for (std::size_t i = 0; i < it->second.size(); ++i) {
    const auto& ring = it->second[i];
    if (ring.points.size() < 3) continue;
    const Box b = box_of(ring);
    const float lat = 0.5f * (b.south + b.north);
    const float lon = 0.5f * (b.west + b.east);
    Ring r;
    r.center = lat_lon_to_unit(lat, lon);
    // No further than going along the middle parallel and then up or down.
    constexpr float k_rad = std::numbers::pi_v<float> / 180.f;
    r.radius = 0.5f * k_rad * ((b.north - b.south) + (b.east - b.west) * std::cos(lat * k_rad));
    r.across_deg = std::max(b.north - b.south, b.east - b.west);
    r.index = static_cast<std::uint32_t>(i);
    shape.rings.push_back(std::move(r));
  }
  std::stable_sort(shape.rings.begin(), shape.rings.end(),
                   [](const Ring& a, const Ring& b) { return a.radius > b.radius; });
  return &shapes_.emplace(region, std::move(shape)).first->second;
}

std::span<const RegionShapes::Point> RegionShapes::points_of(const Shape& shape, Ring& ring,
                                                             float steps_across) {
  static_assert(std::tuple_size_v<decltype(ring.kept)> == k_steps_across.size());
  std::size_t level = k_steps_across.size() - 1;
  while (level > 0 && k_steps_across[level] < steps_across) --level;
  auto& kept = ring.kept[level];
  if (kept.empty()) {
    // Thinned by distance, not by count, so corners on sparse stretches
    // (straight borders beside a detailed coast) survive.
    const float step = ring.across_deg / k_steps_across[level];
    const LatLon* last = nullptr;
    for (const auto& p : (*shape.outline)[ring.index].points) {
      if (last != nullptr && std::fabs(p.latitude_deg - last->latitude_deg) < step &&
          std::fabs(p.longitude_deg - last->longitude_deg) < step) {
        continue;
      }
      last = &p;
      kept.push_back({lat_lon_to_unit(p.latitude_deg, p.longitude_deg), p});
    }
  }
  return kept;
}

std::vector<PixelRing> RegionShapes::in_view(Shape& shape, const GroundView& view,
                                             const Detail& detail) {
  std::vector<PixelRing> out;
  const float far_x = 4.f * static_cast<float>(view.width());
  const float far_y = 4.f * static_cast<float>(view.height());
  float shown_px = 0.f;
  PixelRing pixels;
  for (Ring& ring : shape.rings) {
    if (out.size() >= detail.most) break;
    const float size = 2.f * ring.radius;
    const bool enough = shown_px >= detail.enough_px;
    if (enough && view.most_pixels_across(size) < detail.least_px) break;
    const float size_px = view.pixels_across(ring.center, size);
    if (enough && size_px < detail.least_px) continue;
    if (!view.may_show(ring.center, ring.radius)) continue;
    // Twice as many as are drawn, to pick from.
    const auto points = points_of(shape, ring, 2.f * size_px / detail.step_px);

    pixels.clear();
    bool in_sight = true;
    const auto add = [&](const Point& p, float step_px) {
      float x = 0.f;
      float y = 0.f;
      if (!view.project(p.unit, p.at.latitude_deg, p.at.longitude_deg, x, y) ||
          (detail.whole && (std::fabs(x) >= far_x || std::fabs(y) >= far_y))) {
        in_sight = false;
      } else if (pixels.empty() || std::fabs(x - pixels.back()[0]) >= step_px ||
                 std::fabs(y - pixels.back()[1]) >= step_px) {
        pixels.push_back({x, y});
      }
    };
    for (const Point& p : points) {
      add(p, detail.step_px);
      if (!in_sight && detail.whole) break;
    }
    if (!in_sight && detail.whole) continue;
    if (pixels.size() < 3 && in_sight) {
      // Too small for the step: three of its points still make a dot.
      pixels.clear();
      for (const std::size_t third : {0u, 1u, 2u}) add(points[third * points.size() / 3], 0.f);
    }
    if (pixels.size() < 3) continue;
    out.push_back(pixels);
    shown_px += size_px;
  }
  return out;
}

std::vector<PixelRing> RegionShapes::outline(const std::string& region, const GroundView& view) {
  Shape* const shape = shape_of(region);
  if (shape == nullptr) return {};
  return in_view(*shape, view,
                 {.least_px = 8.f, .enough_px = 40.f, .most = 64, .step_px = 4.f, .whole = true});
}

void RegionShapes::shade(gsg::draw::Image& image, const std::string& region, const GroundView& view,
                         gsg::draw::Rgba color) {
  Shape* const shape = shape_of(region);
  if (shape == nullptr) return;
  shade_polygons(image,
                 in_view(*shape, view,
                         {.least_px = 2.f, .enough_px = 2.f, .most = shape->rings.size(),
                          .step_px = 1.f, .whole = false}),
                 color);
}

} // namespace gsg::globe
