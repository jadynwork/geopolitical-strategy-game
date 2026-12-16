#include "gsg/globe/controls.hpp"

#include <algorithm>
#include <cmath>

namespace gsg::globe {

void apply_orbit_controls(OrbitCamera& camera, const OrbitControlInput& input,
                          const OrbitControlConfig& config) noexcept {
  if (input.primary_down) {
    // Drag right → +yaw; drag down → −pitch (camera lowers).
    camera.yaw_radians += input.dx * config.yaw_per_pixel;
    camera.pitch_radians -= input.dy * config.pitch_per_pixel;
  }

  const float limit = std::abs(config.pitch_limit);
  camera.pitch_radians =
      std::clamp(camera.pitch_radians, -limit, limit);

  if (input.wheel_delta != 0.f) {
    const float factor =
        std::exp(-input.wheel_delta * config.zoom_per_wheel);
    camera.distance *= factor;
  }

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

}  // namespace gsg::globe
