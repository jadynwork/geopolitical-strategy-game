#pragma once

#include "gsg/draw/image.hpp"
#include "gsg/globe/camera.hpp"
#include "gsg/globe/math.hpp"

#include <cstdint>
#include <vector>

namespace gsg::globe {

/// Planets in the decorative solar-system backdrop.
/// Earth is the playable globe — no second Earth body is drawn.
enum class Planet : std::uint8_t {
  Mercury = 0,
  Venus,
  Earth,
  Mars,
  Jupiter,
  Saturn,
  Uranus,
  Neptune,
  Count
};

[[nodiscard]] double planet_orbital_period_days(Planet planet) noexcept;
[[nodiscard]] float planet_orbit_radius_au(Planet planet) noexcept;
[[nodiscard]] int day_of_year(std::int32_t year, std::uint8_t month,
                              std::uint8_t day) noexcept;
[[nodiscard]] double absolute_day_index(std::int32_t year,
                                        int day_of_year) noexcept;
[[nodiscard]] double planet_mean_anomaly_radians(Planet planet,
                                                 std::int32_t year,
                                                 int day_of_year) noexcept;

/// World-space sun position used for orbits and Earth lighting (Earth at origin).
[[nodiscard]] Vec3 solar_sun_position() noexcept;

/// World-space position of the drawn sun billboard. Same sky direction as
/// `solar_sun_position`, pushed farther from Earth so the disk clears the
/// globe mesh limb without moving planet orbits.
[[nodiscard]] Vec3 solar_sun_draw_position() noexcept;

/// World radius of the decorative sun sphere.
[[nodiscard]] float solar_sun_radius() noexcept;

/// World radius of a backdrop planet body (Earth unused).
[[nodiscard]] float solar_body_radius(Planet planet) noexcept;

/// World-space center of a planet on its date-driven orbit around the sun.
[[nodiscard]] Vec3 solar_planet_position(Planet planet, std::int32_t year,
                                         int day_of_year) noexcept;

/// Unit axes of the orbital plane (near-edge-on when viewed from the default
/// camera on +X).
void solar_orbit_plane_axes(Vec3& out_u, Vec3& out_v) noexcept;

/// Direction from Earth toward the sun (for globe lighting).
[[nodiscard]] Vec3 solar_earth_light_direction() noexcept;

/// RGB albedo 0..1 for a backdrop planet (simple GPU-friendly colors).
void solar_planet_albedo_rgb(Planet planet, float out_rgb[3]) noexcept;

struct SpaceBackdropStyle {
  gsg::draw::Rgba void_color{6, 8, 14, 255};
  gsg::draw::Rgba star_dim{120, 130, 150, 255};
  gsg::draw::Rgba star_bright{230, 235, 245, 255};
  gsg::draw::Rgba sun_core{255, 230, 120, 255};
  gsg::draw::Rgba sun_glow{255, 160, 40, 255};
  int star_count = 520;
  std::uint32_t star_seed = 0xC0FFEEU;
};

/// Interleaved position + normal + RGB for GPU space backdrop uploads.
/// For billboard quads: pos = center, nrm.xy = corner (±1), nrm.z = radius.
struct SpaceBackdropVertex {
  float x = 0.f;
  float y = 0.f;
  float z = 0.f;
  float nx = 0.f;
  float ny = 0.f;
  float nz = 1.f;
  float r = 1.f;
  float g = 1.f;
  float b = 1.f;
};

/// World-space GPU meshes for the solar backdrop. Stars are static; sun and
/// planet billboards move with the simulation date. Camera motion only needs
/// view-projection — billboards face the eye in the vertex shader so planets
/// stay round from every angle. Orbit ellipses are omitted.
struct SpaceBackdropGpuMeshes {
  std::vector<SpaceBackdropVertex> stars;  ///< Point list
  std::vector<SpaceBackdropVertex> sun;    ///< Billboard quad (emissive core)
  std::vector<std::uint32_t> sun_indices;
  std::vector<SpaceBackdropVertex> sun_glow;  ///< Larger soft glow billboard
  std::vector<std::uint32_t> sun_glow_indices;
  std::vector<SpaceBackdropVertex> bodies;  ///< Planet billboard quads
  std::vector<std::uint32_t> body_indices;
  std::vector<SpaceBackdropVertex> rings;  ///< Saturn ring line list
  std::vector<std::uint32_t> ring_indices;
};

/// Build world-space GPU meshes for the backdrop at `year`/`day_of_year`.
[[nodiscard]] SpaceBackdropGpuMeshes build_space_backdrop_gpu_meshes(
    std::int32_t year, int day_of_year,
    const SpaceBackdropStyle& style = {}) noexcept;

/// Draw the solar-system backdrop in **world space** through `camera`.
/// Stars, sun, and planets move when the camera orbits or zooms.
/// Earth is not drawn as a second body. Date advances orbital positions.
void draw_space_backdrop(gsg::draw::Image& image, const OrbitCamera& camera,
                         std::int32_t year, int day_of_year,
                         const SpaceBackdropStyle& style = {}) noexcept;

/// Legacy helper: uses a default framing camera. Prefer the camera overload.
void draw_space_backdrop(gsg::draw::Image& image, std::int32_t year,
                         int day_of_year,
                         const SpaceBackdropStyle& style = {}) noexcept;

}  // namespace gsg::globe
