#include "gsg/globe/map_view.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace gsg::globe {
namespace {

constexpr double k_deg = 3.14159265358979323846 / 180.0;

float smoothstep(float a, float b, float x) noexcept {
  const float t = std::clamp((x - a) / (b - a), 0.f, 1.f);
  return t * t * (3.f - 2.f * t);
}

}  // namespace

Vec3 lat_lon_to_unit(double lat_deg, double lon_deg) noexcept {
  const double la = lat_deg * k_deg;
  const double lo = lon_deg * k_deg;
  // pick.hpp: lon = atan2(-z, x), lat = asin(y).
  return Vec3{static_cast<float>(std::cos(la) * std::cos(lo)),
              static_cast<float>(std::sin(la)),
              static_cast<float>(-std::cos(la) * std::sin(lo))};
}

float map_altitude(const OrbitCamera& camera) noexcept {
  return std::max(camera.distance - camera.surface_radius, 1e-6f);
}

float map_detail(const OrbitCamera& camera) noexcept {
  const float lo = std::log(k_map_min_altitude);
  const float hi = std::log(k_map_globe_altitude);
  const float a = std::log(map_altitude(camera));
  return std::clamp((hi - a) / (hi - lo), 0.f, 1.f);
}

float map_exaggeration(const OrbitCamera& camera) noexcept {
  return 1.f + 2.f * smoothstep(0.4f, 1.f, map_detail(camera));
}

void update_map_camera(OrbitCamera& camera, float ground_units) noexcept {
  const float r = camera.surface_radius;
  // Never sink into exaggerated mountains.
  const float min_d = r + std::max(0.f, ground_units) + k_map_min_altitude * 0.6f;
  camera.distance = std::max(camera.distance, min_d);
  const float detail = map_detail(camera);
  // Automatic lean for the zoom, plus whatever the player added. The
  // player's share fades out toward the globe view, which is always
  // straight down with north up.
  const float region = smoothstep(0.35f, 0.55f, detail);
  const float tilt = k_map_max_tilt * smoothstep(0.35f, 1.f, detail) +
                     camera.tilt_bias_radians * region;
  camera.tilt_radians = std::clamp(tilt, 0.f, k_map_user_max_tilt);
  const float alt = map_altitude(camera);
  camera.z_near = std::clamp(alt * 0.15f, 1e-5f, 0.1f);
  camera.z_far = camera.distance + 3.f * r + 40.f;
}

OrbitControlConfig map_control_config() noexcept {
  OrbitControlConfig c;
  c.zoom_altitude = true;
  c.zoom_per_wheel = 0.22f;
  c.min_distance = 1.f + k_map_min_altitude;
  c.max_distance = 1.f + k_map_max_altitude;
  return c;
}

bool project_lat_lon(const OrbitCamera& camera, int width, int height,
                     double lat_deg, double lon_deg, float& px, float& py,
                     const SurfaceHeightFn& height_fn) noexcept {
  if (width <= 0 || height <= 0) {
    return false;
  }
  const Vec3 n = lat_lon_to_unit(lat_deg, lon_deg);
  float r = camera.surface_radius;
  if (height_fn) {
    r += height_fn(lat_deg, lon_deg, map_exaggeration(camera));
  }
  const Vec3 eye = camera.eye_position() - camera.target;
  // Past the horizon of the (unit) globe.
  if (dot(n, eye) <= camera.surface_radius) {
    return false;
  }
  const Vec3 p = camera.target + n * r;
  const float aspect = static_cast<float>(width) / static_cast<float>(height);
  if (!project_to_pixel(camera.view_projection_matrix(aspect), p, width,
                        height, px, py)) {
    return false;
  }
  return px >= 0.f && py >= 0.f && px < static_cast<float>(width) &&
         py < static_cast<float>(height);
}

