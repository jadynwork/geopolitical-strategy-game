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

constexpr double k_periods[static_cast<int>(Planet::Count)] = {
    87.969, 224.701, 365.256, 686.980, 4332.589, 10759.22, 30685.4, 60189.0,
};

// Relative AU from the sun (Earth = 1). Outer planets are artistically
// compressed but keep strict outward order and real depth vs a shell.
constexpr float k_au_scale[static_cast<int>(Planet::Count)] = {
    0.40f, 0.55f, 1.00f, 1.45f, 2.00f, 2.50f, 3.10f, 3.60f,
};

// Decorative body radii — smaller than Earth (radius 1), large enough to
// read as planets beside a distance-2.8 Earth (not tiny dots).
constexpr float k_body_r[static_cast<int>(Planet::Count)] = {
    0.22f, 0.28f, 0.16f, 0.24f, 0.55f, 0.48f, 0.36f, 0.34f,
};

// Mean anomalies at mathematical epoch 2000-01-01 chosen so that at
// 2026-01-01 several planets stay on-screen with the sun from Africa and
// across ordinary Asia / Americas orbits (spread around the ecliptic).
constexpr double k_phase0[static_cast<int>(Planet::Count)] = {
    3.7108,  // Mercury  → ang ≈  3.45 (near sun)
    1.4846,  // Venus    → ang ≈  3.15 (near sun)
    0.0000,  // Earth (origin; not drawn)
    3.0041,  // Mars     → ang ≈  1.90 (right of Earth)
    0.9937,  // Jupiter  → ang ≈  2.20 (right of Earth, clear of Mars)
    3.9871,  // Saturn   → ang ≈  3.25 (near sun)
    5.8386,  // Uranus   → ang ≈  1.50 (Asia side)
    3.3086,  // Neptune  → ang ≈  4.30 (Americas side)
};

constexpr float k_albedo[static_cast<int>(Planet::Count)][3] = {
    {0.62f, 0.58f, 0.54f},  // Mercury gray
    {0.92f, 0.82f, 0.55f},  // Venus cream
    {0.27f, 0.51f, 0.78f},  // Earth unused
    {0.78f, 0.38f, 0.22f},  // Mars rust
    {0.90f, 0.78f, 0.55f},  // Jupiter cream/tan
    {0.88f, 0.78f, 0.52f},  // Saturn gold
    {0.65f, 0.86f, 0.88f},  // Uranus cyan
    {0.22f, 0.38f, 0.78f},  // Neptune blue
};

// World-space orbital sun (planet foci + Earth lighting). Upper-left of Earth
// in the default +X view. Planet placement is keyed off this position — do not
// move it without also retuning orbit phases.
constexpr Vec3 k_sun_pos{-9.2f, 3.8f, 3.2f};
// Billboard is pushed farther along the same sky direction so the warm disk
// clears the tessellated Earth limb (flat globe faces overdraw the true
// silhouette). Extra is kept modest under the wider 49° framing so the
// default-view sun stays near its historical upper-left spot while ordinary
// Asia yaw still leaves the disk on-screen.
constexpr float k_sun_draw_extra = 6.0f;
// World radius sized so the default-view disk stays ~37 px at the 49° / 2.545
// framing (matches the prior 0.65 radius at 45° / 2.8).
constexpr float k_sun_radius = 0.81f;

[[nodiscard]] float earth_orbit_radius() noexcept {
  return length(k_sun_pos);
}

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

