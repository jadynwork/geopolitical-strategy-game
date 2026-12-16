#pragma once

#include "gsg/globe/math.hpp"

namespace gsg::globe {

/// Orbit camera around a target (default: origin / sphere center).
///
/// Defaults look from **+X** (yaw = π/2, pitch = 0) so the image-center ray
/// hits near latitude 0°, longitude 0° on the unit sphere (see `pick.hpp`).
struct OrbitCamera {
  Vec3 target{0.f, 0.f, 0.f};
  float yaw_radians = 1.570796327f;  ///< Around +Y (default: from +X)
  float pitch_radians = 0.f;         ///< Elevation; clamped in `eye_position`
  float distance = 3.f;
  float fovy_radians = 0.785398163f;  ///< ~45°
  float z_near = 0.1f;
  float z_far = 100.f;

  [[nodiscard]] Vec3 eye_position() const noexcept;
  [[nodiscard]] Mat4 view_matrix() const noexcept;
  [[nodiscard]] Mat4 projection_matrix(float aspect) const noexcept;
  [[nodiscard]] Mat4 view_projection_matrix(float aspect) const noexcept;
};

/// Project world point with `view_proj` to pixel coordinates.
/// Returns false if behind the camera (w <= 0) or non-finite.
[[nodiscard]] bool project_to_pixel(const Mat4& view_proj, Vec3 world,
                                    int image_width, int image_height,
                                    float& out_x, float& out_y) noexcept;

}  // namespace gsg::globe
