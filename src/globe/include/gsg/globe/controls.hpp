#pragma once

#include "gsg/globe/camera.hpp"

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
  /// Pitch stays strictly inside (-π/2, π/2) so the camera cannot flip poles.
  float pitch_limit = 1.5607963f;  ///< ~π/2 - 0.01
};

/// Applies drag (yaw/pitch) and wheel zoom to an orbit camera.
/// Drag only runs while `primary_down` is true. Wheel always applies.
void apply_orbit_controls(OrbitCamera& camera, const OrbitControlInput& input,
                          const OrbitControlConfig& config = {}) noexcept;

}  // namespace gsg::globe
