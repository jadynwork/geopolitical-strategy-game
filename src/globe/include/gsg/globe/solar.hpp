#pragma once

#include "gsg/draw/image.hpp"

#include <cstdint>

namespace gsg::globe {

/// Planets drawn on the decorative solar-system backdrop.
/// Earth is the playable globe — its orbit is drawn, but no second Earth body.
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

/// Sidereal orbital period in Earth days (mean).
[[nodiscard]] double planet_orbital_period_days(Planet planet) noexcept;

/// Artistic orbital radius in abstract AU (not real distance ratios).
[[nodiscard]] float planet_orbit_radius_au(Planet planet) noexcept;

/// Day of year in 1..366 for a Gregorian Y-M-D (month 1–12).
[[nodiscard]] int day_of_year(std::int32_t year, std::uint8_t month,
                              std::uint8_t day) noexcept;

/// Absolute day count from a fixed epoch (year 0 Jan 1), for orbit phase.
[[nodiscard]] double absolute_day_index(std::int32_t year, int day_of_year) noexcept;

/// Mean orbital phase in radians at the given calendar day.
/// Periods are relative: Mercury advances fastest, Neptune slowest.
[[nodiscard]] double planet_mean_anomaly_radians(Planet planet, std::int32_t year,
                                                 int day_of_year) noexcept;

struct SpaceBackdropStyle {
  /// Deep space fill.
  gsg::draw::Rgba void_color{6, 8, 14, 255};
  gsg::draw::Rgba star_dim{90, 100, 120, 255};
  gsg::draw::Rgba star_bright{210, 220, 235, 255};
  gsg::draw::Rgba sun_core{255, 220, 140, 255};
  gsg::draw::Rgba sun_glow{255, 170, 70, 255};
  gsg::draw::Rgba orbit_ring{70, 85, 110, 255};
  gsg::draw::Rgba earth_orbit{90, 120, 150, 255};
  /// How many procedural stars (deterministic from seed).
  int star_count = 420;
  std::uint32_t star_seed = 0xC0FFEEU;
};

/// Fill `image` with a cinematic space backdrop: starfield, large glowing sun,
/// near-edge-on perspective orbit ellipses, and orthographic 3D shaded planet
/// spheres with procedural surfaces (no textures). Scene spreads across the
/// window around the playable Earth globe. Earth gets an orbit only (no second
/// body). Positions follow `year` + `day_of_year` from the 2000-01-01 epoch.
/// Rebuild when the sim date changes; cache across drag frames.
void draw_space_backdrop(gsg::draw::Image& image, std::int32_t year,
                         int day_of_year,
                         const SpaceBackdropStyle& style = {}) noexcept;

}  // namespace gsg::globe
