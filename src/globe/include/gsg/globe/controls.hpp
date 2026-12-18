#pragma once

#include "gsg/globe/camera.hpp"
#include "gsg/globe/math.hpp"

namespace gsg::globe {

/// Plain pointer/wheel values from a window layer (not Win32 messages).
struct OrbitControlInput {
  float dx = 0.f;           ///< Pointer delta X in pixels (+ right)
  float dy = 0.f;           ///< Pointer delta Y in pixels (+ down)
  float wheel_delta = 0.f;  ///< + zooms in (decreases distance)
  bool primary_down = false;
};

struct OrbitControlConfig {
  float yaw_per_pixel = 0.005f;
  float pitch_per_pixel = 0.005f;
  float zoom_per_wheel = 0.15f;  ///< Multiplicative step: distance *= exp(-w*s)
  float min_distance = 1.5f;
  float max_distance = 20.f;
  /// Wheel scales altitude (distance - surface_radius) instead of distance.
  bool zoom_altitude = false;
  /// Pitch stays strictly inside (-π/2, π/2) so the camera cannot flip poles.
  float pitch_limit = 1.5607963f;  ///< ~π/2 - 0.01
};

/// Applies drag (yaw/pitch) and wheel zoom to an orbit camera.
/// Drag only runs while `primary_down` is true. Wheel always applies.
void apply_orbit_controls(OrbitCamera& camera, const OrbitControlInput& input,
                          const OrbitControlConfig& config = {}) noexcept;

/// Apply wheel zoom only (no yaw/pitch). Used alongside grab-orbit.
void apply_orbit_zoom(OrbitCamera& camera, float wheel_delta,
                      const OrbitControlConfig& config = {}) noexcept;

/// Grab-point orbit: rotate yaw/pitch so `grab_point` (world, on the sphere)
/// stays under pixel `(pixel_x, pixel_y)`. Re-derives yaw/pitch from the eye
/// with world +Y up (no roll). Pitch is clamped only to prevent pole flips.
/// Returns false if the gesture cannot be applied (degenerate geometry).
[[nodiscard]] bool apply_grab_orbit(OrbitCamera& camera, Vec3 grab_point,
                                    int pixel_x, int pixel_y, int image_width,
                                    int image_height, float radius = 1.f,
                                    const OrbitControlConfig& config = {}) noexcept;

}  // namespace gsg::globe
