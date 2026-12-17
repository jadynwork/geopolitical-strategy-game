#include "gsg/globe/polyline.hpp"

#include "gsg/globe/raster.hpp"

#include <cmath>

namespace gsg::globe {
namespace {

constexpr float k_pi = 3.14159265358979323846f;
constexpr float k_deg_to_rad = k_pi / 180.f;
constexpr float k_front_eps = 1e-4f;

float front_metric(Vec3 point, Vec3 center, Vec3 eye) noexcept {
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

bool front_at(Vec3 p, Vec3 center, Vec3 eye, float thresh) noexcept {
  return front_metric(p, center, eye) >= thresh - k_front_eps;
}

}  // namespace

// Y is up. Viewed from outside with north up, east (increasing longitude) is to
// the right, so z is the negative of the usual sin(lon). The camera's view
// matrix is right-handed, so this is the convention that keeps the map unmirrored.
Vec3 lat_lon_to_unit(float latitude_deg, float longitude_deg) noexcept {
  const float lat = latitude_deg * k_deg_to_rad;
  const float lon = longitude_deg * k_deg_to_rad;
  const float cl = std::cos(lat);
  return normalize(Vec3{cl * std::cos(lon), std::sin(lat), -cl * std::sin(lon)});
}

bool is_front_facing(Vec3 point_on_sphere, Vec3 center, Vec3 eye,
                     float radius) noexcept {
  if (!(radius > 0.f)) {
    return false;
  }
  return front_at(point_on_sphere, center, eye, radius * radius);
}

Vec3 horizon_point_on_chord(Vec3 back, Vec3 front, Vec3 center, Vec3 eye,
                            float radius) noexcept {
  const float thresh = radius * radius;
  float lo = 0.f;  // back
  float hi = 1.f;  // front
  for (int i = 0; i < 24; ++i) {
    const float mid = 0.5f * (lo + hi);
    const Vec3 p = point_on_chord(back, front, mid, center, radius);
    if (front_at(p, center, eye, thresh)) {
      hi = mid;
    } else {
      lo = mid;
    }
  }
  // Bias to the front-side bound so clipped stubs stay front-facing and
  // consecutive runs meet without a one-pixel silhouette gap.
  return point_on_chord(back, front, hi, center, radius);
}

std::vector<WorldSegment> clip_segment_to_front(Vec3 a, Vec3 b, Vec3 center,
                                                Vec3 eye,
                                                float radius) noexcept {
  std::vector<WorldSegment> out;
  if (!(radius > 0.f)) {
    return out;
  }
  const float thresh = radius * radius;
  const bool fa = front_at(a, center, eye, thresh);
  const bool fb = front_at(b, center, eye, thresh);
  if (fa && fb) {
    out.push_back(WorldSegment{a, b});
    return out;
  }
  if (!fa && !fb) {
    return out;
  }
  if (fa) {
    out.push_back(WorldSegment{a, horizon_point_on_chord(b, a, center, eye, radius)});
  } else {
    out.push_back(WorldSegment{horizon_point_on_chord(a, b, center, eye, radius), b});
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
  const float thresh = radius * radius;

  auto project_draw = [&](Vec3 wa, Vec3 wb) {
    float ax = 0.f;
    float ay = 0.f;
    float bx = 0.f;
    float by = 0.f;
    if (!project_to_pixel(vp, wa, image.width(), image.height(), ax, ay)) {
      return;
    }
    if (!project_to_pixel(vp, wb, image.width(), image.height(), bx, by)) {
      return;
    }
    draw_image_line(image, static_cast<int>(std::lround(ax)),
                    static_cast<int>(std::lround(ay)),
                    static_cast<int>(std::lround(bx)),
                    static_cast<int>(std::lround(by)), color);
  };

  // Walk as continuous front runs so horizon stubs connect without gaps.
  std::vector<Vec3> world;
  world.reserve(points.size());
  for (const auto& ll : points) {
    world.push_back(lat_lon_to_point(ll, center, radius));
  }

  std::vector<char> front(world.size());
  for (std::size_t i = 0; i < world.size(); ++i) {
    front[i] = front_at(world[i], center, eye, thresh) ? 1 : 0;
  }

  std::vector<Vec3> run;
  run.reserve(64);
  auto flush_run = [&] {
    for (std::size_t i = 0; i + 1 < run.size(); ++i) {
      project_draw(run[i], run[i + 1]);
    }
    run.clear();
  };

  for (std::size_t i = 0; i + 1 < world.size(); ++i) {
    const bool fa = front[i] != 0;
    const bool fb = front[i + 1] != 0;
    if (fa && fb) {
      if (run.empty()) {
        run.push_back(world[i]);
      }
      run.push_back(world[i + 1]);
    } else if (fa && !fb) {
      if (run.empty()) {
        run.push_back(world[i]);
      }
      run.push_back(
          horizon_point_on_chord(world[i + 1], world[i], center, eye, radius));
      flush_run();
    } else if (!fa && fb) {
      flush_run();
      run.push_back(
          horizon_point_on_chord(world[i], world[i + 1], center, eye, radius));
      run.push_back(world[i + 1]);
    } else {
      flush_run();
    }
  }
  flush_run();
}

std::vector<LatLon> sample_test_polyline() noexcept {
  return {
      {0.f, -35.f}, {0.f, -20.f}, {0.f, -5.f},  {0.f, 10.f},
      {0.f, 25.f},  {0.f, 40.f},  {12.f, 40.f}, {24.f, 40.f},
  };
}

}  // namespace gsg::globe
