#pragma once

#include "gsg/globe/camera.hpp"
#include "gsg/globe/math.hpp"

#include <optional>

namespace gsg::globe {

/// Geographic convention for sphere picks (unit sphere at `camera.target`):
///
/// - **+Y** = north pole → latitude **+90°**
/// - **-Y** = south pole → latitude **-90°**
/// - Latitude = `asin(n_y)` in degrees, range **[-90, 90]**
/// - Longitude **0°** along **+X** (relative to target), increasing toward **+Z**
///   (right-hand around +Y), matching the UV sphere's θ in `make_uv_sphere`
/// - Longitude = `atan2(n_z, n_x)` in degrees, range **(-180, 180]**
///
/// `n` is the unit vector from sphere center to the hit point.
struct GlobeHit {
  float latitude_deg = 0.f;
  float longitude_deg = 0.f;
  Vec3 point{};   ///< World-space hit on the sphere surface
  float t = 0.f;  ///< Ray parameter: origin + t * direction
};

struct Ray {
  Vec3 origin{};
  Vec3 direction{};  ///< Should be unit length
};

/// Build a world-space ray through pixel center `(pixel_x + 0.5, pixel_y + 0.5)`.
[[nodiscard]] Ray ray_from_pixel(const OrbitCamera& camera, int pixel_x,
                                 int pixel_y, int image_width,
                                 int image_height) noexcept;

/// Intersect ray with a sphere at `center` with `radius`. Nearest positive hit.
[[nodiscard]] std::optional<float> intersect_sphere(const Ray& ray, Vec3 center,
                                                    float radius) noexcept;

/// Pixel → ray → sphere pick. Sphere is centered at `camera.target` with
/// `radius` (default 1). Empty optional on a miss.
[[nodiscard]] std::optional<GlobeHit> pick_globe(
    const OrbitCamera& camera, int pixel_x, int pixel_y, int image_width,
    int image_height, float radius = 1.f) noexcept;

/// Convert a unit direction from the sphere center into lat/lon (degrees).
void direction_to_lat_lon(Vec3 unit_from_center, float& latitude_deg,
                          float& longitude_deg) noexcept;

}  // namespace gsg::globe