[[nodiscard]] gsg::draw::Rgba planet_albedo(Planet planet, Vec3 n) noexcept {
  const float lat = n.y;
  const float lon =
      static_cast<float>(std::atan2(n.x, n.z) / k_two_pi + 0.5);
  const float abs_lat = std::fabs(lat);
  switch (planet) {
    case Planet::Mercury: {
      gsg::draw::Rgba base{160, 152, 142, 255};
      const float crater =
          hash01(std::floor(lon * 28.f), std::floor(lat * 22.f));
      if (crater > 0.68f) {
        base = lerp_rgb(base, gsg::draw::Rgba{85, 80, 75, 255}, 0.7f);
      }
      return base;
    }
    case Planet::Venus:
      return lerp_rgb(gsg::draw::Rgba{245, 225, 170, 255},
                      gsg::draw::Rgba{230, 200, 130, 255},
                      0.5f + 0.5f * std::sin(lat * 10.f));
    case Planet::Mars: {
      auto c = lerp_rgb(gsg::draw::Rgba{205, 105, 58, 255},
                        gsg::draw::Rgba{110, 48, 28, 255},
                        hash01(lon * 16.f, lat * 16.f) > 0.6f ? 0.55f : 0.1f);
      if (abs_lat > 0.72f) {
        c = lerp_rgb(c, gsg::draw::Rgba{240, 235, 225, 255},
                     (abs_lat - 0.72f) / 0.28f);
      }
      return c;
    }
    case Planet::Jupiter: {
      auto c = lerp_rgb(gsg::draw::Rgba{245, 225, 185, 255},
                        gsg::draw::Rgba{205, 160, 105, 255},
                        0.5f + 0.5f * std::sin(lat * 16.f));
      const float dlat = lat + 0.3f;
      const float dlon = lon - 0.55f;
      const float spot = dlat * dlat * 14.f + dlon * dlon * 42.f;
      if (spot < 1.f) {
        c = lerp_rgb(c, gsg::draw::Rgba{220, 85, 45, 255}, 1.f - spot);
      }
      return c;
    }
    case Planet::Saturn:
      return lerp_rgb(gsg::draw::Rgba{235, 210, 155, 255},
                      gsg::draw::Rgba{200, 175, 125, 255},
                      0.5f + 0.5f * std::sin(lat * 12.f));
    case Planet::Uranus:
      return lerp_rgb(gsg::draw::Rgba{175, 225, 230, 255},
                      gsg::draw::Rgba{150, 205, 215, 255}, abs_lat * 0.3f);
    case Planet::Neptune: {
      auto c = lerp_rgb(gsg::draw::Rgba{45, 85, 205, 255},
                        gsg::draw::Rgba{70, 120, 220, 255},
                        0.5f + 0.5f * std::sin(lat * 9.f));
      const float dlat = lat - 0.18f;
      const float dlon = lon - 0.4f;
      const float spot = dlat * dlat * 18.f + dlon * dlon * 40.f;
      if (spot < 1.f) {
        c = lerp_rgb(c, gsg::draw::Rgba{18, 35, 95, 255},
                     (1.f - spot) * 0.8f);
      }
      return c;
    }
    default:
      return gsg::draw::Rgba{70, 130, 200, 255};
  }
}

void draw_shaded_sphere_screen(gsg::draw::Image& image, float cx, float cy,
                               float radius_px, Planet planet,
                               Vec3 light_dir) noexcept {
  if (!(radius_px >= 2.f)) {
    return;
  }
  const int r = static_cast<int>(std::ceil(radius_px));
  const int icx = static_cast<int>(std::lround(cx));
  const int icy = static_cast<int>(std::lround(cy));
  const Vec3 L = normalize(light_dir);
  const Vec3 V{0.f, 0.f, 1.f};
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
      // Half-Lambert wrap: lit from the sun with enough fill that the disc
      // stays a round shaded sphere (not a black half-disk).
      const float day = std::clamp(dot(n, L) * 0.5f + 0.5f, 0.f, 1.f);
      float intensity = 0.48f + 0.52f * (day * day);
      intensity *= std::max(0.f, 1.f - 0.22f * (1.f - std::max(0.f, dot(n, V))));
      image.set(icx + dx, icy + dy, mul_rgb(albedo, intensity));
    }
  }
}

[[nodiscard]] float projected_radius_px(const OrbitCamera& camera, Vec3 center,
                                        float world_radius, int width,
                                        int height) noexcept {
  if (width <= 0 || height <= 0 || !(world_radius > 0.f)) {
    return 0.f;
  }
  const float aspect = static_cast<float>(width) / static_cast<float>(height);
  const auto vp = camera.view_projection_matrix(aspect);
  float x0 = 0.f;
  float y0 = 0.f;
  float x1 = 0.f;
  float y1 = 0.f;
  if (!project_to_pixel(vp, center, width, height, x0, y0)) {
    return 0.f;
  }
  const Vec3 eye = camera.eye_position();
  const Vec3 forward = normalize(camera.target - eye);
  Vec3 right = cross(forward, Vec3{0.f, 1.f, 0.f});
  if (length(right) < 1e-4f) {
    right = Vec3{1.f, 0.f, 0.f};
  } else {
    right = normalize(right);
  }
  if (!project_to_pixel(vp, center + right * world_radius, width, height, x1,
                        y1)) {
    return 0.f;
  }
  return std::hypot(x1 - x0, y1 - y0);
}