void shade_rings(gsg::draw::Image& image, const OrbitCamera& camera,
                 const std::vector<LatLonRing>& rings, gsg::draw::Rgba color,
                 const SurfaceHeightFn& height_fn) {
  const int w = image.width();
  const int h = image.height();
  if (w <= 0 || h <= 0 || color.a == 0) {
    return;
  }
  const Mat4 vp = camera.view_projection_matrix(static_cast<float>(w) / static_cast<float>(h));
  const Vec3 eye = camera.eye_position() - camera.target;
  const float exaggeration = map_exaggeration(camera);
  struct Edge {
    float x0, y0, x1, y1;
  };
  std::vector<Edge> edges;
  std::vector<std::array<float, 2>> pts;
  float top = static_cast<float>(h);
  float bottom = 0.f;
  for (const auto& ring : rings) {
    // Full outlines run to tens of thousands of points: keep one per step of
    // ground. By distance, not by count, so corners on sparse stretches
    // (straight borders beside a detailed coast) survive.
    float lat0 = 90.f;
    float lat1 = -90.f;
    float lon0 = 180.f;
    float lon1 = -180.f;
    for (const auto& p : ring.points) {
      lat0 = std::min(lat0, p.latitude_deg);
      lat1 = std::max(lat1, p.latitude_deg);
      lon0 = std::min(lon0, p.longitude_deg);
      lon1 = std::max(lon1, p.longitude_deg);
    }
    const float step = std::max(lat1 - lat0, lon1 - lon0) / 400.f;
    const LatLon* kept = nullptr;
    pts.clear();
    for (const auto& p : ring.points) {
      if (kept != nullptr && std::abs(p.latitude_deg - kept->latitude_deg) < step &&
          std::abs(p.longitude_deg - kept->longitude_deg) < step) {
        continue;
      }
      kept = &p;
      const Vec3 n = lat_lon_to_unit(p.latitude_deg, p.longitude_deg);
      float x = 0.f;
      float y = 0.f;
      if (dot(n, eye) <= camera.surface_radius) {
        continue;
      }
      float r = camera.surface_radius;
      if (height_fn) {
        r += height_fn(p.latitude_deg, p.longitude_deg, exaggeration);
      }
      if (project_to_pixel(vp, camera.target + n * r, w, h, x, y)) {
        pts.push_back({x, y});
      }
    }
    if (pts.size() < 3) {
      continue;
    }
    for (std::size_t i = 0; i < pts.size(); ++i) {
      const auto& a = pts[i];
      const auto& b = pts[(i + 1) % pts.size()];
      if (a[1] != b[1]) {
        edges.push_back({a[0], a[1], b[0], b[1]});
        top = std::min({top, a[1], b[1]});
        bottom = std::max({bottom, a[1], b[1]});
      }
    }
  }
  if (edges.empty()) {
    return;
  }
  const int y0 = static_cast<int>(std::clamp(std::floor(top), 0.f, static_cast<float>(h)));
  const int y1 = static_cast<int>(std::clamp(std::ceil(bottom), 0.f, static_cast<float>(h)));
  std::vector<float> cross;
  for (int y = y0; y < y1; ++y) {
    const float sy = static_cast<float>(y) + 0.5f;
    cross.clear();
    for (const auto& e : edges) {
      if ((e.y0 <= sy) != (e.y1 <= sy)) {
        cross.push_back(e.x0 + (sy - e.y0) * (e.x1 - e.x0) / (e.y1 - e.y0));
      }
    }
    std::sort(cross.begin(), cross.end());
    for (std::size_t i = 0; i + 1 < cross.size(); i += 2) {
      const auto edge_px = [w](float x) {
        return static_cast<int>(std::clamp(std::ceil(x - 0.5f), 0.f, static_cast<float>(w)));
      };
      const int x1 = edge_px(cross[i + 1]);
      for (int x = edge_px(cross[i]); x < x1; ++x) {
        std::uint8_t* p =
            image.bytes().data() + (static_cast<std::size_t>(y) * w + static_cast<std::size_t>(x)) * 4;
        if (p[3] == 0) {
          p[0] = color.r;
          p[1] = color.g;
          p[2] = color.b;
          p[3] = color.a;
        } else if (p[3] == 255) {
          const int a = color.a;
          p[0] = static_cast<std::uint8_t>((color.r * a + p[0] * (255 - a)) / 255);
          p[1] = static_cast<std::uint8_t>((color.g * a + p[1] * (255 - a)) / 255);
          p[2] = static_cast<std::uint8_t>((color.b * a + p[2] * (255 - a)) / 255);
        }
      }
    }
  }
}

}  // namespace gsg::globe
