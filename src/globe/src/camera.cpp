#include "gsg/globe/camera.hpp"

#include <algorithm>
#include <cmath>

namespace gsg::globe {

Vec3 OrbitCamera::eye_position() const noexcept {
  constexpr float k_half_pi = 1.5707963267948966f;
  const float pitch =
      std::clamp(pitch_radians, -k_half_pi + 0.01f, k_half_pi - 0.01f);
  const float dist = distance > 0.01f ? distance : 0.01f;
  const float cp = std::cos(pitch);
  const float sp = std::sin(pitch);
  const float cy = std::cos(yaw_radians);
  const float sy = std::sin(yaw_radians);
  // Y-up: yaw around Y, pitch elevates.
  const Vec3 offset{dist * cp * sy, dist * sp, dist * cp * cy};
  return target + offset;
}

Mat4 OrbitCamera::view_matrix() const noexcept {
  return mat4_look_at(eye_position(), target, Vec3{0.f, 1.f, 0.f});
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