/// Camera-facing billboard quad. `nrm.xy` = corner (±1), `nrm.z` = radius.
/// The GPU vertex shader expands these using the eye so the silhouette stays
/// round under perspective (mesh spheres look egg-shaped off-axis).
void append_billboard_quad(std::vector<SpaceBackdropVertex>& verts,
                           std::vector<std::uint32_t>& indices, Vec3 center,
                           float radius, const float rgb[3]) {
  const auto base = static_cast<std::uint32_t>(verts.size());
  constexpr float corners[4][2] = {{-1.f, -1.f}, {1.f, -1.f}, {1.f, 1.f},
                                   {-1.f, 1.f}};
  for (const auto& c : corners) {
    verts.push_back(SpaceBackdropVertex{center.x, center.y, center.z, c[0],
                                        c[1], radius, rgb[0], rgb[1], rgb[2]});
  }
  indices.push_back(base + 0);
  indices.push_back(base + 1);
  indices.push_back(base + 2);
  indices.push_back(base + 0);
  indices.push_back(base + 2);
  indices.push_back(base + 3);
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
  const float scale =
      (i < 0 || i >= static_cast<int>(Planet::Count))
          ? k_au_scale[static_cast<int>(Planet::Earth)]
          : k_au_scale[i];
  return scale * earth_orbit_radius();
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
  const int i = static_cast<int>(planet);
  const double phase0 =
      (i >= 0 && i < static_cast<int>(Planet::Count)) ? k_phase0[i] : 0.0;
  const double days =
      absolute_day_index(year, doy) - absolute_day_index(2000, 1);
  double turns = days / period;
  turns -= std::floor(turns);
  if (turns < 0.0) {
    turns += 1.0;
  }
  return std::fmod(phase0 + k_two_pi * turns, k_two_pi);
}

Vec3 solar_sun_position() noexcept { return k_sun_pos; }

Vec3 solar_sun_draw_position() noexcept {
  const float d = length(k_sun_pos);
  if (!(d > 1e-6f)) {
    return k_sun_pos;
  }
  return k_sun_pos * ((d + k_sun_draw_extra) / d);
}

float solar_sun_radius() noexcept { return k_sun_radius; }

float solar_body_radius(Planet planet) noexcept {
  const int i = static_cast<int>(planet);
  if (i < 0 || i >= static_cast<int>(Planet::Count)) {
    return k_body_r[static_cast<int>(Planet::Mars)];
  }
  return k_body_r[i];
}

void solar_orbit_plane_axes(Vec3& out_u, Vec3& out_v) noexcept {
  // Nearly edge-on ecliptic from the default +X camera so planets fan with
  // depth rather than stacking on a vertical screen ring. `out_u` points from
  // the sun toward Earth (origin) so anomaly 0 places Earth at the origin.
  const Vec3 toward_earth = normalize(k_sun_pos * -1.f);
  const Vec3 n = normalize(Vec3{0.10f, 0.98f, 0.12f});
  Vec3 v = normalize(cross(n, toward_earth));
  Vec3 u = normalize(cross(v, n));
  if (dot(u, toward_earth) < 0.f) {
    u = u * -1.f;
  }
  out_u = u;
  out_v = cross(n, u);
}

Vec3 solar_earth_light_direction() noexcept {
  return normalize(solar_sun_position());
}

Vec3 solar_planet_position(Planet planet, std::int32_t year,
                           int day_of_year) noexcept {
  Vec3 u{};
  Vec3 v{};
  solar_orbit_plane_axes(u, v);
  const float au = planet_orbit_radius_au(planet);
  const double ang = planet_mean_anomaly_radians(planet, year, day_of_year);
  const float c = static_cast<float>(std::cos(ang));
  const float s = static_cast<float>(std::sin(ang));
  return solar_sun_position() + u * (au * c) + v * (au * s);
}

