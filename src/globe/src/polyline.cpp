#include "gsg/globe/polyline.hpp"

#include "gsg/globe/raster.hpp"

#include <cmath>

namespace gsg::globe {
namespace {

constexpr float k_pi = 3.14159265358979323846f;
constexpr float k_deg_to_rad = k_pi / 180.f;

float front_metric(Vec3 point, Vec3 center, Vec3 eye) noexcept {
  // Equivalent to |E-C| * (dot(n, e_hat) * r) compared against r^2 / … ;
  // use dot(P - C, E - C) and compare to radius^2.
  return dot(point - center, eye - center);
}

Vec3 point_on_chord(Vec3 a, Vec3 b, float t, Vec3 center,
                    float radius) noexcept {
  const Vec3 lerped = a * (1.f - t) + b * t;
  const Vec3 from_c = lerped - center;
  const float len = length(from_c);
  if (len <= 1e-8f) {
    return center + Vec3{radius, 0.f, 0.f};
  }
  return center + from_c * (radius / len);
}

}  // namespace

Vec3 lat_lon_to_unit(float latitude_deg, float longitude_deg) noexcept {
  const float lat = latitude_deg * k_deg_to_rad;
  const float lon = longitude_deg * k_deg_to_rad;
  const float cl = std::cos(lat);
  return normalize(Vec3{cl * std::cos(lon), std::sin(lat), cl * std::sin(lon)});
}

bool is_front_facing(Vec3 point_on_sphere, Vec3 center, Vec3 eye,
                     float radius) noexcept {
  if (!(radius > 0.f)) {
    return false;
  }
  return front_metric(point_on_sphere, center, eye) >= radius * radius - 1e-4f;
}

std::vector<WorldSegment> clip_segment_to_front(Vec3 a, Vec3 b, Vec3 center,
                                                Vec3 eye,
                                                float radius) noexcept {
  std::vector<WorldSegment> out;
  if (!(radius > 0.f)) {
    return out;
  }
  const float thresh = radius * radius;
  const bool fa = front_metric(a, center, eye) >= thresh - 1e-4f;
  const bool fb = front_metric(b, center, eye) >= thresh - 1e-4f;
  if (fa && fb) {
    out.push_back(WorldSegment{a, b});
    return out;
  }
  if (!fa && !fb) {
    return out;
  }

  // Binary-search the horizon along the renormalized chord.
  float lo = 0.f;
  float hi = 1.f;
  for (int i = 0; i < 24; ++i) {
    const float mid = 0.5f * (lo + hi);
    const Vec3 p = point_on_chord(a, b, mid, center, radius);
    const bool front = front_metric(p, center, eye) >= thresh;
    // Keep the half that still straddles the threshold.
    const bool lo_front = front_metric(point_on_chord(a, b, lo, center, radius),
                                       center, eye) >= thresh;
    if (lo_front == front) {
      lo = mid;
    } else {
      hi = mid;
    }
  }
  const Vec3 horizon = point_on_chord(a, b, 0.5f * (lo + hi), center, radius);
  if (fa) {
    out.push_back(WorldSegment{a, horizon});
  } else {
    out.push_back(WorldSegment{horizon, b});
  }
  return out;
}

void draw_lat_lon_polyline(gsg::draw::Image& image, const OrbitCamera& camera,
                           std::span<const LatLon> points,
                           gsg::draw::Rgba color, float radius) noexcept {
  if (points.size() < 2 || image.width() <= 0 || image.height() <= 0) {
    return;
  }

  const Vec3 center = camera.target;
  const Vec3 eye = camera.eye_position();
  const float aspect = static_cast<float>(image.width()) /
                       static_cast<float>(image.height());
  const Mat4 vp = camera.view_projection_matrix(aspect);

  for (std::size_t i = 0; i + 1 < points.size(); ++i) {
    const Vec3 wa = lat_lon_to_point(points[i], center, radius);
    const Vec3 wb = lat_lon_to_point(points[i + 1], center, radius);
    const auto visible = clip_segment_to_front(wa, wb, center, eye, radius);
    for (const auto& seg : visible) {
      float ax = 0.f;
      float ay = 0.f;
      float bx = 0.f;
      float by = 0.f;
      if (!project_to_pixel(vp, seg.a, image.width(), image.height(), ax, ay)) {
        continue;
      }
      if (!project_to_pixel(vp, seg.b, image.width(), image.height(), bx, by)) {
        continue;
      }
      draw_image_line(image, static_cast<int>(std::lround(ax)),
                      static_cast<int>(std::lround(ay)),
                      static_cast<int>(std::lround(bx)),
                      static_cast<int>(std::lround(by)), color);
    }
  }
}

std::vector<LatLon> sample_test_polyline() noexcept {
  // Placeholder path only — not a country border.
  return {
      {0.f, -35.f}, {0.f, -20.f}, {0.f, -5.f},  {0.f, 10.f},
      {0.f, 25.f},  {0.f, 40.f},  {12.f, 40.f}, {24.f, 40.f},
  };
}

}  // namespace gsg::globe
