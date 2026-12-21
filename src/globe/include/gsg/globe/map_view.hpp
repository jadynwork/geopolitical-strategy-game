#pragma once

#include "gsg/draw/image.hpp"
#include "gsg/globe/border_overlay.hpp"
#include "gsg/globe/camera.hpp"
#include "gsg/globe/controls.hpp"
#include "gsg/globe/math.hpp"

#include <functional>
#include <vector>

namespace gsg::globe {

/// Map zoom range, in altitude above the unit globe (1 unit = 6371 km).
inline constexpr float k_map_min_altitude = 0.0013f;  ///< ~8 km: close sector view
inline constexpr float k_map_max_altitude = 19.f;
/// Altitude at or above which the map is fully "globe" (detail 0).
inline constexpr float k_map_globe_altitude = 0.6f;
/// Largest camera lean at the closest zoom (radians, ~50 degrees).
inline constexpr float k_map_max_tilt = 0.87f;
/// Largest lean the player can set (radians, ~70 degrees).
inline constexpr float k_map_user_max_tilt = 1.22f;

/// Displacement of the ground at (lat, lon) in globe units for the given
/// exaggeration (e.g. TerrainSet::displacement_units). May be empty.
using SurfaceHeightFn = std::function<float(double lat_deg, double lon_deg,
                                            float exaggeration)>;

/// Unit vector for latitude/longitude (same convention as pick.hpp).
[[nodiscard]] Vec3 lat_lon_to_unit(double lat_deg, double lon_deg) noexcept;

[[nodiscard]] float map_altitude(const OrbitCamera& camera) noexcept;

/// 0 at the whole-globe view, 1 at the closest regional zoom (log scale).
/// Badges and labels should key off this, not raw distances.
[[nodiscard]] float map_detail(const OrbitCamera& camera) noexcept;

/// Vertical exaggeration of relief for this zoom (1 far away, 3 close).
[[nodiscard]] float map_exaggeration(const OrbitCamera& camera) noexcept;

/// Tilt the camera for its zoom and fit near/far planes. `ground_units` is
/// the ground displacement under the camera; the camera is kept above it.
void update_map_camera(OrbitCamera& camera, float ground_units = 0.f) noexcept;

/// Wheel/drag settings for the map (altitude zoom over the full range).
[[nodiscard]] OrbitControlConfig map_control_config() noexcept;

/// Pixel position of (lat, lon) on the ground. False when the point is past
/// the horizon, behind the camera, or outside the image.
[[nodiscard]] bool project_lat_lon(const OrbitCamera& camera, int width,
                                   int height, double lat_deg, double lon_deg,
                                   float& px, float& py,
                                   const SurfaceHeightFn& height_fn = {}) noexcept;

/// Fills the ground inside the rings with one translucent colour (even-odd,
/// so holes stay open). Unlike project_lat_lon, points outside the image
/// count, so an area that runs off the screen is still filled up to the
/// edge. Rings partly behind the horizon are cut where they leave sight. On
/// a transparent HUD image, pixels already drawn are left alone.
void shade_rings(gsg::draw::Image& image, const OrbitCamera& camera,
                 const std::vector<LatLonRing>& rings, gsg::draw::Rgba color,
                 const SurfaceHeightFn& height_fn = {});

}  // namespace gsg::globe