void solar_planet_albedo_rgb(Planet planet, float out_rgb[3]) noexcept {
  const int i = static_cast<int>(planet);
  if (!out_rgb) {
    return;
  }
  if (i < 0 || i >= static_cast<int>(Planet::Count)) {
    out_rgb[0] = out_rgb[1] = out_rgb[2] = 0.5f;
    return;
  }
  out_rgb[0] = k_albedo[i][0];
  out_rgb[1] = k_albedo[i][1];
  out_rgb[2] = k_albedo[i][2];
}

SpaceBackdropGpuMeshes build_space_backdrop_gpu_meshes(
    std::int32_t year, int doy, const SpaceBackdropStyle& style) noexcept {
  SpaceBackdropGpuMeshes out;
  // Billboard uses the draw position; planet orbits stay on k_sun_pos.
  const Vec3 sun = solar_sun_draw_position();

  constexpr float k_star_radius = 80.f;
  const int stars = std::max(0, style.star_count);
  out.stars.reserve(static_cast<std::size_t>(stars));
  for (int i = 0; i < stars; ++i) {
    const std::uint32_t h1 =
        mix_u32(style.star_seed + static_cast<std::uint32_t>(i) * 747796405u);
    const std::uint32_t h2 = mix_u32(h1 + 2891336453u);
    const float z = 1.f - 2.f * (static_cast<float>(h1 & 0xFFFFu) / 65535.f);
    const float a = (static_cast<float>((h1 >> 16) & 0xFFFFu) / 65535.f) *
                    static_cast<float>(k_two_pi);
    const float r = std::sqrt(std::max(0.f, 1.f - z * z));
    const Vec3 dir{r * std::cos(a), z, r * std::sin(a)};
    const Vec3 p = dir * k_star_radius;
    const bool bright = (h2 & 7u) == 0u;
    const float s = bright ? 0.90f : 0.42f;
    out.stars.push_back(SpaceBackdropVertex{
        p.x, p.y, p.z, 0.f, 1.f, 0.f, s, s * 1.02f, s * 1.05f});
  }

  // Soft glow first (drawn under the core). Emissive — not lit from sunPos.
  const float glow_rgb[3] = {1.f, 0.55f, 0.12f};
  append_billboard_quad(out.sun_glow, out.sun_glow_indices, sun,
                        solar_sun_radius() * 2.8f, glow_rgb);

  // Bright warm yellow-gold star core (not a pale cream disk).
  const float sun_rgb[3] = {1.f, 0.92f, 0.42f};
  append_billboard_quad(out.sun, out.sun_indices, sun, solar_sun_radius(),
                        sun_rgb);

  for (int p = 0; p < static_cast<int>(Planet::Count); ++p) {
    const auto planet = static_cast<Planet>(p);
    if (planet == Planet::Earth) {
      continue;
    }
    float rgb[3];
    solar_planet_albedo_rgb(planet, rgb);
    const Vec3 c = solar_planet_position(planet, year, doy);
    append_billboard_quad(out.bodies, out.body_indices, c,
                          solar_body_radius(planet), rgb);

    if (planet == Planet::Saturn) {
      // Tilted annulus (triangle list) so rings read as a disk that passes
      // behind and in front of Saturn once sphere-impostor depth is written.
      Vec3 ru{};
      Vec3 rv{};
      solar_orbit_plane_axes(ru, rv);
      // ~35° from edge-on toward the camera's default +X view.
      const Vec3 ring_n = normalize(cross(ru, rv) * 0.55f + Vec3{0.f, 1.f, 0.f} * 0.45f +
                                    rv * 0.15f);
      Vec3 ring_u = normalize(cross(Vec3{0.f, 1.f, 0.f}, ring_n));
      if (length(ring_u) < 1e-3f) {
        ring_u = normalize(cross(Vec3{1.f, 0.f, 0.f}, ring_n));
      }
      const Vec3 ring_v = normalize(cross(ring_n, ring_u));
      const float br = solar_body_radius(planet);
      const float inner = br * 1.40f;
      const float outer = br * 2.55f;
      constexpr int k_ring = 64;
      const auto base = static_cast<std::uint32_t>(out.rings.size());
      for (int i = 0; i < k_ring; ++i) {
        const float ang =
            static_cast<float>(k_two_pi * static_cast<double>(i) / k_ring);
        const float ca = std::cos(ang);
        const float sa = std::sin(ang);
        const Vec3 pi =
            c + ring_u * (inner * ca) + ring_v * (inner * sa);
        const Vec3 po =
            c + ring_u * (outer * ca) + ring_v * (outer * sa);
        // nrm stores the ring plane normal for light response.
        out.rings.push_back(SpaceBackdropVertex{
            pi.x, pi.y, pi.z, ring_n.x, ring_n.y, ring_n.z, 0.88f, 0.80f,
            0.58f});
        out.rings.push_back(SpaceBackdropVertex{
            po.x, po.y, po.z, ring_n.x, ring_n.y, ring_n.z, 0.78f, 0.70f,
            0.48f});
      }
      for (int i = 0; i < k_ring; ++i) {
        const auto i0 = base + static_cast<std::uint32_t>(i * 2);
        const auto i1 =
            base + static_cast<std::uint32_t>(((i + 1) % k_ring) * 2);
        // Two triangles per annulus sector.
        out.ring_indices.push_back(i0);
        out.ring_indices.push_back(i1);
        out.ring_indices.push_back(i0 + 1);
        out.ring_indices.push_back(i1);
        out.ring_indices.push_back(i1 + 1);
        out.ring_indices.push_back(i0 + 1);
      }
    }
  }

  return out;
}

