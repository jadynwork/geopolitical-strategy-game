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
  /// Map tilt (0 = straight down at the globe). When > 0 the camera looks at
  /// the surface point under (yaw, pitch) from `distance - surface_radius`
  /// above it, leaned back toward the south by this angle, so close zooms
  /// read as an angled operational map. See gsg/globe/map_view.hpp.
  float tilt_radians = 0.f;
  /// Compass direction the tilted view faces (0 = north, + = turned east).
  /// Only applies while tilted; it fades out with the tilt so the untilted
  /// globe always has north up.
  float heading_radians = 0.f;
  /// Extra lean the player added on top of the zoom's automatic tilt
  /// (see update_map_camera). Radians, may be negative.
  float tilt_bias_radians = 0.f;
  float surface_radius = 1.f;

  /// Heading actually used for the view: `heading_radians` faded in over the
  /// first few degrees of tilt.
  [[nodiscard]] float effective_heading() const noexcept;
  /// Unit tangent at the focus point the tilted view faces (local north
  /// turned by the effective heading).
  [[nodiscard]] Vec3 view_forward() const noexcept;

  /// Unit direction from `target` toward the point the camera orbits over.
  [[nodiscard]] Vec3 focus_direction() const noexcept;
  /// Point the view is aimed at: `target` when untilted, else the surface
  /// point under the camera.
  [[nodiscard]] Vec3 look_target() const noexcept;
  /// Up hint used for the look-at basis (world +Y, or local north when tilted).
  [[nodiscard]] Vec3 up_hint() const noexcept;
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
