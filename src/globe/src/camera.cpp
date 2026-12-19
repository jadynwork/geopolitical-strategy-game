#include "gsg/globe/camera.hpp"

#include <algorithm>
#include <cmath>

namespace gsg::globe {

Vec3 OrbitCamera::focus_direction() const noexcept {
  constexpr float k_half_pi = 1.5707963267948966f;
  const float pitch =
      std::clamp(pitch_radians, -k_half_pi + 0.01f, k_half_pi - 0.01f);
  const float cp = std::cos(pitch);
  const float sp = std::sin(pitch);
  const float cy = std::cos(yaw_radians);
  const float sy = std::sin(yaw_radians);
  // Y-up: yaw around Y, pitch elevates.
  return Vec3{cp * sy, sp, cp * cy};
}

namespace {

/// Local north at unit direction `d` (tangent toward +Y).
Vec3 local_north(Vec3 d) noexcept {
  const Vec3 y{0.f, 1.f, 0.f};
  Vec3 n = y - d * dot(y, d);
  const float len = length(n);
  return len > 1e-6f ? n * (1.f / len) : Vec3{1.f, 0.f, 0.f};
}

}  // namespace

float OrbitCamera::effective_heading() const noexcept {
  // Full heading from ~8 degrees of tilt; none when looking straight down,
  // so the globe view keeps north up and the switch is seamless.
  const float t = std::clamp(tilt_radians / 0.14f, 0.f, 1.f);
  return heading_radians * t;
}

Vec3 OrbitCamera::view_forward() const noexcept {
  const Vec3 d = focus_direction();
  const Vec3 north = local_north(d);
  const Vec3 east = normalize(cross(north, d));
  const float h = effective_heading();
  return north * std::cos(h) + east * std::sin(h);
}

Vec3 OrbitCamera::look_target() const noexcept {
  if (tilt_radians <= 0.f) {
    return target;
  }
  return target + focus_direction() * surface_radius;
}

Vec3 OrbitCamera::up_hint() const noexcept {
  if (tilt_radians <= 0.f) {
    return Vec3{0.f, 1.f, 0.f};
  }
  // Local north (turned by the heading): same screen orientation as world
  // +Y when untilted, and never parallel to the view direction for tilts
  // below 90 degrees.
  return view_forward();
}

Vec3 OrbitCamera::eye_position() const noexcept {
  const float dist = distance > 0.01f ? distance : 0.01f;
  const Vec3 d = focus_direction();
  if (tilt_radians <= 0.f) {
    return target + d * dist;
  }
  // Lean back from the focus point toward local south, keeping the same
  // straight-line range as the untilted altitude.
  const float alt = std::max(dist - surface_radius, 1e-5f);
  const Vec3 back = view_forward() * -1.f;
  const float ct = std::cos(tilt_radians);
  const float st = std::sin(tilt_radians);
  return look_target() + (d * ct + back * st) * alt;
}

Mat4 OrbitCamera::view_matrix() const noexcept {
  return mat4_look_at(eye_position(), look_target(), up_hint());
}

Mat4 OrbitCamera::projection_matrix(float aspect) const noexcept {
  const float a = aspect > 0.f ? aspect : 1.f;
  return mat4_perspective(fovy_radians, a, z_near, z_far);
}

Mat4 OrbitCamera::view_projection_matrix(float aspect) const noexcept {
  return mat4_multiply(projection_matrix(aspect), view_matrix());
}

bool project_to_pixel(const Mat4& view_proj, Vec3 world, int image_width,
                      int image_height, float& out_x, float& out_y) noexcept {
  if (image_width <= 0 || image_height <= 0) {
    return false;
  }
  const Vec4 clip =
      mat4_mul_vec4(view_proj, Vec4{world.x, world.y, world.z, 1.f});
  if (!(clip.w > 0.f) || !std::isfinite(clip.w)) {
    return false;
  }
  const float inv_w = 1.f / clip.w;
  const float ndc_x = clip.x * inv_w;
  const float ndc_y = clip.y * inv_w;
  if (!std::isfinite(ndc_x) || !std::isfinite(ndc_y)) {
    return false;
  }
  out_x = (ndc_x * 0.5f + 0.5f) * static_cast<float>(image_width);
  out_y = (1.f - (ndc_y * 0.5f + 0.5f)) * static_cast<float>(image_height);
  return true;
}

}  // namespace gsg::globe
