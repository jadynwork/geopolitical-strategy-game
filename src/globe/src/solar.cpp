#include "gsg/globe/solar.hpp"

#include "gsg/globe/math.hpp"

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

// Artistic orbit radii (abstract AU) so outer planets stay on-screen.
constexpr float k_radii_au[static_cast<int>(Planet::Count)] = {
    0.38f, 0.55f, 0.72f, 0.92f, 1.28f, 1.55f, 1.82f, 2.08f,
};

// Relative body size vs orbit diagram scale (Earth unused).
constexpr float k_body_scale[static_cast<int>(Planet::Count)] = {
    0.55f, 0.72f, 0.70f, 0.62f, 1.35f, 1.10f, 0.85f, 0.85f,
};

[[nodiscard]] std::uint32_t mix_u32(std::uint32_t x) noexcept {
  x ^= x >> 16;
  x *= 0x7feb352du;
  x ^= x >> 15;
  x *= 0x846ca68bu;
  x ^= x >> 16;
  return x;
}

[[nodiscard]] float hash01(float x, float y) noexcept {
  const auto bits = mix_u32(static_cast<std::uint32_t>(x * 73856093.f) ^
                            static_cast<std::uint32_t>(y * 19349663.f));
  return static_cast<float>(bits & 0xFFFFFFu) / static_cast<float>(0xFFFFFFu);
}

[[nodiscard]] std::uint8_t to_u8(float x) noexcept {
  if (x <= 0.f) {
    return 0;
  }
  if (x >= 1.f) {
    return 255;
  }
  return static_cast<std::uint8_t>(x * 255.f + 0.5f);
}

[[nodiscard]] gsg::draw::Rgba mul_rgb(gsg::draw::Rgba c, float s) noexcept {
  return gsg::draw::Rgba{to_u8((c.r / 255.f) * s), to_u8((c.g / 255.f) * s),
                         to_u8((c.b / 255.f) * s), 255};
}

