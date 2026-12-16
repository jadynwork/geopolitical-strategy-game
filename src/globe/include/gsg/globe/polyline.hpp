#pragma once

#include "gsg/draw/image.hpp"
#include "gsg/globe/camera.hpp"
#include "gsg/globe/math.hpp"

#include <cstddef>
#include <span>
#include <vector>

namespace gsg::globe {

/// Latitude / longitude in degrees (same convention as `pick.hpp`).
struct LatLon {
  float latitude_deg = 0.f;
  float longitude_deg = 0.f;
};

struct WorldSegment {
  Vec3 a{};
  Vec3 b{};
};

/// Unit direction from lat/lon (Y-up, lon 0 on +X, +lon toward +Z).
[[nodiscard]] Vec3 lat_lon_to_unit(float latitude_deg,
                                   float longitude_deg) noexcept;

[[nodiscard]] inline Vec3 lat_lon_to_point(LatLon ll, Vec3 center,
                                          float radius) noexcept {
  return center + lat_lon_to_unit(ll.latitude_deg, ll.longitude_deg) * radius;
}

/// Front side of an opaque unit-radius sphere at `center` as seen from `eye`:
/// `dot(P - center, eye - center) >= radius^2` (equivalently
/// `dot(n, e) >= 1/|e|` for unit n). Horizon when equal.
[[nodiscard]] bool is_front_facing(Vec3 point_on_sphere, Vec3 center, Vec3 eye,
                                   float radius) noexcept;

/// Clip a chord between two sphere points to the front hemisphere.
/// - both front → one segment
/// - both back → empty
/// - crosses horizon → one segment from the front endpoint to the horizon
[[nodiscard]] std::vector<WorldSegment> clip_segment_to_front(
    Vec3 a, Vec3 b, Vec3 center, Vec3 eye, float radius) noexcept;

/// Horizon point along the sphere chord from `back` toward `front`
/// (front must be front-facing, back must not). Used for continuous polylines.
[[nodiscard]] Vec3 horizon_point_on_chord(Vec3 back, Vec3 front, Vec3 center,
                                          Vec3 eye, float radius) noexcept;

/// Project and draw a lat/lon polyline. Far-side segments are hidden; horizon
/// crossings are split into a continuous front run (no gaps between stubs).
void draw_lat_lon_polyline(gsg::draw::Image& image, const OrbitCamera& camera,
                           std::span<const LatLon> points,
                           gsg::draw::Rgba color, float radius = 1.f) noexcept;

/// Hand-written test path only (not real borders): a short equatorial arc
/// across the +X face plus a meridian tick.
[[nodiscard]] std::vector<LatLon> sample_test_polyline() noexcept;

}  // namespace gsg::globe
