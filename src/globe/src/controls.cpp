#include "gsg/globe/controls.hpp"

#include "gsg/globe/pick.hpp"

#include <algorithm>
#include <cmath>

namespace gsg::globe {
namespace {

void clamp_distance(OrbitCamera& camera,
                    const OrbitControlConfig& config) noexcept {
  float min_d = config.min_distance;
  float max_d = config.max_distance;
  if (min_d > max_d) {
    std::swap(min_d, max_d);
  }
  if (min_d < 0.01f) {
    min_d = 0.01f;
  }
  camera.distance = std::clamp(camera.distance, min_d, max_d);
}

void clamp_pitch(OrbitCamera& camera,
                 const OrbitControlConfig& config) noexcept {
  const float limit = std::abs(config.pitch_limit);
  camera.pitch_radians = std::clamp(camera.pitch_radians, -limit, limit);
}

/// Rotate `v` by the minimal rotation that takes unit `from` onto unit `to`.
Vec3 rotate_aligning(Vec3 from, Vec3 to, Vec3 v) noexcept {
  from = normalize(from);
  to = normalize(to);
  const float c = std::clamp(dot(from, to), -1.f, 1.f);
  if (c > 0.999999f) {
    return v;
  }
  if (c < -0.999999f) {
    Vec3 axis = cross(from, Vec3{0.f, 1.f, 0.f});
    if (length(axis) < 1e-4f) {
      axis = cross(from, Vec3{1.f, 0.f, 0.f});
    }
    axis = normalize(axis);
    // 180° Rodrigues: v' = 2 (axis·v) axis - v
    return axis * (2.f * dot(axis, v)) - v;
  }
  const Vec3 axis = normalize(cross(from, to));
  const float s = std::sqrt(std::max(0.f, 1.f - c * c));
  return v * c + cross(axis, v) * s + axis * (dot(axis, v) * (1.f - c));
}

bool offset_to_yaw_pitch(Vec3 offset, float& yaw, float& pitch) noexcept {
  const float dist = length(offset);
  if (dist < 1e-6f) {
    return false;
  }
  const Vec3 d = offset * (1.f / dist);
  pitch = std::asin(std::clamp(d.y, -1.f, 1.f));
  yaw = std::atan2(d.x, d.z);
  return std::isfinite(yaw) && std::isfinite(pitch);
}

/// Sphere point under the cursor, or the limb point when the ray misses.
bool cursor_sphere_point(const OrbitCamera& camera, int pixel_x, int pixel_y,
                         int image_width, int image_height, float radius,
                         Vec3& out) noexcept {
  if (const auto hit = pick_globe(camera, pixel_x, pixel_y, image_width,
                                  image_height, radius)) {
    out = hit->point;
    return true;
  }
  // Ray misses the disk: project the closest approach onto the sphere surface
  // so limb drags still track instead of stalling or flipping.
  const Ray ray =
      ray_from_pixel(camera, pixel_x, pixel_y, image_width, image_height);
  const Vec3 oc = ray.origin - camera.target;
  const float t = -dot(oc, ray.direction);
  const Vec3 closest = ray.origin + ray.direction * t;
  Vec3 from_c = closest - camera.target;
  const float len = length(from_c);
  if (len < 1e-8f || !(radius > 0.f)) {
    return false;
  }
  out = camera.target + from_c * (radius / len);
  return true;
}

}  // namespace

void apply_orbit_zoom(OrbitCamera& camera, float wheel_delta,
                      const OrbitControlConfig& config) noexcept {
  if (wheel_delta != 0.f) {
    const float factor = std::exp(-wheel_delta * config.zoom_per_wheel);
    if (config.zoom_altitude) {
      // Scale height above the surface, so each notch feels the same from
      // orbit down to a few kilometres.
      const float r = camera.surface_radius;
      camera.distance = r + (camera.distance - r) * factor;
    } else {
      camera.distance *= factor;
    }
  }
  clamp_distance(camera, config);
}

void apply_orbit_controls(OrbitCamera& camera, const OrbitControlInput& input,
                          const OrbitControlConfig& config) noexcept {
  if (input.primary_down) {
    // Drag right → +yaw; drag down → −pitch (camera lowers).
    camera.yaw_radians += input.dx * config.yaw_per_pixel;
    camera.pitch_radians -= input.dy * config.pitch_per_pixel;
  }

  clamp_pitch(camera, config);
  apply_orbit_zoom(camera, input.wheel_delta, config);
}

bool apply_grab_orbit(OrbitCamera& camera, Vec3 grab_point, int pixel_x,
                      int pixel_y, int image_width, int image_height,
                      float radius, const OrbitControlConfig& config) noexcept {
  Vec3 cursor_point{};
  if (!cursor_sphere_point(camera, pixel_x, pixel_y, image_width, image_height,
                           radius, cursor_point)) {
    return false;
  }

  const Vec3 grab_dir = normalize(grab_point - camera.target);
  const Vec3 cursor_dir = normalize(cursor_point - camera.target);
  if (length(grab_dir) < 1e-6f || length(cursor_dir) < 1e-6f) {
    return false;
  }

  // Rotate the orbit direction so the grab direction moves onto the cursor
  // direction (object would rotate cursor→grab; camera takes the inverse).
  // The focus direction equals the eye offset when the camera is untilted.
  const Vec3 offset = camera.focus_direction();
  const Vec3 new_offset = rotate_aligning(cursor_dir, grab_dir, offset);

  float yaw = camera.yaw_radians;
  float pitch = camera.pitch_radians;
  if (!offset_to_yaw_pitch(new_offset, yaw, pitch)) {
    return false;
  }

  camera.yaw_radians = yaw;
  camera.pitch_radians = pitch;
  // Prefer keeping the grab under the cursor; only clamp pitch to avoid a
  // sudden Y-up look-at flip at the poles.
  clamp_pitch(camera, config);
  return true;
}

}  // namespace gsg::globe