[[nodiscard]] gsg::draw::Rgba lerp_rgb(gsg::draw::Rgba a, gsg::draw::Rgba b,
                                       float t) noexcept {
  t = std::clamp(t, 0.f, 1.f);
  const float u = 1.f - t;
  return gsg::draw::Rgba{
      to_u8((a.r / 255.f) * u + (b.r / 255.f) * t),
      to_u8((a.g / 255.f) * u + (b.g / 255.f) * t),
      to_u8((a.b / 255.f) * u + (b.b / 255.f) * t), 255};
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

/// Lat [-1,1] from north, lon [0,1) around the sphere (from screen normal).
void sphere_lat_lon(Vec3 n, float& lat01, float& lon01) noexcept {
  lat01 = n.y;  // -1 south … +1 north
  lon01 = static_cast<float>(std::atan2(n.x, n.z) / k_two_pi + 0.5);
}

[[nodiscard]] gsg::draw::Rgba planet_albedo(Planet planet, Vec3 n) noexcept {
  float lat = 0.f;
  float lon = 0.f;
  sphere_lat_lon(n, lat, lon);
  const float abs_lat = std::fabs(lat);

  switch (planet) {
    case Planet::Mercury: {
      // Gray, cratered.
      gsg::draw::Rgba base{150, 145, 138, 255};
      const float crater = hash01(std::floor(lon * 24.f), std::floor(lat * 18.f));
      if (crater > 0.72f) {
        base = lerp_rgb(base, gsg::draw::Rgba{95, 90, 85, 255}, 0.65f);
      } else if (crater > 0.55f) {
        base = lerp_rgb(base, gsg::draw::Rgba{175, 170, 162, 255}, 0.35f);
      }
      const float mottling = 0.85f + 0.15f * hash01(lon * 40.f, lat * 40.f);
      return mul_rgb(base, mottling);
    }
    case Planet::Venus: {
      // Pale cream / yellow, soft cloud bands.
      gsg::draw::Rgba cream{235, 215, 160, 255};
      gsg::draw::Rgba band{220, 190, 120, 255};
      const float bands =
          0.5f + 0.5f * std::sin(lat * 9.f + lon * 2.f);
      return lerp_rgb(cream, band, bands * 0.45f);
    }
    case Planet::Mars: {
      // Rusty orange-red, darker patches, pale polar cap.
      gsg::draw::Rgba rust{190, 95, 55, 255};
      gsg::draw::Rgba dark{120, 55, 35, 255};
      const float patch = hash01(lon * 14.f, lat * 14.f);
      auto c = lerp_rgb(rust, dark, patch > 0.62f ? 0.55f : 0.15f);
      if (abs_lat > 0.78f) {
        c = lerp_rgb(c, gsg::draw::Rgba{230, 225, 215, 255},
                     (abs_lat - 0.78f) / 0.22f);
      }
      return c;
    }
    case Planet::Jupiter: {
      // Cream / tan bands + Great Red Spot.
      gsg::draw::Rgba cream{235, 215, 175, 255};
      gsg::draw::Rgba tan{195, 155, 105, 255};
      const float band = 0.5f + 0.5f * std::sin(lat * 14.f);
      auto c = lerp_rgb(cream, tan, band);
      // Red spot in southern hemisphere.
      const float dlat = lat + 0.28f;
      const float dlon = lon - 0.62f;
      const float spot = dlat * dlat * 18.f + dlon * dlon * 55.f;
      if (spot < 1.f) {
        c = lerp_rgb(c, gsg::draw::Rgba{210, 95, 55, 255}, 1.f - spot);
      }
      return c;
    }
    case Planet::Saturn: {
      // Pale gold bands (rings drawn separately).
      gsg::draw::Rgba gold{225, 200, 145, 255};
      gsg::draw::Rgba shade{190, 165, 115, 255};
      const float band = 0.5f + 0.5f * std::sin(lat * 11.f);
      return lerp_rgb(gold, shade, band * 0.5f);
    }
    case Planet::Uranus: {
      // Pale cyan, mostly smooth.
      gsg::draw::Rgba cyan{165, 215, 220, 255};
      gsg::draw::Rgba soft{140, 195, 205, 255};
      return lerp_rgb(cyan, soft, abs_lat * 0.25f);
    }
    case Planet::Neptune: {
      // Deeper blue, faint bands, darker oval.
      gsg::draw::Rgba deep{55, 95, 195, 255};
      gsg::draw::Rgba band{75, 120, 210, 255};
      const float bands = 0.5f + 0.5f * std::sin(lat * 8.f);
      auto c = lerp_rgb(deep, band, bands * 0.35f);
      const float dlat = lat - 0.15f;
      const float dlon = lon - 0.35f;
      const float spot = dlat * dlat * 22.f + dlon * dlon * 48.f;
      if (spot < 1.f) {
        c = lerp_rgb(c, gsg::draw::Rgba{25, 45, 110, 255}, (1.f - spot) * 0.75f);
      }
      return c;
    }
    case Planet::Earth:
    case Planet::Count:
    default:
      return gsg::draw::Rgba{70, 130, 200, 255};
  }
}

/// Orthographic mini-sphere: same Lambert + limb idea as the playable globe.
void draw_shaded_body(gsg::draw::Image& image, float cx, float cy,
                      float radius_px, Planet planet, Vec3 light_dir) noexcept {
  if (!(radius_px >= 1.5f)) {
    return;
  }
  const int r = static_cast<int>(std::ceil(radius_px));
  const int icx = static_cast<int>(std::lround(cx));
  const int icy = static_cast<int>(std::lround(cy));
  const Vec3 L = normalize(light_dir);
  const Vec3 V{0.f, 0.f, 1.f};
  constexpr float k_ambient = 0.14f;
  constexpr float k_limb = 0.40f;

  for (int dy = -r; dy <= r; ++dy) {
    for (int dx = -r; dx <= r; ++dx) {
      const float fx = (static_cast<float>(icx + dx) - cx) / radius_px;
      const float fy = (static_cast<float>(icy + dy) - cy) / radius_px;
      const float rr = fx * fx + fy * fy;
      if (rr > 1.f) {
        continue;
      }
      const float fz = std::sqrt(std::max(0.f, 1.f - rr));
      const Vec3 n = normalize(Vec3{fx, -fy, fz});  // y flips with screen down
      const auto albedo = planet_albedo(planet, n);
      const float ndotl = std::max(0.f, dot(n, L));
      float intensity = k_ambient + (1.f - k_ambient) * ndotl;
      const float ndotv = std::max(0.f, dot(n, V));
      intensity *= std::max(0.f, 1.f - k_limb * (1.f - ndotv));
      image.set(icx + dx, icy + dy, mul_rgb(albedo, intensity));
    }
  }
}

void draw_saturn_rings(gsg::draw::Image& image, float cx, float cy,
                       float body_r, Vec3 light_dir) noexcept {
  // Flat tilted ring system: ellipse in screen space with a Cassini gap.
  const float tilt = 0.42f;  // foreshortening on Y
  const float inner = body_r * 1.25f;
  const float gap0 = body_r * 1.70f;
  const float gap1 = body_r * 1.85f;
  const float outer = body_r * 2.25f;
  const int samples = std::clamp(static_cast<int>(outer * 10.f), 96, 512);
  const Vec3 L = normalize(light_dir);
  const float lit = std::clamp(0.35f + 0.65f * std::max(0.f, L.z), 0.f, 1.f);

  auto ring_color = [&](float t, bool dark_gap) {
    if (dark_gap) {
      return mul_rgb(gsg::draw::Rgba{90, 80, 60, 255}, 0.25f + 0.2f * lit);
    }
    const auto a = gsg::draw::Rgba{210, 195, 155, 255};
    const auto b = gsg::draw::Rgba{170, 155, 120, 255};
    return mul_rgb(lerp_rgb(a, b, t), 0.45f + 0.45f * lit);
  };

  for (int i = 0; i < samples; ++i) {
    const float ang = static_cast<float>(k_two_pi * i / samples);
    const float c = std::cos(ang);
    const float s = std::sin(ang);
    for (float rad = inner; rad <= outer; rad += 0.75f) {
      const bool in_gap = rad >= gap0 && rad <= gap1;
      if (!in_gap && (static_cast<int>(rad * 4.f) % 3 == 0)) {
        continue;  // sparse fill — keeps rings light, not a solid disc
      }
      const float px = cx + rad * c;
      const float py = cy + rad * s * tilt;
      // Hide the portion that would sit behind the sphere silhouette.
      const float dx = (px - cx) / body_r;
      const float dy = (py - cy) / body_r;
      if (dx * dx + dy * dy < 0.92f && s > 0.05f) {
        continue;  // roughly the far-side arc under the planet
      }
      const int ix = static_cast<int>(std::lround(px));
      const int iy = static_cast<int>(std::lround(py));
      const float t = (rad - inner) / (outer - inner);
      image.set(ix, iy, ring_color(t, in_gap));
    }
  }
}

void draw_sun(gsg::draw::Image& image, float cx, float cy, float radius_px,
              const SpaceBackdropStyle& style) noexcept {
  const int glow_r = static_cast<int>(std::ceil(radius_px * 2.4f));
  const int icx = static_cast<int>(std::lround(cx));
  const int icy = static_cast<int>(std::lround(cy));
  for (int dy = -glow_r; dy <= glow_r; ++dy) {
    for (int dx = -glow_r; dx <= glow_r; ++dx) {
      const float d =
          std::sqrt(static_cast<float>(dx * dx + dy * dy)) / radius_px;
      if (d > 2.4f) {
        continue;
      }
      const int x = icx + dx;
      const int y = icy + dy;
      if (d <= 1.f) {
        // Warm shaded disk: brighter center, soft limb.
        const float limb = 1.f - 0.35f * d * d;
        const auto core = lerp_rgb(style.sun_core,
                                   gsg::draw::Rgba{255, 245, 200, 255},
                                   1.f - d);
        image.set(x, y, mul_rgb(core, limb));
      } else {
        // Soft outer glow over existing space pixels.
        const float t = 1.f - (d - 1.f) / 1.4f;
        const float a = t * t * 0.55f;
        const auto dst = image.get(x, y);
        image.set(x, y,
                  lerp_rgb(dst, style.sun_glow, a));
      }
    }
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

  // Soft cool nebula washes.
  const int wash_r = std::max(w, h) / 3;
  put_disk(image, w / 5, (h * 2) / 3, wash_r,
           gsg::draw::Rgba{14, 18, 32, 255});
  put_disk(image, (w * 4) / 5, h / 4, wash_r / 2,
           gsg::draw::Rgba{12, 16, 28, 255});

  // Deterministic starfield.
  const int stars = std::max(0, style.star_count);
  for (int i = 0; i < stars; ++i) {
    const std::uint32_t h1 =
        mix_u32(style.star_seed + static_cast<std::uint32_t>(i) * 747796405u);
    const std::uint32_t h2 = mix_u32(h1 + 2891336453u);
    const int x = static_cast<int>(h1 % static_cast<std::uint32_t>(w));
    const int y = static_cast<int>(h2 % static_cast<std::uint32_t>(h));
    const bool bright = (h2 & 7u) == 0u;
    image.set(x, y, bright ? style.star_bright : style.star_dim);
    if (bright && (h1 & 3u) == 0u) {
      image.set(x + 1, y, style.star_dim);
      image.set(x - 1, y, style.star_dim);
      image.set(x, y + 1, style.star_dim);
      image.set(x, y - 1, style.star_dim);
    }
  }

  // Sparse debris flecks (wide solar-system reference cue).
  for (int i = 0; i < 48; ++i) {
    const std::uint32_t h1 =
        mix_u32(style.star_seed + 91u + static_cast<std::uint32_t>(i) * 2246822519u);
    const std::uint32_t h2 = mix_u32(h1 + 3266489917u);
    const int x = static_cast<int>(h1 % static_cast<std::uint32_t>(w));
    const int y = static_cast<int>(h2 % static_cast<std::uint32_t>(h));
    image.set(x, y, gsg::draw::Rgba{110, 105, 95, 255});
  }

  // Solar-system diagram left-of-center so the playable Earth globe stays clear.
  const float scale = 0.16f * static_cast<float>(std::min(w, h));
  const float sun_x = 0.20f * static_cast<float>(w);
  const float sun_y = 0.58f * static_cast<float>(h);
  const float sun_r = 0.028f * static_cast<float>(std::min(w, h));

  // Orbit rings first (behind bodies).
  for (int p = 0; p < static_cast<int>(Planet::Count); ++p) {
    const auto planet = static_cast<Planet>(p);
    const float radius = planet_orbit_radius_au(planet) * scale;
    const int samples =
        std::clamp(static_cast<int>(radius * 6.f), 48, 360);
    const auto ring_color =
        (planet == Planet::Earth) ? style.earth_orbit : style.orbit_ring;
    put_ring(image, sun_x, sun_y, radius, ring_color, samples);
  }

  draw_sun(image, sun_x, sun_y, sun_r, style);

  // 3D shaded planet spheres (no second Earth).
  for (int p = 0; p < static_cast<int>(Planet::Count); ++p) {
    const auto planet = static_cast<Planet>(p);
    if (planet == Planet::Earth) {
      continue;
    }
    const float orbit_r = planet_orbit_radius_au(planet) * scale;
    const double ang = planet_mean_anomaly_radians(planet, year, doy);
    const float px =
        sun_x + orbit_r * static_cast<float>(std::cos(ang));
    const float py =
        sun_y + orbit_r * static_cast<float>(std::sin(ang));
    const float body_r = std::max(2.5f, k_body_scale[p] * scale * 0.22f);

    // Light comes from the sun so the lit side faces inward on the orbit.
    Vec3 light{sun_x - px, -(sun_y - py), 0.55f * body_r};
    if (length(light) < 1e-4f) {
      light = Vec3{0.35f, 0.2f, 0.9f};
    }

    if (planet == Planet::Saturn) {
      draw_saturn_rings(image, px, py, body_r, light);
    }
    draw_shaded_body(image, px, py, body_r, planet, light);
  }
}

}  // namespace gsg::globe
