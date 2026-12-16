#include "gsg/globe/solar.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace gsg::globe {
namespace {

constexpr double k_pi = 3.14159265358979323846;
constexpr double k_two_pi = 2.0 * k_pi;

// Approximate sidereal periods (Earth days).
constexpr double k_periods[static_cast<int>(Planet::Count)] = {
    87.969,    // Mercury
    224.701,   // Venus
    365.256,   // Earth
    686.980,   // Mars
    4332.589,  // Jupiter
    10759.22,  // Saturn
    30685.4,   // Uranus
    60189.0,   // Neptune
};

// Artistic radii so outer planets stay on-screen (not real AU ratios).
constexpr float k_radii_au[static_cast<int>(Planet::Count)] = {
    0.38f, 0.55f, 0.72f, 0.92f, 1.28f, 1.55f, 1.82f, 2.08f,
};

// Muted planet body colors (readable on dark space).
constexpr gsg::draw::Rgba k_body_color[static_cast<int>(Planet::Count)] = {
    {180, 170, 150, 255},  // Mercury
    {210, 180, 120, 255},  // Venus
    {70, 130, 200, 255},   // Earth (unused — no body)
    {200, 110, 80, 255},   // Mars
    {210, 170, 130, 255},  // Jupiter
    {200, 180, 120, 255},  // Saturn
    {140, 190, 210, 255},  // Uranus
    {90, 120, 200, 255},   // Neptune
};

constexpr int k_body_radius[static_cast<int>(Planet::Count)] = {
    2, 3, 3, 2, 5, 4, 3, 3,
};

[[nodiscard]] std::uint32_t mix_u32(std::uint32_t x) noexcept {
  x ^= x >> 16;
  x *= 0x7feb352du;
  x ^= x >> 15;
  x *= 0x846ca68bu;
  x ^= x >> 16;
  return x;
}

void put_disk(gsg::draw::Image& image, int cx, int cy, int radius,
              gsg::draw::Rgba color) noexcept {
  if (radius <= 0) {
    image.set(cx, cy, color);
    return;
  }
  const int r2 = radius * radius;
  for (int dy = -radius; dy <= radius; ++dy) {
    for (int dx = -radius; dx <= radius; ++dx) {
      if (dx * dx + dy * dy <= r2) {
        image.set(cx + dx, cy + dy, color);
      }
    }
  }
}

void put_ring(gsg::draw::Image& image, float cx, float cy, float radius,
              gsg::draw::Rgba color, int samples) noexcept {
  if (!(radius > 0.5f) || samples < 8) {
    return;
  }
  for (int i = 0; i < samples; ++i) {
    const double t = k_two_pi * static_cast<double>(i) /
                     static_cast<double>(samples);
    const int x = static_cast<int>(std::lround(cx + radius * std::cos(t)));
    const int y = static_cast<int>(std::lround(cy + radius * std::sin(t)));
    image.set(x, y, color);
  }
}

}  // namespace

double planet_orbital_period_days(Planet planet) noexcept {
  const int i = static_cast<int>(planet);
  if (i < 0 || i >= static_cast<int>(Planet::Count)) {
    return k_periods[static_cast<int>(Planet::Earth)];
  }
  return k_periods[i];
}

float planet_orbit_radius_au(Planet planet) noexcept {
  const int i = static_cast<int>(planet);
  if (i < 0 || i >= static_cast<int>(Planet::Count)) {
    return k_radii_au[static_cast<int>(Planet::Earth)];
  }
  return k_radii_au[i];
}

int day_of_year(std::int32_t year, std::uint8_t month,
                std::uint8_t day) noexcept {
  static constexpr int k_cum[12] = {0,   31,  59,  90,  120, 151,
                                    181, 212, 243, 273, 304, 334};
  if (month < 1) {
    month = 1;
  }
  if (month > 12) {
    month = 12;
  }
  if (day < 1) {
    day = 1;
  }
  int doy = k_cum[month - 1] + static_cast<int>(day);
  const bool leap =
      (year % 400 == 0) || (year % 4 == 0 && year % 100 != 0);
  if (month > 2 && leap) {
    ++doy;
  }
  return doy;
}

double absolute_day_index(std::int32_t year, int doy) noexcept {
  // Approximate day count from year 0-01-01 (good enough for orbit phase).
  const double y = static_cast<double>(year);
  const double leaps = std::floor((y - 1.0) / 4.0) -
                       std::floor((y - 1.0) / 100.0) +
                       std::floor((y - 1.0) / 400.0);
  return y * 365.0 + leaps + static_cast<double>(std::max(1, doy) - 1);
}