void draw_space_backdrop(gsg::draw::Image& image, const OrbitCamera& camera,
                         std::int32_t year, int doy,
                         const SpaceBackdropStyle& style) noexcept {
  const int w = image.width();
  const int h = image.height();
  if (w <= 0 || h <= 0) {
    return;
  }

  image.clear(style.void_color);
  const float aspect = static_cast<float>(w) / static_cast<float>(h);
  const auto vp = camera.view_projection_matrix(aspect);
  const Vec3 eye = camera.eye_position();
  const Vec3 sun = solar_sun_draw_position();
  const Vec3 sun_orbit = solar_sun_position();
  const float sun_r = solar_sun_radius();

  constexpr float k_star_radius = 80.f;
  const int stars = std::max(0, style.star_count);
  for (int i = 0; i < stars; ++i) {
    const std::uint32_t h1 =
        mix_u32(style.star_seed + static_cast<std::uint32_t>(i) * 747796405u);
    const std::uint32_t h2 = mix_u32(h1 + 2891336453u);
    const float z = 1.f - 2.f * (static_cast<float>(h1 & 0xFFFFu) / 65535.f);
    const float a = (static_cast<float>((h1 >> 16) & 0xFFFFu) / 65535.f) *
                    static_cast<float>(k_two_pi);
    const float r = std::sqrt(std::max(0.f, 1.f - z * z));
    const Vec3 dir{r * std::cos(a), z, r * std::sin(a)};
    const Vec3 p = dir * k_star_radius;
    float sx = 0.f;
    float sy = 0.f;
    if (!project_to_pixel(vp, p, w, h, sx, sy)) {
      continue;
    }
    const int ix = static_cast<int>(std::lround(sx));
    const int iy = static_cast<int>(std::lround(sy));
    const bool bright = (h2 & 7u) == 0u;
    image.set(ix, iy, bright ? style.star_bright : style.star_dim);
  }

  {
    float sx = 0.f;
    float sy = 0.f;
    if (project_to_pixel(vp, sun, w, h, sx, sy)) {
      const float pr = projected_radius_px(camera, sun, sun_r, w, h);
      const int glow_r = static_cast<int>(std::ceil(pr * 2.8f));
      const int icx = static_cast<int>(std::lround(sx));
      const int icy = static_cast<int>(std::lround(sy));
      for (int dy = -glow_r; dy <= glow_r; ++dy) {
        for (int dx = -glow_r; dx <= glow_r; ++dx) {
          const float d =
              std::sqrt(static_cast<float>(dx * dx + dy * dy)) /
              std::max(pr, 1.f);
          if (d > 2.8f) {
            continue;
          }
          const int x = icx + dx;
          const int y = icy + dy;
          if (d <= 1.f) {
            image.set(x, y,
                      mul_rgb(lerp_rgb(style.sun_core,
                                       gsg::draw::Rgba{255, 250, 220, 255},
                                       1.f - d * d),
                              1.f - 0.15f * d * d));
          } else {
            const float t = 1.f - (d - 1.f) / 1.8f;
            image.set(x, y,
                      lerp_rgb(image.get(x, y), style.sun_glow, t * t * 0.7f));
          }
        }
      }
    }
  }

  struct Item {
    Planet planet = Planet::Mercury;
    Vec3 center{};
    float depth = 0.f;
  };
  std::vector<Item> items;
  items.reserve(7);
  for (int p = 0; p < static_cast<int>(Planet::Count); ++p) {
    const auto planet = static_cast<Planet>(p);
    if (planet == Planet::Earth) {
      continue;
    }
    const Vec3 c = solar_planet_position(planet, year, doy);
    items.push_back(Item{planet, c, length(c - eye)});
  }
  std::sort(items.begin(), items.end(),
            [](const Item& a, const Item& b) { return a.depth > b.depth; });

  const float earth_pr = projected_radius_px(camera, Vec3{0, 0, 0}, 1.f, w, h);
  float ex = 0.f;
  float ey = 0.f;
  const bool have_earth = project_to_pixel(vp, Vec3{0, 0, 0}, w, h, ex, ey);
  const float dist_earth = length(eye);

  for (const auto& it : items) {
    float sx = 0.f;
    float sy = 0.f;
    if (!project_to_pixel(vp, it.center, w, h, sx, sy)) {
      continue;
    }
    const float br =
        projected_radius_px(camera, it.center, solar_body_radius(it.planet), w,
                            h);
    if (br < 2.f) {
      continue;
    }

    if (have_earth) {
      const float d2 = (sx - ex) * (sx - ex) + (sy - ey) * (sy - ey);
      if (d2 < earth_pr * earth_pr * 0.90f && it.depth > dist_earth) {
        continue;
      }
    }

    Vec3 light = sun_orbit - it.center;
    if (length(light) < 1e-3f) {
      light = Vec3{0.4f, 0.2f, 0.9f};
    }

    if (it.planet == Planet::Saturn) {
      // Tilted ellipse: draw the far half first, body, then the near half so
      // the ring reads as wrapping around the sphere (not a flat chord).
      const float tilt = 0.58f;
      const float inner = br * 1.40f;
      const float gap0 = br * 1.85f;
      const float gap1 = br * 2.10f;
      const float outer = br * 2.55f;
      const int samples = std::clamp(static_cast<int>(outer * 14.f), 128, 512);
      auto paint_ring_half = [&](bool far_half) {
        for (int s = 0; s < samples; ++s) {
          const float ang = static_cast<float>(k_two_pi * s / samples);
          const bool is_far = std::sin(ang) <= 0.f;
          if (is_far != far_half) {
            continue;
          }
          for (float rad = inner; rad <= outer; rad += 0.45f) {
            const bool gap = rad >= gap0 && rad <= gap1;
            const float px = sx + rad * std::cos(ang);
            const float py = sy + rad * std::sin(ang) * tilt;
            const float dx = (px - sx) / br;
            const float dy = (py - sy) / br;
            if (dx * dx + dy * dy < 0.98f) {
              continue;
            }
            const auto col =
                gap ? mul_rgb(gsg::draw::Rgba{70, 60, 45, 255}, 0.35f)
                    : mul_rgb(gsg::draw::Rgba{220, 200, 155, 255}, 0.78f);
            image.set(static_cast<int>(std::lround(px)),
                      static_cast<int>(std::lround(py)), col);
          }
        }
      };
      paint_ring_half(true);
      draw_shaded_sphere_screen(image, sx, sy, br, it.planet, light);
      paint_ring_half(false);
      continue;
    }

    draw_shaded_sphere_screen(image, sx, sy, br, it.planet, light);
  }
}

void draw_space_backdrop(gsg::draw::Image& image, std::int32_t year, int doy,
                         const SpaceBackdropStyle& style) noexcept {
  OrbitCamera camera;
  apply_globe_view_framing(camera);
  draw_space_backdrop(image, camera, year, doy, style);
}

}  // namespace gsg::globe
