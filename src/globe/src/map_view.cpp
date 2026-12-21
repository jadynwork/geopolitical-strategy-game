#include "gsg/globe/map_view.hpp"

#include <algorithm>
#include <cmath>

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

}  // namespace gsg::globe