double planet_mean_anomaly_radians(Planet planet, std::int32_t year,
                                   int doy) noexcept {
  const double period = planet_orbital_period_days(planet);
  if (!(period > 0.0)) {
    return 0.0;
  }
  // Phase offset so planets are spread on 2000-01-01 (epoch of the game clock).
  constexpr double k_phase0[static_cast<int>(Planet::Count)] = {
      0.80, 1.90, 1.75, 0.40, 0.20, 5.50, 4.10, 5.00,
  };
  const int i = static_cast<int>(planet);
  const double phase0 =
      (i >= 0 && i < static_cast<int>(Planet::Count)) ? k_phase0[i] : 0.0;
  const double days = absolute_day_index(year, doy);
  double turns = days / period;
  turns -= std::floor(turns);
  return std::fmod(phase0 + k_two_pi * turns, k_two_pi);
}

void draw_space_backdrop(gsg::draw::Image& image, std::int32_t year, int doy,
                         const SpaceBackdropStyle& style) noexcept {
  const int w = image.width();
  const int h = image.height();
  if (w <= 0 || h <= 0) {
    return;
  }

  image.clear(style.void_color);

  // Soft cool nebula washes (a few large disks — cheap vs per-pixel loops).
  const int wash_r = std::max(w, h) / 3;
  put_disk(image, w / 5, (h * 2) / 3, wash_r,
           gsg::draw::Rgba{14, 18, 32, 255});
  put_disk(image, (w * 4) / 5, h / 4, wash_r / 2,
           gsg::draw::Rgba{12, 16, 28, 255});

  // Deterministic starfield.
  const int stars = std::max(0, style.star_count);
  for (int i = 0; i < stars; ++i) {
    const std::uint32_t h1 = mix_u32(style.star_seed + static_cast<std::uint32_t>(i) * 747796405u);
    const std::uint32_t h2 = mix_u32(h1 + 2891336453u);
    const int x = static_cast<int>(h1 % static_cast<std::uint32_t>(w));
    const int y = static_cast<int>(h2 % static_cast<std::uint32_t>(h));
    const bool bright = (h2 & 7u) == 0u;
    image.set(x, y, bright ? style.star_bright : style.star_dim);
    if (bright && (h1 & 3u) == 0u) {
      // Tiny cross sparkle on a few stars.
      image.set(x + 1, y, style.star_dim);
      image.set(x - 1, y, style.star_dim);
      image.set(x, y + 1, style.star_dim);
      image.set(x, y - 1, style.star_dim);
    }
  }

  // Solar-system diagram sits left-of-center so the playable Earth globe
  // (screen center) is not covered by the sun / planet dots.
  const float scale = 0.16f * static_cast<float>(std::min(w, h));
  const float sun_x = 0.22f * static_cast<float>(w);
  const float sun_y = 0.58f * static_cast<float>(h);
  const int sun_ix = static_cast<int>(std::lround(sun_x));
  const int sun_iy = static_cast<int>(std::lround(sun_y));

  put_disk(image, sun_ix, sun_iy, 10, style.sun_glow);
  put_disk(image, sun_ix, sun_iy, 6, style.sun_core);
  put_disk(image, sun_ix, sun_iy, 3, gsg::draw::Rgba{255, 245, 210, 255});

  for (int p = 0; p < static_cast<int>(Planet::Count); ++p) {
    const auto planet = static_cast<Planet>(p);
    const float au = planet_orbit_radius_au(planet);
    const float radius = au * scale;
    const int samples =
        std::clamp(static_cast<int>(radius * 6.f), 48, 360);
    const auto ring_color =
        (planet == Planet::Earth) ? style.earth_orbit : style.orbit_ring;
    put_ring(image, sun_x, sun_y, radius, ring_color, samples);

    if (planet == Planet::Earth) {
      // Orbit only — the shaded globe is Earth.
      continue;
    }

    const double ang = planet_mean_anomaly_radians(planet, year, doy);
    const int px =
        static_cast<int>(std::lround(sun_x + radius * std::cos(ang)));
    const int py =
        static_cast<int>(std::lround(sun_y + radius * std::sin(ang)));
    put_disk(image, px, py, k_body_radius[p], k_body_color[p]);
  }
}

}  // namespace gsg::globe
