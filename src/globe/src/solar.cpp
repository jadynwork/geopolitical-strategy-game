#include "gsg/globe/solar.hpp"

#include "gsg/globe/math.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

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

// Artistic orbit radii (abstract AU). Wide span across the window.
constexpr float k_radii_au[static_cast<int>(Planet::Count)] = {
    0.50f, 0.78f, 1.05f, 1.40f, 2.15f, 2.85f, 3.55f, 4.20f,
};

// Body radius as a fraction of min(w,h). Readable shaded spheres; smaller
// than the playable Earth globe (~0.35 of the short axis).
constexpr float k_body_frac[static_cast<int>(Planet::Count)] = {
    0.055f,  // Mercury
    0.070f,  // Venus
    0.060f,  // Earth (unused)
    0.065f,  // Mars
    0.125f,  // Jupiter
    0.100f,  // Saturn sphere (rings ~2.4×)
    0.082f,  // Uranus
    0.082f,  // Neptune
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

/// Near-edge-on view of a horizontal orbital plane → wide perspective ellipses.
/// orbit_x: right, orbit_z: depth in the plane (toward/away).
void project_orbit_point(float orbit_x, float orbit_z, float sun_sx,
                         float sun_sy, float scale, float edge,
                         float& out_sx, float& out_sy,
                         float& out_depth) noexcept {
  out_sx = sun_sx + orbit_x * scale;
  out_sy = sun_sy + orbit_z * scale * edge;
  out_depth = orbit_z;  // +z = farther into the scene
}

void sphere_lat_lon(Vec3 n, float& lat01, float& lon01) noexcept {
  lat01 = n.y;
  lon01 = static_cast<float>(std::atan2(n.x, n.z) / k_two_pi + 0.5);
}

[[nodiscard]] gsg::draw::Rgba planet_albedo(Planet planet, Vec3 n) noexcept {
  float lat = 0.f;
  float lon = 0.f;
  sphere_lat_lon(n, lat, lon);
  const float abs_lat = std::fabs(lat);

  switch (planet) {
    case Planet::Mercury: {
      gsg::draw::Rgba base{160, 152, 142, 255};
      const float crater =
          hash01(std::floor(lon * 30.f), std::floor(lat * 24.f));
      if (crater > 0.68f) {
        base = lerp_rgb(base, gsg::draw::Rgba{85, 80, 75, 255}, 0.75f);
      } else if (crater > 0.50f) {
        base = lerp_rgb(base, gsg::draw::Rgba{190, 182, 170, 255}, 0.45f);
      }
      return mul_rgb(base, 0.88f + 0.12f * hash01(lon * 55.f, lat * 55.f));
    }
    case Planet::Venus: {
      gsg::draw::Rgba cream{245, 225, 170, 255};
      gsg::draw::Rgba band{230, 200, 130, 255};
      const float bands = 0.5f + 0.5f * std::sin(lat * 11.f + lon * 1.8f);
      return lerp_rgb(cream, band, bands * 0.55f);
    }
    case Planet::Mars: {
      gsg::draw::Rgba rust{205, 105, 58, 255};
      gsg::draw::Rgba dark{110, 48, 28, 255};
      const float patch = hash01(lon * 18.f, lat * 18.f);
      auto c = lerp_rgb(rust, dark, patch > 0.58f ? 0.65f : 0.12f);
      if (abs_lat > 0.72f) {
        c = lerp_rgb(c, gsg::draw::Rgba{240, 235, 225, 255},
                     (abs_lat - 0.72f) / 0.28f);
      }
      return c;
    }
    case Planet::Jupiter: {
      gsg::draw::Rgba cream{245, 225, 185, 255};
      gsg::draw::Rgba tan{205, 160, 105, 255};
      const float band = 0.5f + 0.5f * std::sin(lat * 18.f);
      auto c = lerp_rgb(cream, tan, band);
      const float dlat = lat + 0.32f;
      const float dlon = lon - 0.55f;
      const float spot = dlat * dlat * 14.f + dlon * dlon * 42.f;
      if (spot < 1.f) {
        c = lerp_rgb(c, gsg::draw::Rgba{220, 85, 45, 255}, 1.f - spot);
      }
      return c;
    }
    case Planet::Saturn: {
      gsg::draw::Rgba gold{235, 210, 155, 255};
      gsg::draw::Rgba shade{200, 175, 125, 255};
      const float band = 0.5f + 0.5f * std::sin(lat * 13.f);
      return lerp_rgb(gold, shade, band * 0.55f);
    }
    case Planet::Uranus: {
      gsg::draw::Rgba cyan{175, 225, 230, 255};
      gsg::draw::Rgba soft{150, 205, 215, 255};
      return lerp_rgb(cyan, soft, abs_lat * 0.35f);
    }
    case Planet::Neptune: {
      gsg::draw::Rgba deep{45, 85, 205, 255};
      gsg::draw::Rgba band{70, 120, 220, 255};
      const float bands = 0.5f + 0.5f * std::sin(lat * 10.f);
      auto c = lerp_rgb(deep, band, bands * 0.45f);
      const float dlat = lat - 0.20f;
      const float dlon = lon - 0.38f;
      const float spot = dlat * dlat * 18.f + dlon * dlon * 40.f;
      if (spot < 1.f) {
        c = lerp_rgb(c, gsg::draw::Rgba{18, 35, 95, 255},
                     (1.f - spot) * 0.85f);
      }
      return c;
    }
    case Planet::Earth:
    case Planet::Count:
    default:
      return gsg::draw::Rgba{70, 130, 200, 255};
  }
}

void draw_shaded_body(gsg::draw::Image& image, float cx, float cy,
                      float radius_px, Planet planet, Vec3 light_dir) noexcept {
  if (!(radius_px >= 3.f)) {
    return;
  }
  const int r = static_cast<int>(std::ceil(radius_px));
  const int icx = static_cast<int>(std::lround(cx));
  const int icy = static_cast<int>(std::lround(cy));
  const Vec3 L = normalize(light_dir);
  const Vec3 V{0.f, 0.f, 1.f};
  constexpr float k_ambient = 0.18f;
  constexpr float k_limb = 0.45f;

  for (int dy = -r; dy <= r; ++dy) {
    for (int dx = -r; dx <= r; ++dx) {
      const float fx = (static_cast<float>(icx + dx) - cx) / radius_px;
      const float fy = (static_cast<float>(icy + dy) - cy) / radius_px;
      const float rr = fx * fx + fy * fy;
      if (rr > 1.f) {
        continue;
      }
      const float fz = std::sqrt(std::max(0.f, 1.f - rr));
      const Vec3 n = normalize(Vec3{fx, -fy, fz});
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
  // Strongly tilted flat ring system with a darker Cassini gap.
  const float tilt = 0.32f;
  const float inner = body_r * 1.35f;
  const float gap0 = body_r * 1.80f;
  const float gap1 = body_r * 2.05f;
  const float outer = body_r * 2.55f;
  const int samples = std::clamp(static_cast<int>(outer * 16.f), 200, 900);
  const Vec3 L = normalize(light_dir);
  const float lit = std::clamp(0.45f + 0.55f * std::max(0.f, L.z), 0.f, 1.f);

  for (int i = 0; i < samples; ++i) {
    const float ang = static_cast<float>(k_two_pi * i / samples);
    const float c = std::cos(ang);
    const float s = std::sin(ang);
    for (float rad = inner; rad <= outer; rad += 0.45f) {
      const bool in_gap = rad >= gap0 && rad <= gap1;
      const float px = cx + rad * c;
      const float py = cy + rad * s * tilt;
      const float dx = (px - cx) / body_r;
      const float dy = (py - cy) / body_r;
      if (dx * dx + dy * dy < 0.96f && s > 0.05f) {
        continue;
      }
      const int ix = static_cast<int>(std::lround(px));
      const int iy = static_cast<int>(std::lround(py));
      const float t = (rad - inner) / (outer - inner);
      gsg::draw::Rgba col;
      if (in_gap) {
        col = mul_rgb(gsg::draw::Rgba{65, 55, 40, 255}, 0.35f + 0.2f * lit);
      } else {
        const auto a = gsg::draw::Rgba{230, 215, 175, 255};
        const auto b = gsg::draw::Rgba{180, 165, 125, 255};
        col = mul_rgb(lerp_rgb(a, b, t), 0.55f + 0.40f * lit);
      }
      image.set(ix, iy, col);
    }
  }
}

void draw_sun(gsg::draw::Image& image, float cx, float cy, float radius_px,
              const SpaceBackdropStyle& style) noexcept {
  const int glow_r = static_cast<int>(std::ceil(radius_px * 3.6f));
  const int icx = static_cast<int>(std::lround(cx));
  const int icy = static_cast<int>(std::lround(cy));
  for (int dy = -glow_r; dy <= glow_r; ++dy) {
    for (int dx = -glow_r; dx <= glow_r; ++dx) {
      const float d =
          std::sqrt(static_cast<float>(dx * dx + dy * dy)) / radius_px;
      if (d > 3.6f) {
        continue;
      }
      const int x = icx + dx;
      const int y = icy + dy;
      if (d <= 1.f) {
        const float limb = 1.f - 0.25f * d * d;
        const float core_t = 1.f - d * d;
        const auto core =
            lerp_rgb(style.sun_core, gsg::draw::Rgba{255, 252, 230, 255},
                     core_t);
        image.set(x, y, mul_rgb(core, limb));
      } else {
        const float t = 1.f - (d - 1.f) / 2.6f;
        const float a = t * t * 0.70f;
        const auto dst = image.get(x, y);
        const auto glow =
            lerp_rgb(style.sun_glow, gsg::draw::Rgba{255, 195, 80, 255},
                     std::clamp(1.6f - d * 0.35f, 0.f, 1.f));
        image.set(x, y, lerp_rgb(dst, glow, a));
      }
    }
  }
}

void draw_orbit_ellipse(gsg::draw::Image& image, float sun_sx, float sun_sy,
                        float au, float scale, float edge,
                        gsg::draw::Rgba color) noexcept {
  const int samples =
      std::clamp(static_cast<int>(au * scale * 12.f), 160, 720);
  for (int i = 0; i < samples; ++i) {
    const float ang =
        static_cast<float>(k_two_pi * static_cast<double>(i) / samples);
    float sx = 0.f;
    float sy = 0.f;
    float depth = 0.f;
    const float ox = au * std::cos(ang);
    const float oz = au * std::sin(ang);
    project_orbit_point(ox, oz, sun_sx, sun_sy, scale, edge, sx, sy, depth);
    // Farther arc (positive depth) is dimmer — plane recedes.
    const float fade = std::clamp(0.60f - 0.28f * (oz / au), 0.25f, 0.75f);
    const auto col = mul_rgb(color, fade);
    const int ix = static_cast<int>(std::lround(sx));
    const int iy = static_cast<int>(std::lround(sy));
    image.set(ix, iy, col);
    image.set(ix + 1, iy, col);  // slight thickness so ellipses read clearly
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
  // Epoch phases at the game clock start (2000-01-01). Angles chosen so the
  // bodies frame the playable Earth globe (right / upper / lower arcs).
  constexpr double k_phase0[static_cast<int>(Planet::Count)] = {
      0.35, 5.90, 1.20, 0.85, 0.20, 5.70, 0.55, 6.05,
  };
  const int i = static_cast<int>(planet);
  const double phase0 =
      (i >= 0 && i < static_cast<int>(Planet::Count)) ? k_phase0[i] : 0.0;
  // Advance from the sim epoch — not from year 0 — so day-of-year motion is
  // stable and inner planets still lap outer ones.
  const double days =
      absolute_day_index(year, doy) - absolute_day_index(2000, 1);
  double turns = days / period;
  turns -= std::floor(turns);
  if (turns < 0.0) {
    turns += 1.0;
  }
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

  // Nebula washes across the full frame.
  const int wash_r = std::max(w, h) / 2;
  put_disk(image, w / 5, (h * 2) / 5, wash_r,
           gsg::draw::Rgba{12, 16, 30, 255});
  put_disk(image, (w * 4) / 5, h / 3, wash_r / 2,
           gsg::draw::Rgba{10, 14, 26, 255});
  put_disk(image, (w * 3) / 4, (h * 3) / 4, wash_r / 3,
           gsg::draw::Rgba{14, 12, 28, 255});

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

  for (int i = 0; i < 80; ++i) {
    const std::uint32_t h1 = mix_u32(
        style.star_seed + 91u + static_cast<std::uint32_t>(i) * 2246822519u);
    const std::uint32_t h2 = mix_u32(h1 + 3266489917u);
    const int x = static_cast<int>(h1 % static_cast<std::uint32_t>(w));
    const int y = static_cast<int>(h2 % static_cast<std::uint32_t>(h));
    image.set(x, y, gsg::draw::Rgba{125, 118, 105, 255});
  }

  const float min_dim = static_cast<float>(std::min(w, h));
  // Large glowing sun in the upper-left margin (below the status panel).
  const float sun_sx = 0.11f * static_cast<float>(w);
  const float sun_sy = 0.30f * static_cast<float>(h);
  const float sun_r = 0.13f * min_dim;
  // Outer orbit sweeps across most of the window width.
  const float scale =
      (0.88f * static_cast<float>(w) - sun_sx) / 4.20f;
  // Near-edge-on foreshortening → wide perspective ellipses (not top-down).
  const float edge = 0.30f;

  for (int p = 0; p < static_cast<int>(Planet::Count); ++p) {
    const auto planet = static_cast<Planet>(p);
    const auto color =
        (planet == Planet::Earth) ? style.earth_orbit : style.orbit_ring;
    draw_orbit_ellipse(image, sun_sx, sun_sy, planet_orbit_radius_au(planet),
                       scale, edge, color);
  }

  draw_sun(image, sun_sx, sun_sy, sun_r, style);

  struct BodyDraw {
    Planet planet = Planet::Mercury;
    float sx = 0.f;
    float sy = 0.f;
    float depth = 0.f;
    float body_r = 0.f;
  };
  std::vector<BodyDraw> bodies;
  bodies.reserve(static_cast<std::size_t>(Planet::Count));

  for (int p = 0; p < static_cast<int>(Planet::Count); ++p) {
    const auto planet = static_cast<Planet>(p);
    if (planet == Planet::Earth) {
      continue;
    }
    const float au = planet_orbit_radius_au(planet);
    const double ang = planet_mean_anomaly_radians(planet, year, doy);
    const float ox = au * static_cast<float>(std::cos(ang));
    const float oz = au * static_cast<float>(std::sin(ang));
    float sx = 0.f;
    float sy = 0.f;
    float depth = 0.f;
    project_orbit_point(ox, oz, sun_sx, sun_sy, scale, edge, sx, sy, depth);
    bodies.push_back(BodyDraw{
        planet, sx, sy, depth, std::max(6.f, k_body_frac[p] * min_dim)});
  }

  std::sort(bodies.begin(), bodies.end(),
            [](const BodyDraw& a, const BodyDraw& b) {
              return a.depth > b.depth;
            });

  for (const auto& b : bodies) {
    Vec3 light{sun_sx - b.sx, -(sun_sy - b.sy), 0.70f * b.body_r};
    if (length(light) < 1e-3f) {
      light = Vec3{0.45f, 0.10f, 0.9f};
    }
    if (b.planet == Planet::Saturn) {
      draw_saturn_rings(image, b.sx, b.sy, b.body_r, light);
    }
    draw_shaded_body(image, b.sx, b.sy, b.body_r, b.planet, light);
  }
}

}  // namespace gsg::globe
