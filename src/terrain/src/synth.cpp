#include "gsg/terrain/synth.hpp"

#include "gsg/terrain/admin.hpp"
#include "priority.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <thread>
#include <vector>

namespace gsg::terrain {
namespace {

constexpr double k_pi = 3.14159265358979323846;
constexpr double k_m_per_deg = 111195.0;

// ---------------------------------------------------------------------------
// Noise. Coordinates are metres in a frame shared by the whole cell, kept in
// double so the integer lattice never loses precision far from the origin.

inline std::uint32_t hash3(std::int64_t x, std::int64_t y, std::uint32_t seed) noexcept {
  std::uint64_t h = static_cast<std::uint64_t>(x) * 0x9E3779B185EBCA87ull ^
                    static_cast<std::uint64_t>(y) * 0xC2B2AE3D27D4EB4Full ^
                    static_cast<std::uint64_t>(seed) * 0x165667B19E3779F9ull;
  h ^= h >> 29;
  h *= 0xBF58476D1CE4E5B9ull;
  h ^= h >> 32;
  return static_cast<std::uint32_t>(h);
}

inline float unit(std::uint32_t h) noexcept {
  return static_cast<float>(h & 0xFFFFFFu) * (1.f / 16777216.f);
}

inline float smooth(float t) noexcept { return t * t * (3.f - 2.f * t); }

/// Value noise in [0, 1].
float vnoise(double x, double y, std::uint32_t seed) noexcept {
  const double fx = std::floor(x);
  const double fy = std::floor(y);
  const auto ix = static_cast<std::int64_t>(fx);
  const auto iy = static_cast<std::int64_t>(fy);
  const float tx = smooth(static_cast<float>(x - fx));
  const float ty = smooth(static_cast<float>(y - fy));
  const float a = unit(hash3(ix, iy, seed));
  const float b = unit(hash3(ix + 1, iy, seed));
  const float c = unit(hash3(ix, iy + 1, seed));
  const float d = unit(hash3(ix + 1, iy + 1, seed));
  return (a + (b - a) * tx) + ((c + (d - c) * tx) - (a + (b - a) * tx)) * ty;
}

/// Gradient (Perlin) noise in about [-1, 1].
float gnoise(double x, double y, std::uint32_t seed) noexcept {
  const double fx = std::floor(x);
  const double fy = std::floor(y);
  const auto ix = static_cast<std::int64_t>(fx);
  const auto iy = static_cast<std::int64_t>(fy);
  const auto tx = static_cast<float>(x - fx);
  const auto ty = static_cast<float>(y - fy);
  // 256 unit gradients in a table: trig per lattice corner dominated the
  // synthesis time.
  static const auto table = [] {
    std::array<std::array<float, 2>, 256> t{};
    for (int i = 0; i < 256; ++i) {
      const double a = (i + 0.5) / 256.0 * 6.283185307179586;
      t[static_cast<std::size_t>(i)] = {static_cast<float>(std::cos(a)), static_cast<float>(std::sin(a))};
    }
    return t;
  }();
  auto grad = [&](std::int64_t cx, std::int64_t cy, float dx, float dy) {
    const auto& g = table[hash3(cx, cy, seed) >> 24];
    return g[0] * dx + g[1] * dy;
  };
  const float a = grad(ix, iy, tx, ty);
  const float b = grad(ix + 1, iy, tx - 1.f, ty);
  const float c = grad(ix, iy + 1, tx, ty - 1.f);
  const float d = grad(ix + 1, iy + 1, tx - 1.f, ty - 1.f);
  const float ux = tx * tx * tx * (tx * (tx * 6.f - 15.f) + 10.f);
  const float uy = ty * ty * ty * (ty * (ty * 6.f - 15.f) + 10.f);
  return ((a + (b - a) * ux) + ((c + (d - c) * ux) - (a + (b - a) * ux)) * uy) * 1.41f;
}

/// Fractal noise in about [-1, 1]; `scale` is the largest wavelength (m).
/// Each octave is rotated so no lattice direction shows.
float fbm(double x, double y, double scale, int octaves, std::uint32_t seed,
          float gain = 0.5f) noexcept {
  float sum = 0.f;
  float amp = 1.f;
  float total = 0.f;
  double px = x / scale;
  double py = y / scale;
  const double cr = std::cos(0.62);
  const double sr = std::sin(0.62);
  for (int o = 0; o < octaves; ++o) {
    sum += gnoise(px + o * 17.3, py - o * 9.1, seed + static_cast<std::uint32_t>(o) * 101u) * amp;
    total += amp;
    amp *= gain;
    const double nx = (px * cr - py * sr) * 2.03;
    const double ny = (px * sr + py * cr) * 2.03;
    px = nx;
    py = ny;
  }
  return std::clamp(sum / total * 1.5f, -1.f, 1.f);
}

/// Ridged noise in [0, 1]: sharp crests, for mountain ridges.
float ridged(double x, double y, double scale, int octaves, std::uint32_t seed) noexcept {
  float sum = 0.f;
  float amp = 1.f;
  float total = 0.f;
  double px = x / scale;
  double py = y / scale;
  const double cr = std::cos(0.79);
  const double sr = std::sin(0.79);
  float weight = 1.f;
  for (int o = 0; o < octaves; ++o) {
    float n = 1.f - std::abs(gnoise(px, py, seed + static_cast<std::uint32_t>(o) * 131u));
    n *= n;
    n *= weight;
    weight = std::clamp(n * 1.6f, 0.f, 1.f);
    sum += n * amp;
    total += amp;
    amp *= 0.5f;
    const double nx = (px * cr - py * sr) * 2.07;
    const double ny = (px * sr + py * cr) * 2.07;
    px = nx;
    py = ny;
  }
  return sum / total;
}

inline float sstep(float a, float b, float x) noexcept {
  const float t = std::clamp((x - a) / (b - a), 0.f, 1.f);
  return t * t * (3.f - 2.f * t);
}

inline float mix(float a, float b, float t) noexcept { return a + (b - a) * t; }

struct Rgb {
  float r = 0, g = 0, b = 0;
};
inline Rgb mix(Rgb a, Rgb b, float t) noexcept {
  return {mix(a.r, b.r, t), mix(a.g, b.g, t), mix(a.b, b.b, t)};
}
inline Rgb scale(Rgb a, float k) noexcept { return {a.r * k, a.g * k, a.b * k}; }

/// Run `fn(row)` for rows [0, n) on all cores. The window goes on drawing
/// meanwhile, so these threads leave it a core whenever it needs one.
template <typename Fn>
void parallel_rows(int n, Fn fn) {
  const unsigned hw = std::max(1u, std::min(16u, std::thread::hardware_concurrency()));
  if (hw <= 1 || n < 64) {
    for (int r = 0; r < n; ++r) {
      fn(r);
    }
    return;
  }
  std::vector<std::thread> pool;
  for (unsigned t = 0; t < hw; ++t) {
    pool.emplace_back([&, t] {
      give_way_to_window();
      for (int r = static_cast<int>(t); r < n; r += static_cast<int>(hw)) {
        fn(r);
      }
    });
  }
  for (auto& th : pool) {
    th.join();
  }
}

std::uint32_t seed_of(const std::string& id) noexcept {
  std::uint32_t h = 2166136261u;
  for (char c : id) {
    h = (h ^ static_cast<unsigned char>(c)) * 16777619u;
  }
  return h;
}

// ---------------------------------------------------------------------------
// The pack frame: pixel (i, j) of an n x n grid, metres east/north of the
// centre, and lat/lon.

struct Frame {
  double west, south, east, north;
  double clat, clon, coslat;
  double x_of(double lon) const noexcept { return (lon - clon) * k_m_per_deg * coslat; }
  double y_of(double lat) const noexcept { return (lat - clat) * k_m_per_deg; }
  double lon_of(double x) const noexcept { return clon + x / (k_m_per_deg * coslat); }
  double lat_of(double y) const noexcept { return clat + y / k_m_per_deg; }
  double width_m() const noexcept { return (east - west) * k_m_per_deg * coslat; }
  double height_m() const noexcept { return (north - south) * k_m_per_deg; }
};

/// World colour window decoded once, sampled bilinearly (0..1 floats).
struct WorldColor {
  int x0 = 0, y0 = 0, w = 0, h = 0, tw = 1, th = 1;
  std::vector<std::uint8_t> rgb;

  bool load(const Texture& tex, double west, double south, double east, double north) {
    if (tex.empty()) {
      return false;
    }
    tw = tex.width;
    th = tex.height;
    x0 = static_cast<int>(std::floor((west + 180.0) / 360.0 * tw)) - 3;
    const int x1 = static_cast<int>(std::ceil((east + 180.0) / 360.0 * tw)) + 3;
    y0 = static_cast<int>(std::floor((90.0 - north) / 180.0 * th)) - 3;
    const int y1 = static_cast<int>(std::ceil((90.0 - south) / 180.0 * th)) + 3;
    w = x1 - x0;
    h = y1 - y0;
    return decode_bc1_region(tex, 0, x0, y0, w, h, rgb);
  }
  Rgb at(double lat, double lon) const noexcept {
    const double x = (lon + 180.0) / 360.0 * tw - 0.5 - x0;
    const double y = (90.0 - lat) / 180.0 * th - 0.5 - y0;
    const double cx = std::clamp(x, 0.0, static_cast<double>(w - 1) - 1e-6);
    const double cy = std::clamp(y, 0.0, static_cast<double>(h - 1) - 1e-6);
    const int ix = static_cast<int>(cx);
    const int iy = static_cast<int>(cy);
    const auto fx = static_cast<float>(cx - ix);
    const auto fy = static_cast<float>(cy - iy);
    auto px = [&](int xx, int yy) {
      const std::uint8_t* p = rgb.data() + (static_cast<std::size_t>(yy) * w + xx) * 3;
      return Rgb{p[0] / 255.f, p[1] / 255.f, p[2] / 255.f};
    };
    const int ix1 = std::min(w - 1, ix + 1);
    const int iy1 = std::min(h - 1, iy + 1);
    return mix(mix(px(ix, iy), px(ix1, iy), fx), mix(px(ix, iy1), px(ix1, iy1), fx), fy);
  }
};

/// Land-cover weights from a world colour (Natural Earth palette).
struct Cover {
  float arid = 0;    ///< Sand and bare desert
  float veg = 0;     ///< Grass, crops
  float forest = 0;  ///< Dense trees
  float snow = 0;
};

Cover classify(Rgb c, float elev, float abs_lat = 0.f) noexcept {
  // Calibrated on the world texture: Sahara (217,215,170), Sahel
  // (187,164,117), Ukraine farmland (151,138,100), Germany (80,96,49),
  // Amazon (54,83,45), outback (182,144,93).
  Cover k;
  const float lum = 0.3f * c.r + 0.59f * c.g + 0.11f * c.b;
  const float gr = c.g - c.r;
  k.snow = sstep(0.74f, 0.86f, std::min({c.r, c.g, c.b})) * sstep(0.10f, 0.03f, c.r - c.b);
  k.arid = std::max(sstep(0.56f, 0.68f, lum), sstep(0.08f, 0.16f, -gr) * sstep(0.40f, 0.55f, lum));
  k.arid *= 1.f - k.snow;
  // Pale high-latitude ground is tundra, not sand.
  k.arid *= sstep(56.f, 48.f, abs_lat);
  k.forest = sstep(0.40f, 0.30f, lum) * sstep(-0.06f, 0.03f, gr) * (1.f - k.arid);
  k.veg = (1.f - k.arid) * (1.f - k.snow) * sstep(0.66f, 0.52f, lum);
  (void)elev;
  return k;
}

// ---------------------------------------------------------------------------
// Vector features drawn into the pack.

struct Segment {
  double ax, ay, bx, by;  ///< Metres in the frame
  float width;            ///< Metres
  std::uint8_t klass;
};

struct Ring {
  std::vector<double> x, y;  ///< Metres
};

double seg_dist(double px, double py, const Segment& s) noexcept {
  const double dx = s.bx - s.ax;
  const double dy = s.by - s.ay;
  const double l2 = dx * dx + dy * dy;
  double t = l2 > 0 ? ((px - s.ax) * dx + (py - s.ay) * dy) / l2 : 0.0;
  t = std::clamp(t, 0.0, 1.0);
  return std::hypot(px - (s.ax + dx * t), py - (s.ay + dy * t));
}

/// Even-odd fill of `rings` into `mask` (n x n, frame pixels), value 1.
void fill_rings(const std::vector<Ring>& rings, const Frame& f, int n,
                std::vector<std::uint8_t>& mask) {
  mask.assign(static_cast<std::size_t>(n) * n, 0);
  const double w = f.width_m();
  const double h = f.height_m();
  std::vector<double> xs;
  for (int j = 0; j < n; ++j) {
    const double y = h * 0.5 - (j + 0.5) / n * h;
    xs.clear();
    for (const Ring& r : rings) {
      const std::size_t m = r.x.size();
      for (std::size_t a = 0; a < m; ++a) {
        const std::size_t b = (a + 1) % m;
        const double ya = r.y[a];
        const double yb = r.y[b];
        if ((ya <= y && yb > y) || (yb <= y && ya > y)) {
          xs.push_back(r.x[a] + (y - ya) / (yb - ya) * (r.x[b] - r.x[a]));
        }
      }
    }
    std::sort(xs.begin(), xs.end());
    for (std::size_t k = 0; k + 1 < xs.size(); k += 2) {
      const int i0 = std::max(0, static_cast<int>(std::ceil((xs[k] + w * 0.5) / w * n - 0.5)));
      const int i1 = std::min(n - 1, static_cast<int>(std::floor((xs[k + 1] + w * 0.5) / w * n - 0.5)));
      for (int i = i0; i <= i1; ++i) {
        mask[static_cast<std::size_t>(j) * n + i] = 1;
      }
    }
  }
}

/// Distance (m) from each pixel to the nearest segment, up to `reach`.
/// `which` receives the index of that segment (or -1).
void distance_field(const std::vector<Segment>& segs, const Frame& f, int n,
                    double reach, std::uint32_t seed, double warp_m,
                    std::vector<float>& dist, std::vector<int>& which) {
  dist.assign(static_cast<std::size_t>(n) * n, static_cast<float>(reach));
  which.assign(static_cast<std::size_t>(n) * n, -1);
  if (segs.empty()) {
    return;
  }
  const double w = f.width_m();
  const double h = f.height_m();
  const double px_m = w / n;
  // The meander warp is smooth (km scale), so evaluate it on a coarse grid
  // once and interpolate, instead of per pixel per segment.
  const int step = 8;
  const int nw = n / step + 2;
  std::vector<float> warp_x;
  std::vector<float> warp_y;
  if (warp_m > 0) {
    warp_x.resize(static_cast<std::size_t>(nw) * nw);
    warp_y.resize(static_cast<std::size_t>(nw) * nw);
    parallel_rows(nw, [&](int j) {
      for (int i = 0; i < nw; ++i) {
        const double x = -w * 0.5 + (i * step + 0.5) * px_m;
        const double y = h * 0.5 - (j * step + 0.5) * px_m;
        const double wx = fbm(x, y, 3200.0, 3, seed) * warp_m;
        warp_x[static_cast<std::size_t>(j) * nw + i] = static_cast<float>(wx);
        warp_y[static_cast<std::size_t>(j) * nw + i] = static_cast<float>(fbm(x + wx, y, 3200.0, 3, seed + 7u) * warp_m);
      }
    });
  }
  auto warp_at = [&](const std::vector<float>& g, int i, int j) {
    const float fx = static_cast<float>(i) / step;
    const float fy = static_cast<float>(j) / step;
    const int i0 = std::min(static_cast<int>(fx), nw - 2);
    const int j0 = std::min(static_cast<int>(fy), nw - 2);
    const float tx = fx - i0;
    const float ty = fy - j0;
    const auto at = [&](int a, int b) { return g[static_cast<std::size_t>(b) * nw + a]; };
    return (at(i0, j0) * (1 - tx) + at(i0 + 1, j0) * tx) * (1 - ty) +
           (at(i0, j0 + 1) * (1 - tx) + at(i0 + 1, j0 + 1) * tx) * ty;
  };
  // Rows in parallel; each row tests the segments whose box reaches it.
  parallel_rows(n, [&](int j) {
    const double y0 = h * 0.5 - (j + 0.5) / n * h;
    for (std::size_t s = 0; s < segs.size(); ++s) {
      const Segment& g = segs[s];
      const double r = reach + g.width + warp_m;
      if (y0 < std::min(g.ay, g.by) - r || y0 > std::max(g.ay, g.by) + r) {
        continue;
      }
      const int i0 = std::max(0, static_cast<int>((std::min(g.ax, g.bx) - r + w * 0.5) / px_m));
      const int i1 = std::min(n - 1, static_cast<int>((std::max(g.ax, g.bx) + r + w * 0.5) / px_m) + 1);
      for (int i = i0; i <= i1; ++i) {
        double x = -w * 0.5 + (i + 0.5) * px_m;
        double y = y0;
        if (warp_m > 0) {
          // Meanders: generalised map lines wander like real channels.
          x += warp_at(warp_x, i, j);
          y += warp_at(warp_y, i, j);
        }
        const auto d = static_cast<float>(seg_dist(x, y, g) - g.width * 0.5);
        const std::size_t k = static_cast<std::size_t>(j) * n + i;
        if (d < dist[k]) {
          dist[k] = d;
          which[k] = static_cast<int>(s);
        }
      }
    }
  });
}

void build_mips(Texture& t, int bpp) {
  // Box-filter the full chain down to 1x1 (RGBA8) or keep one level.
  std::vector<std::vector<std::uint8_t>> levels;
  std::vector<std::pair<int, int>> sizes;
  levels.push_back(t.bytes);
  sizes.emplace_back(t.width, t.height);
  if (bpp == 4) {
    int w = t.width;
    int h = t.height;
    while (w > 1 || h > 1) {
      const int nw = std::max(1, w / 2);
      const int nh = std::max(1, h / 2);
      const auto& src = levels.back();
      std::vector<std::uint8_t> dst(static_cast<std::size_t>(nw) * nh * 4);
      for (int y = 0; y < nh; ++y) {
        for (int x = 0; x < nw; ++x) {
          for (int c = 0; c < 4; ++c) {
            int sum = 0;
            for (int dy = 0; dy < 2; ++dy) {
              for (int dx = 0; dx < 2; ++dx) {
                const int sx = std::min(w - 1, x * 2 + dx);
                const int sy = std::min(h - 1, y * 2 + dy);
                sum += src[(static_cast<std::size_t>(sy) * w + sx) * 4 + c];
              }
            }
            dst[(static_cast<std::size_t>(y) * nw + x) * 4 + c] = static_cast<std::uint8_t>((sum + 2) / 4);
          }
        }
      }
      levels.push_back(std::move(dst));
      sizes.emplace_back(nw, nh);
      w = nw;
      h = nh;
    }
  }
  t.bytes.clear();
  t.mips.clear();
  for (std::size_t i = 0; i < levels.size(); ++i) {
    MipLevel m;
    m.width = sizes[i].first;
    m.height = sizes[i].second;
    m.offset = t.bytes.size();
    m.size = levels[i].size();
    m.row_pitch = static_cast<std::size_t>(m.width) * bpp;
    m.rows = m.height;
    t.mips.push_back(m);
    t.bytes.insert(t.bytes.end(), levels[i].begin(), levels[i].end());
  }
}

bool point_in_ring(const Feature& f, double lat, double lon) noexcept {
  bool in = false;
  const std::size_t n = f.lon.size();
  for (std::size_t a = 0, b = n - 1; a < n; b = a++) {
    if ((f.lat[a] > lat) != (f.lat[b] > lat) &&
        lon < (f.lon[b] - f.lon[a]) * (lat - f.lat[a]) / (f.lat[b] - f.lat[a]) + f.lon[a]) {
      in = !in;
    }
  }
  return in;
}

bool segments_cross(double ax, double ay, double bx, double by, double cx,
                    double cy, double dx, double dy) noexcept {
  auto orient = [](double px, double py, double qx, double qy, double rx, double ry) {
    return (qx - px) * (ry - py) - (qy - py) * (rx - px);
  };
  const double o1 = orient(ax, ay, bx, by, cx, cy);
  const double o2 = orient(ax, ay, bx, by, dx, dy);
  const double o3 = orient(cx, cy, dx, dy, ax, ay);
  const double o4 = orient(cx, cy, dx, dy, bx, by);
  return ((o1 > 0) != (o2 > 0)) && ((o3 > 0) != (o4 > 0));
}

}  // namespace

// ---------------------------------------------------------------------------

namespace {
// The world water mask is coarse and can sit a few km off the coast; ground
// below sea level next to open water is sea as well (but not inland
// depressions such as Qattara, far from any water).
float sea_or_water(const TerrainSet& terrain, double lat, double lon) noexcept {
  float wv = terrain.water(lat, lon);
  const float e = terrain.world_height_m(lat, lon);
  if (e < -4.f && wv < 0.99f) {
    const double coslat = std::max(0.15, std::cos(lat * k_pi / 180.0));
    float near_water = 0.f;
    for (int a = 0; a < 8 && near_water < 0.5f; ++a) {
      const double ang = a * k_pi / 4.0;
      near_water = std::max(near_water, terrain.water(lat + 0.3 * std::sin(ang), lon + 0.3 * std::cos(ang) / coslat));
    }
    if (near_water >= 0.5f) {
      wv = std::max(wv, sstep(-4.f, -20.f, e));
    }
  }
  return wv;
}
}  // namespace

TheaterCell theater_cell(double lat, double lon) noexcept {
  TheaterCell c;
  const double step = k_cell_plate_deg;
  lat = std::clamp(lat, -80.0, 80.0 - 1e-9);
  c.row = static_cast<int>(std::floor(lat / step));
  const double clat = (c.row + 0.5) * step;
  const double coslat = std::max(0.15, std::cos(clat * k_pi / 180.0));
  // Whole number of columns around the world so cells meet at the dateline.
  const int cols = std::max(1, static_cast<int>(std::floor(360.0 * coslat / step)));
  const double lstep = 360.0 / cols;
  double l = std::fmod(lon + 180.0, 360.0);
  if (l < 0) {
    l += 360.0;
  }
  c.col = std::min(cols - 1, static_cast<int>(std::floor(l / lstep)));
  const double clon = -180.0 + (c.col + 0.5) * lstep;
  c.center = {clat, clon};
  // The sector frame covers the central two thirds of a pack (as for the
  // imagery packs), so the pack is 1.5 plates across.
  c.south = clat - step * 0.75;
  c.north = clat + step * 0.75;
  c.west = clon - lstep * 0.75;
  c.east = clon + lstep * 0.75;
  c.id = "cell_" + std::to_string(c.row) + "_" + std::to_string(c.col);
  return c;
}

float cell_land_fraction(const TerrainSet& terrain, const TheaterCell& cell) noexcept {
  int land = 0;
  int total = 0;
  for (int j = 0; j < 9; ++j) {
    for (int i = 0; i < 9; ++i) {
      const double lat = cell.south + (cell.north - cell.south) * (1.0 / 6.0 + (j + 0.5) / 9.0 * 2.0 / 3.0);
      const double lon = cell.west + (cell.east - cell.west) * (1.0 / 6.0 + (i + 0.5) / 9.0 * 2.0 / 3.0);
      land += sea_or_water(terrain, lat, lon) < 0.5f ? 1 : 0;
      ++total;
    }
  }
  return static_cast<float>(land) / static_cast<float>(total);
}

Theater synthesize_theater(const TerrainSet& terrain, const FeatureSet* features,
                           const TheaterCell& cell, const SynthOptions& options) {
  Theater t;
  t.id = cell.id;
  t.center = cell.center;
  t.west = cell.west;
  t.south = cell.south;
  t.east = cell.east;
  t.north = cell.north;
  t.synthetic = true;
  {
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.2f%c %.2f%c", std::abs(cell.center.lat),
                  cell.center.lat >= 0 ? 'N' : 'S', std::abs(cell.center.lon),
                  cell.center.lon >= 0 ? 'E' : 'W');
    t.name = buf;
  }
  const std::uint32_t seed = seed_of(cell.id);
  const Frame f{cell.west, cell.south, cell.east, cell.north, cell.center.lat, cell.center.lon,
                std::cos(cell.center.lat * k_pi / 180.0)};
  // Noise uses a frame anchored to whole cells so neighbours share detail
  // statistics but never repeat.
  const double ox = cell.col * 7919.0;
  const double oy = cell.row * 6007.0;
  const int nc = std::max(64, options.color_px);
  const int nh = std::max(32, options.height_px);
  const double W = f.width_m();
  const double H = f.height_m();

  WorldColor world;
  world.load(terrain.world_color(), cell.west - 0.2, cell.south - 0.2, cell.east + 0.2, cell.north + 0.2);

  // Coarse world fields on a small grid: colour, elevation, relief, water.
  const int ng = 64;
  std::vector<Rgb> g_col(static_cast<std::size_t>(ng) * ng);
  std::vector<float> g_elev(static_cast<std::size_t>(ng) * ng);
  std::vector<float> g_water(static_cast<std::size_t>(ng) * ng);
  for (int j = 0; j < ng; ++j) {
    for (int i = 0; i < ng; ++i) {
      double x = -W * 0.5 + (i + 0.5) / ng * W;
      double y = H * 0.5 - (j + 0.5) / ng * H;
      // Warp the lookup so the 5 km world texels lose their grid.
      const double wx = x + fbm(x + ox, y + oy, 9000.0, 3, seed + 11u) * 1800.0;
      const double wy = y + fbm(x + ox, y + oy, 9000.0, 3, seed + 12u) * 1800.0;
      const double lat = f.lat_of(wy);
      const double lon = f.lon_of(wx);
      const std::size_t k = static_cast<std::size_t>(j) * ng + i;
      g_col[k] = world.rgb.empty() ? Rgb{0.6f, 0.5f, 0.35f} : world.at(lat, lon);
      g_elev[k] = terrain.world_height_m(f.lat_of(y), f.lon_of(x));
      g_water[k] = sea_or_water(terrain, lat, lon);
    }
  }
  // Local relief (spread of world elevation within ~12 km) drives how
  // rugged the detail is.
  std::vector<float> g_relief(static_cast<std::size_t>(ng) * ng);
  {
    const int nr = 16;  // coarse relief grid, upsampled below
    std::vector<float> coarse(static_cast<std::size_t>(nr) * nr);
    for (int j = 0; j < nr; ++j) {
      for (int i = 0; i < nr; ++i) {
        const double lat = cell.north - (j + 0.5) / nr * (cell.north - cell.south);
        const double lon = cell.west + (i + 0.5) / nr * (cell.east - cell.west);
        float lo = 1e9f;
        float hi = -1e9f;
        for (int dj = -3; dj <= 3; ++dj) {
          for (int di = -3; di <= 3; ++di) {
            const float e = terrain.world_height_m(lat + dj * 0.036, lon + di * 0.036 / f.coslat);
            lo = std::min(lo, e);
            hi = std::max(hi, e);
          }
        }
        coarse[static_cast<std::size_t>(j) * nr + i] = std::max(0.f, hi - std::max(lo, 0.f));
      }
    }
    for (int j = 0; j < ng; ++j) {
      for (int i = 0; i < ng; ++i) {
        const double cx = std::clamp((i + 0.5) / ng * nr - 0.5, 0.0, nr - 1.0001);
        const double cy = std::clamp((j + 0.5) / ng * nr - 0.5, 0.0, nr - 1.0001);
        const int ix = static_cast<int>(cx);
        const int iy = static_cast<int>(cy);
        const auto fx = static_cast<float>(cx - ix);
        const auto fy = static_cast<float>(cy - iy);
        const auto at = [&](int a, int b) { return coarse[static_cast<std::size_t>(b) * nr + a]; };
        g_relief[static_cast<std::size_t>(j) * ng + i] =
            mix(mix(at(ix, iy), at(ix + 1, iy), fx), mix(at(ix, iy + 1), at(ix + 1, iy + 1), fx), fy);
      }
    }
  }
  auto grid = [&](const auto& v, double x, double y) {
    const double gx = std::clamp((x + W * 0.5) / W * ng - 0.5, 0.0, ng - 1.0001);
    const double gy = std::clamp((H * 0.5 - y) / H * ng - 0.5, 0.0, ng - 1.0001);
    const int ix = static_cast<int>(gx);
    const int iy = static_cast<int>(gy);
    const auto fx = static_cast<float>(gx - ix);
    const auto fy = static_cast<float>(gy - iy);
    const auto& a = v[static_cast<std::size_t>(iy) * ng + ix];
    const auto& b = v[static_cast<std::size_t>(iy) * ng + ix + 1];
    const auto& c = v[static_cast<std::size_t>(iy + 1) * ng + ix];
    const auto& d = v[static_cast<std::size_t>(iy + 1) * ng + ix + 1];
    return mix(mix(a, b, fx), mix(c, d, fx), fy);
  };

  // Land from the admin outlines (accurate coastlines), at colour
  // resolution and softened over ~150 m. The world water mask is a few km
  // off in places; the outlines are what the sector map draws.
  std::vector<float> land_soft;
  if (options.admin != nullptr && !options.admin->empty()) {
    std::vector<std::uint32_t> ids;
    options.admin->query(cell.west, cell.south, cell.east, cell.north, ids);
    std::vector<Ring> land_rings;
    for (std::uint32_t id : ids) {
      for (const auto& ring : options.admin->at(id).rings) {
        Ring r;
        r.x.reserve(ring.size());
        r.y.reserve(ring.size());
        for (const LatLon& p : ring) {
          r.x.push_back(f.x_of(p.lon));
          r.y.push_back(f.y_of(p.lat));
        }
        land_rings.push_back(std::move(r));
      }
    }
    if (!land_rings.empty()) {
      std::vector<std::uint8_t> m;
      fill_rings(land_rings, f, nc, m);
      land_soft.assign(m.begin(), m.end());
      const int rad = std::max(1, static_cast<int>(150.0 / (W / nc)));
      std::vector<float> tmp(land_soft.size());
      for (int pass = 0; pass < 2; ++pass) {
        // Separable box blur: rows, then columns.
        for (int j = 0; j < nc; ++j) {
          float acc = 0.f;
          for (int i = -rad; i < nc + rad; ++i) {
            const int add = i + rad;
            const int sub = i - rad - 1;
            const auto at = [&](int ii, int jj) {
              return pass == 0 ? land_soft[static_cast<std::size_t>(jj) * nc + ii]
                               : land_soft[static_cast<std::size_t>(ii) * nc + jj];
            };
            if (add >= 0 && add < nc) acc += at(add, j);
            if (sub >= 0 && sub < nc) acc -= at(sub, j);
            if (i >= 0 && i < nc) {
              (pass == 0 ? tmp[static_cast<std::size_t>(j) * nc + i]
                         : tmp[static_cast<std::size_t>(i) * nc + j]) = acc / (2 * rad + 1);
            }
          }
        }
        land_soft.swap(tmp);
      }
      // Coarse cells the world imagery paints as sea but the outlines call
      // land: borrow colour from neighbouring land cells.
      std::vector<std::uint8_t> ok(static_cast<std::size_t>(ng) * ng, 1);
      for (int j = 0; j < ng; ++j) {
        for (int i = 0; i < ng; ++i) {
          const int ci = std::min(nc - 1, (2 * i + 1) * nc / (2 * ng));
          const int cj = std::min(nc - 1, (2 * j + 1) * nc / (2 * ng));
          const std::size_t k = static_cast<std::size_t>(j) * ng + i;
          if (land_soft[static_cast<std::size_t>(cj) * nc + ci] > 0.5f && g_water[k] > 0.3f) {
            ok[k] = 0;
          }
        }
      }
      for (int iter = 0; iter < ng; ++iter) {
        bool changed = false;
        std::vector<std::uint8_t> next = ok;
        for (int j = 0; j < ng; ++j) {
          for (int i = 0; i < ng; ++i) {
            const std::size_t k = static_cast<std::size_t>(j) * ng + i;
            if (ok[k]) {
              continue;
            }
            Rgb sum{0.f, 0.f, 0.f};
            int cnt = 0;
            for (int dj = -1; dj <= 1; ++dj) {
              for (int di = -1; di <= 1; ++di) {
                const int ii = i + di;
                const int jj = j + dj;
                if (ii < 0 || jj < 0 || ii >= ng || jj >= ng) continue;
                const std::size_t kk = static_cast<std::size_t>(jj) * ng + ii;
                if (ok[kk] && g_water[kk] < 0.3f) {
                  sum = {sum.r + g_col[kk].r, sum.g + g_col[kk].g, sum.b + g_col[kk].b};
                  ++cnt;
                }
              }
            }
            if (cnt > 0) {
              g_col[k] = scale(sum, 1.f / static_cast<float>(cnt));
              g_water[k] = 0.f;
              next[k] = 1;
              changed = true;
            }
          }
        }
        ok.swap(next);
        if (!changed) {
          break;
        }
      }
    }
  }
  const bool have_land = !land_soft.empty();
  auto land_at = [&](double x, double y) {
    const int i = std::clamp(static_cast<int>((x + W * 0.5) / W * nc), 0, nc - 1);
    const int j = std::clamp(static_cast<int>((H * 0.5 - y) / H * nc), 0, nc - 1);
    return land_soft[static_cast<std::size_t>(j) * nc + i];
  };

  // Features in (and a margin around) the pack.
  std::vector<Segment> rivers;
  std::vector<Segment> roads;
  std::vector<Segment> rails;
  std::vector<Ring> lakes;
  std::vector<Ring> urban;
  struct Spot {
    double x, y;
    int klass;
    std::uint32_t h;
  };
  std::vector<Spot> airports;
  std::vector<Spot> towns;
  int best_town = 1000;
  if (features && features->loaded()) {
    std::vector<std::uint32_t> ids;
    const double m = 0.05;
    features->query(cell.west - m, cell.south - m, cell.east + m, cell.north + m, ids);
    for (std::uint32_t id : ids) {
      const Feature& ft = features->at(id);
      const std::size_t n = ft.lon.size();
      switch (ft.kind) {
        case FeatureKind::River: {
                    // Wider than life (like roads) so they read at operational zoom.
          const float wdt = ft.klass <= 1 ? 900.f : ft.klass <= 3 ? 520.f : ft.klass <= 5 ? 320.f
                            : ft.klass <= 7 ? 220.f : 170.f;
          for (std::size_t k = 0; k + 1 < n; ++k) {
            rivers.push_back({f.x_of(ft.lon[k]), f.y_of(ft.lat[k]), f.x_of(ft.lon[k + 1]),
                              f.y_of(ft.lat[k + 1]), wdt, ft.klass});
          }
          break;
        }
        case FeatureKind::Road: {
          // Drawn wider than life so they read at operational zoom.
          const float wdt = ft.klass == 0 ? 70.f : ft.klass == 1 ? 52.f : 40.f;
          for (std::size_t k = 0; k + 1 < n; ++k) {
            roads.push_back({f.x_of(ft.lon[k]), f.y_of(ft.lat[k]), f.x_of(ft.lon[k + 1]),
                             f.y_of(ft.lat[k + 1]), wdt, ft.klass});
          }
          break;
        }
        case FeatureKind::Railway: {
          for (std::size_t k = 0; k + 1 < n; ++k) {
            rails.push_back({f.x_of(ft.lon[k]), f.y_of(ft.lat[k]), f.x_of(ft.lon[k + 1]),
                             f.y_of(ft.lat[k + 1]), 34.f, ft.klass});
          }
          break;
        }
        case FeatureKind::Lake:
        case FeatureKind::Urban: {
          Ring r;
          for (std::size_t k = 0; k < n; ++k) {
            r.x.push_back(f.x_of(ft.lon[k]));
            r.y.push_back(f.y_of(ft.lat[k]));
          }
          (ft.kind == FeatureKind::Lake ? lakes : urban).push_back(std::move(r));
          break;
        }
        case FeatureKind::Airport:
          airports.push_back({f.x_of(ft.lon[0]), f.y_of(ft.lat[0]), ft.klass, seed_of(ft.name)});
          break;
        case FeatureKind::Town:
          towns.push_back({f.x_of(ft.lon[0]), f.y_of(ft.lat[0]), ft.klass, seed_of(ft.name)});
          // Name the region after its biggest town.
          if (!ft.name.empty() && t.contains(ft.lat[0], ft.lon[0]) && ft.klass < best_town) {
            best_town = ft.klass;
            t.name = ft.name;
          }
          break;
      }
    }
  }
  // Built-up radius of a town with no outline, from its Natural Earth rank
  // (rank 3, e.g. Kandahar, is about 5 km across).
  auto town_radius = [](int klass) {
    const double k = std::max(0, 10 - klass);
    return 450.0 + k * k * 45.0;
  };
  // No town on the plate: name it after the nearest one within ~50 km.
  if (best_town == 1000 && features && features->loaded()) {
    std::vector<std::uint32_t> ids;
    const double m = 0.45;
    features->query(cell.west - m, cell.south - m, cell.east + m, cell.north + m, ids);
    double best_d = 1e18;
    for (std::uint32_t id : ids) {
      const Feature& ft = features->at(id);
      if (ft.kind != FeatureKind::Town || ft.name.empty()) {
        continue;
      }
      const double dx = f.x_of(ft.lon[0]);
      const double dy = f.y_of(ft.lat[0]);
      const double d = dx * dx + dy * dy;
      if (d < best_d) {
        best_d = d;
        t.name = ft.name;
      }
    }
  }
  // Towns without an urban outline still get a built-up blob.
  for (const Spot& s : towns) {
    const double lat = f.lat_of(s.y);
    const double lon = f.lon_of(s.x);
    bool covered = false;
    if (features) {
      std::vector<std::uint32_t> ids;
      features->query(lon - 0.01, lat - 0.01, lon + 0.01, lat + 0.01, ids);
      for (std::uint32_t id : ids) {
        const Feature& ft = features->at(id);
        if (ft.kind == FeatureKind::Urban && point_in_ring(ft, lat, lon)) {
          covered = true;
          break;
        }
      }
    }
    if (covered) {
      continue;
    }
    const double r = town_radius(s.klass);
    Ring ring;
    for (int a = 0; a < 24; ++a) {
      const double ang = a / 24.0 * 2.0 * k_pi;
      const double rr = r * (0.75 + 0.5 * unit(hash3(a, s.klass, s.h)));
      ring.x.push_back(s.x + std::cos(ang) * rr);
      ring.y.push_back(s.y + std::sin(ang) * rr);
    }
    urban.push_back(std::move(ring));
  }

  // Distance fields and masks at colour resolution.
  const double px_m = W / nc;
  std::vector<float> d_river;
  std::vector<int> w_river;
  std::vector<float> d_road;
  std::vector<int> w_road;
  distance_field(rivers, f, nc, 4000.0, seed + 21u, 420.0, d_river, w_river);
  distance_field(roads, f, nc, 90.0, seed + 22u, 0.0, d_road, w_road);
  std::vector<float> d_rail;
  std::vector<int> w_rail;
  distance_field(rails, f, nc, 90.0, seed + 23u, 0.0, d_rail, w_rail);
  std::vector<std::uint8_t> m_lake;
  std::vector<std::uint8_t> m_urban;
  fill_rings(lakes, f, nc, m_lake);
  fill_rings(urban, f, nc, m_urban);
  // Soften the urban mask (edge falloff over ~250 m) with a cheap box blur.
  std::vector<float> urban_soft(static_cast<std::size_t>(nc) * nc);
  {
    const int rad = std::max(1, static_cast<int>(250.0 / px_m));
    std::vector<float> tmp(static_cast<std::size_t>(nc) * nc);
    for (int j = 0; j < nc; ++j) {
      float acc = 0;
      for (int i = -rad; i < nc + rad; ++i) {
        const int add = i + rad;
        const int sub = i - rad - 1;
        if (add >= 0 && add < nc) acc += m_urban[static_cast<std::size_t>(j) * nc + add];
        if (sub >= 0 && sub < nc) acc -= m_urban[static_cast<std::size_t>(j) * nc + sub];
        if (i >= 0 && i < nc) tmp[static_cast<std::size_t>(j) * nc + i] = acc / (2 * rad + 1);
      }
    }
    for (int i = 0; i < nc; ++i) {
      float acc = 0;
      for (int j = -rad; j < nc + rad; ++j) {
        const int add = j + rad;
        const int sub = j - rad - 1;
        if (add >= 0 && add < nc) acc += tmp[static_cast<std::size_t>(add) * nc + i];
        if (sub >= 0 && sub < nc) acc -= tmp[static_cast<std::size_t>(sub) * nc + i];
        if (j >= 0 && j < nc) urban_soft[static_cast<std::size_t>(j) * nc + i] = acc / (2 * rad + 1);
      }
    }
  }

  // Wide blur of the urban mask: high deep inside a town (its core).
  std::vector<float> urban_core(static_cast<std::size_t>(nc) * nc, 0.f);
  {
    const int rad = std::max(1, static_cast<int>(700.0 / px_m));
    std::vector<float> tmp(static_cast<std::size_t>(nc) * nc);
    for (int j = 0; j < nc; ++j) {
      float acc = 0;
      for (int i = -rad; i < nc + rad; ++i) {
        const int add = i + rad;
        const int sub = i - rad - 1;
        if (add >= 0 && add < nc) acc += urban_soft[static_cast<std::size_t>(j) * nc + add];
        if (sub >= 0 && sub < nc) acc -= urban_soft[static_cast<std::size_t>(j) * nc + sub];
        if (i >= 0 && i < nc) tmp[static_cast<std::size_t>(j) * nc + i] = acc / (2 * rad + 1);
      }
    }
    for (int i = 0; i < nc; ++i) {
      float acc = 0;
      for (int j = -rad; j < nc + rad; ++j) {
        const int add = j + rad;
        const int sub = j - rad - 1;
        if (add >= 0 && add < nc) acc += tmp[static_cast<std::size_t>(add) * nc + i];
        if (sub >= 0 && sub < nc) acc -= tmp[static_cast<std::size_t>(sub) * nc + i];
        if (j >= 0 && j < nc) urban_core[static_cast<std::size_t>(j) * nc + i] = acc / (2 * rad + 1);
      }
    }
  }

  // Shared per-point model: ground height (m) and the pieces colour needs.
  struct Ground {
    float h = 0;
    float dune = 0;  ///< Dune crest phase 0..1
    Cover cover;
    Rgb base;
    float elev = 0;
    float relief = 0;
    float water = 0;
    float woods = 0;  ///< Tree cover 0..1 (forest land cover plus woodlots)
    float alpine = 0;  ///< Above the tree line on humid mountains
    float bare = 0;    ///< Bare rock zone, well above the tree line
  };
  auto ground = [&](double x, double y, float river_d, float river_w) {
    Ground g;
    g.base = grid(g_col, x, y);
    g.elev = grid(g_elev, x, y);
    g.relief = grid(g_relief, x, y);
    g.water = have_land ? 1.f - land_at(x, y) : grid(g_water, x, y);
    if (g.water > 0.02f && g.water < 0.98f) {
      // Ragged coastline instead of the smooth interpolated one.
      g.water = std::clamp(g.water + 0.22f * fbm(x + ox, y + oy, 1600.0, 4, seed + 13u), 0.f, 1.f);
    }
    g.cover = classify(g.base, g.elev, static_cast<float>(std::abs(f.clat)));
    g.relief = grid(g_relief, x, y);
    {
      // Mid-latitude mountains are wet (Alps, Caucasus, Rockies, Andes
      // south): pale world texels there are rock and snow, not desert.
      const float wet = sstep(300.f, 800.f, g.relief) * sstep(40.f, 45.f, static_cast<float>(std::abs(f.clat)));
      g.cover.veg = std::max(g.cover.veg, g.cover.arid * wet);
      g.cover.arid *= 1.f - wet;
    }
    const double X = x + ox;
    const double Y = y + oy;
    const float amp = std::clamp(g.relief * 0.3f, 6.f, 600.f);
    float h = g.elev;
    h += fbm(X, Y, 5200.0, 5, seed + 31u) * amp * 0.55f;
    const float rugged = sstep(150.f, 900.f, g.relief);
    h += (ridged(X, Y, 4200.0, 5, seed + 32u) - 0.35f) * amp * 0.9f * rugged;
    // Dunes: long transverse ridges with wandering crests, in sand seas.
    const float field = sstep(-0.15f, 0.35f, fbm(X, Y, 14000.0, 2, seed + 33u));
    const float sand = g.cover.arid * field * (1.f - rugged);
    if (sand > 0.01f) {
      // One wind direction per cell; local coordinates keep the phase
      // gradient steady (no moire).
      const double ang = 0.35 + 0.9 * unit(seed * 2654435761u + 34u);
      const double u = x * std::cos(ang) + y * std::sin(ang) +
                       fbm(X, Y, 1800.0, 3, seed + 35u) * 180.0;
      const double lambda = 520.0;
      const double ph = u / lambda - std::floor(u / lambda);
      // Asymmetric profile: gentle windward slope, steep lee face.
      const float prof = ph < 0.78 ? static_cast<float>(ph / 0.78) : static_cast<float>((1.0 - ph) / 0.22);
      const float crest = prof * prof * (3.f - 2.f * prof);
      const float second = vnoise(X / 260.0, Y / 260.0, seed + 36u);
      g.dune = crest;
      h += (crest * 11.f + second * 3.f) * sand;
    }
    // Wadi beds cut into desert ground.
    if (g.cover.arid > 0.05f) {
      const float wn = std::abs(fbm(X, Y, 4200.0, 4, seed + 60u));
      h -= sstep(0.07f, 0.015f, wn) * 3.f * g.cover.arid;
    }
    // River valleys and channel beds.
    if (river_w > 0) {
      const float vw = river_w * 2.5f + 900.f;
      const float v = std::exp(-(river_d * river_d) / (vw * vw));
      h -= v * (6.f + river_w * 0.03f);
      if (river_d < 0) {
        h -= 3.f;
      }
    }
    // Woods: forest cover, plus woodlots and riverside forest in farmland.
    {
      const float lot = sstep(0.2f, 0.34f, fbm(X, Y, 3600.0, 4, seed + 70u));
      const float near_river = river_w > 0 ? sstep(1800.f, 300.f, river_d) * 0.9f : 0.f;
      const float lots = std::max(lot, near_river * sstep(-0.2f, 0.2f, fbm(X, Y, 900.0, 3, seed + 71u)));
      const float alat = static_cast<float>(std::abs(f.clat));
      const float humid = 1.f - g.cover.arid;
      // Boreal belt: patchy taiga between the steppe and the tundra.
      const float boreal = sstep(50.f, 55.f, alat) * sstep(69.f, 64.f, alat) * humid *
                           sstep(-0.08f, 0.04f, fbm(X, Y, 5000.0, 4, seed + 78u) + 0.25f * fbm(X, Y, 700.0, 2, seed + 92u));
      // Mountain forest on humid slopes below the tree line.
      const float tree_line = 4200.f - 75.f * std::max(0.f, alat - 20.f);
      const float montane = humid * sstep(400.f, 900.f, g.relief) *
                            sstep(tree_line, tree_line - 400.f, h) *
                            sstep(-0.3f, 0.1f, fbm(X, Y, 2200.0, 3, seed + 79u));
      g.woods = std::clamp(std::max({g.cover.forest * sstep(-0.5f, -0.1f, fbm(X, Y, 2500.0, 3, seed + 72u)),
                                     lots * g.cover.veg, boreal, montane}),
                           0.f, 1.f) * (1.f - sstep(0.3f, 0.6f, g.water));
      g.alpine = humid * sstep(tree_line - 300.f, tree_line + 200.f, h);
      g.bare = humid * sstep(tree_line + 350.f, tree_line + 900.f, h + 250.f * fbm(X, Y, 1800.0, 3, seed + 91u));
      // Canopy stands above the fields, so woods cast hill-shade edges.
      h += g.woods * 14.f;
    }
    g.h = h;
    return g;
  };

  // Height texture.
  t.height.format = TexFormat::R16;
  t.height.width = nh;
  t.height.height = nh;
  t.height.bytes.assign(static_cast<std::size_t>(nh) * nh * 2, 0);
  parallel_rows(nh, [&](int j) {
    for (int i = 0; i < nh; ++i) {
      const double x = -W * 0.5 + (i + 0.5) / nh * W;
      const double y = H * 0.5 - (j + 0.5) / nh * H;
      const int ci = std::min(nc - 1, static_cast<int>((i + 0.5) / nh * nc));
      const int cj = std::min(nc - 1, static_cast<int>((j + 0.5) / nh * nc));
      const std::size_t ck = static_cast<std::size_t>(cj) * nc + ci;
      const int wr = w_river[ck];
      const Ground g = ground(x, y, d_river[ck], wr >= 0 ? rivers[static_cast<std::size_t>(wr)].width : 0.f);
      float h = g.h;
      if (g.water > 0.5f) {
        h = std::min(h, -5.f);
      } else if (have_land) {
        h = std::max(h, 2.f);  // coarse world elevation dips below 0 near coasts
      }
      const int v = std::clamp(static_cast<int>(std::lround(h + 32768.f)), 0, 65535);
      t.height.bytes[(static_cast<std::size_t>(j) * nh + i) * 2] = static_cast<std::uint8_t>(v & 0xFF);
      t.height.bytes[(static_cast<std::size_t>(j) * nh + i) * 2 + 1] = static_cast<std::uint8_t>(v >> 8);
    }
  });
  build_mips(t.height, 2);

  // Colour texture.
  t.color.format = TexFormat::Rgba8;
  t.color.width = nc;
  t.color.height = nc;
  t.color.bytes.assign(static_cast<std::size_t>(nc) * nc * 4, 255);
  const Rgb sand_light{0.80f, 0.65f, 0.46f};
  const Rgb sand_dark{0.64f, 0.47f, 0.31f};
  const Rgb gravel{0.43f, 0.35f, 0.27f};
  const Rgb riparian{0.20f, 0.25f, 0.14f};
  const Rgb water_c{0.24f, 0.32f, 0.34f};
  const Rgb ocean_c{0.11f, 0.20f, 0.25f};
  const Rgb rock{0.52f, 0.49f, 0.45f};
  const Rgb snow_c{0.88f, 0.90f, 0.92f};
  const std::array<Rgb, 11> crops = {Rgb{0.30f, 0.42f, 0.17f}, Rgb{0.44f, 0.50f, 0.22f},
                                     Rgb{0.25f, 0.35f, 0.15f}, Rgb{0.62f, 0.55f, 0.33f},
                                     Rgb{0.40f, 0.33f, 0.24f}, Rgb{0.50f, 0.47f, 0.28f},
                                     Rgb{0.35f, 0.45f, 0.20f}, Rgb{0.56f, 0.50f, 0.36f},
                                     Rgb{0.38f, 0.53f, 0.18f}, Rgb{0.70f, 0.60f, 0.32f},
                                     Rgb{0.33f, 0.28f, 0.21f}};
  parallel_rows(nc, [&](int j) {
    for (int i = 0; i < nc; ++i) {
      const std::size_t k = static_cast<std::size_t>(j) * nc + i;
      const double x = -W * 0.5 + (i + 0.5) * px_m;
      const double y = H * 0.5 - (j + 0.5) * px_m;
      const double X = x + ox;
      const double Y = y + oy;
      const int wr = w_river[k];
      const float rw = wr >= 0 ? rivers[static_cast<std::size_t>(wr)].width : 0.f;
      const Ground g = ground(x, y, d_river[k], rw);
      const Cover& cv = g.cover;

      // Warped 3 km grid shared by field blocks and the country roads that
      // run between them, so neither reads as a ruled square grid.
      const double wx = X + fbm(X, Y, 7000.0, 2, seed + 81u) * 520.0;
      const double wy = Y + fbm(X, Y, 7000.0, 2, seed + 82u) * 520.0;
      // Base: world colour with variation at several scales.
      const float macro = fbm(X, Y, 6000.0, 3, seed + 41u);
      const float meso = fbm(X, Y, 900.0, 3, seed + 42u);
      const float micro = fbm(X, Y, 110.0, 2, seed + 43u);
      Rgb c = scale(g.base, 1.f + 0.10f * macro + 0.07f * meso + 0.06f * micro);

      // Deserts: sand palette, darker gravel plains, dune crests.
      if (cv.arid > 0.01f) {
        Rgb s = mix(sand_dark, sand_light, std::clamp(0.55f + 0.5f * macro + 0.35f * g.dune - 0.2f, 0.f, 1.f));
        const float reg = sstep(0.0f, 0.5f, fbm(X, Y, 5200.0, 4, seed + 44u));
        s = mix(s, scale(gravel, 1.f + 0.2f * micro), reg * 0.45f);
        s = scale(s, 1.f + 0.05f * micro + 0.04f * meso);
        // Dry wadis: pale sandy beds edged with dark shrubs.
        const float wn = std::abs(fbm(X, Y, 4200.0, 4, seed + 60u));
        const float wadi_zone = sstep(-0.3f, 0.2f, fbm(X, Y, 15000.0, 2, seed + 61u));
        const float bed = sstep(0.03f, 0.01f, wn) * wadi_zone;
        const float bank = sstep(0.08f, 0.035f, wn) * (1.f - bed) * wadi_zone;
        const float shrub = sstep(0.62f, 0.8f, vnoise(X / 22.0, Y / 22.0, seed + 62u));
        s = mix(s, scale(sand_light, 1.06f + 0.05f * micro), bed * 0.8f);
        s = mix(s, scale(riparian, 1.4f), bank * shrub * 0.75f);
        // Scattered scrub everywhere, denser on the desert margins.
        const float scrub = sstep(0.78f, 0.9f, vnoise(X / 16.0, Y / 16.0, seed + 63u)) *
                            (0.35f + 0.65f * (1.f - cv.arid));
        s = mix(s, scale(s, 0.62f), scrub * 0.7f);
        // Vehicle tracks: thin pale lines wandering across the plain.
        const float tn = std::abs(fbm(X, Y, 11000.0, 3, seed + 64u));
        const float track = sstep(0.006f, 0.0015f, tn) * sstep(0.f, 0.4f, fbm(X, Y, 20000.0, 1, seed + 65u));
        s = mix(s, scale(sand_light, 1.12f), track * 0.7f);
        c = mix(c, s, cv.arid * 0.8f);
      }
      // Grass and crops: field patchwork in lowlands.
      if (cv.veg > 0.01f) {
        const float lowland = sstep(2200.f, 1200.f, g.elev) * (1.f - cv.forest);
        // Strip fields in blocks of a few km, each block with its own
        // orientation, like cadastral farmland seen from orbit.
        const auto bx = static_cast<std::int64_t>(std::floor(wx / 3000.0));
        const auto by = static_cast<std::int64_t>(std::floor(wy / 3000.0));
        const std::uint32_t bh = hash3(bx, by, seed + 45u);
        const double fa = (unit(bh) - 0.5) * 0.5 + (unit(bh * 3u + 1u) < 0.5 ? 0.0 : k_pi * 0.5);
        const double fu = X * std::cos(fa) + Y * std::sin(fa);
        const double fv = -X * std::sin(fa) + Y * std::cos(fa);
        const double row_len = 900.0 + 500.0 * unit(bh * 5u + 2u);
        const auto row = static_cast<std::int64_t>(std::floor(fv / row_len));
        const double strip_w = 180.0 + 260.0 * unit(hash3(row, bx, seed + 46u));
        const double su = fu + unit(hash3(row, by, seed + 47u)) * 400.0;
        const auto strip = static_cast<std::int64_t>(std::floor(su / strip_w));
        const std::uint32_t fid = hash3(strip, row, seed + 48u);
        Rgb field = scale(crops[fid % crops.size()], 1.15f);
        // Some blocks are meadow or pasture rather than strip fields.
        if (unit(bh * 11u + 5u) < 0.18f) {
          field = scale(mix(Rgb{0.36f, 0.45f, 0.21f}, Rgb{0.46f, 0.48f, 0.27f}, unit(bh >> 9)),
                        0.92f + 0.16f * vnoise(X / 40.0, Y / 40.0, seed + 85u));
        }
        field = mix(c, field, 0.86f);
        const double eu = std::min(su / strip_w - std::floor(su / strip_w),
                                   1.0 - (su / strip_w - std::floor(su / strip_w))) * strip_w;
        const double ev = std::min(fv / row_len - std::floor(fv / row_len),
                                   1.0 - (fv / row_len - std::floor(fv / row_len))) * row_len;
        const float hedge = sstep(22.f, 6.f, static_cast<float>(std::min(eu, ev)));
        field = mix(field, scale(field, 0.72f), hedge * 0.8f);
        const float farm = lowland * sstep(-0.75f, -0.35f, fbm(X, Y, 9000.0, 2, seed + 49u));
        c = mix(c, field, cv.veg * farm);
        // Windbreak tree lines along the long field edges.
        const float belt = sstep(26.f, 10.f, static_cast<float>(ev)) *
                           sstep(-0.2f, 0.2f, fbm(X, Y, 2500.0, 2, seed + 73u));
        const Rgb crown = scale(Rgb{0.17f, 0.23f, 0.12f},
                                0.7f + 0.6f * vnoise(X / 13.0, Y / 13.0, seed + 74u));
        c = mix(c, crown, cv.veg * farm * belt * 0.85f);
      }
      // Woods: individual crowns, darker on the shadowed side of clumps.
      if (g.woods > 0.01f) {
        const float crowns = vnoise(X / 11.0, Y / 11.0, seed + 75u);
        const float clump = vnoise(X / 70.0, Y / 70.0, seed + 76u);
        const Rgb leaf = mix(Rgb{0.19f, 0.29f, 0.13f}, Rgb{0.31f, 0.40f, 0.19f}, clump);
        const Rgb tree = scale(leaf, 0.62f + 0.75f * crowns);
        const float edge_gap = sstep(0.05f, 0.25f, g.woods);
        c = mix(c, tree, std::clamp(g.woods * 1.6f, 0.f, 1.f) * edge_gap);
      }
      // Tundra: olive-brown ground with thaw ponds.
      const float tundra = sstep(58.f, 64.f, static_cast<float>(std::abs(f.clat))) * (1.f - cv.forest) *
                           sstep(600.f, 300.f, g.elev) *
                           (1.f - std::clamp(g.woods * 1.6f, 0.f, 1.f) * sstep(0.05f, 0.25f, g.woods));
      if (tundra > 0.01f) {
        c = mix(c, scale(mix(Rgb{0.44f, 0.42f, 0.30f}, Rgb{0.36f, 0.40f, 0.26f}, 0.5f + 0.5f * meso),
                         0.9f + 0.15f * micro), tundra * 0.9f);
        const float pond = sstep(0.58f, 0.62f, fbm(X, Y, 700.0, 3, seed + 77u));
        c = mix(c, scale(water_c, 1.1f), pond * tundra);
      }
      // Mountains: bare rock on rugged ground, snow high up.
      const float rugged = sstep(300.f, 1400.f, g.relief) * sstep(800.f, 2200.f, g.elev);
      if (rugged > 0.01f) {
        const Rgb r = scale(mix(rock, c, 0.35f), 0.85f + 0.3f * ridged(X, Y, 700.0, 3, seed + 49u));
        // Humid valleys below the tree line stay green; rock shows above.
        const float humid_low = (1.f - cv.arid) * (1.f - g.alpine);
        c = mix(c, r, rugged * 0.55f * (1.f - 0.85f * humid_low));
      }
      // Humid mountains: green valleys, meadows, then grey rock above.
      const float valley = (1.f - cv.arid) * sstep(400.f, 900.f, g.relief) * (1.f - g.alpine);
      c = mix(c, scale(Rgb{0.34f, 0.42f, 0.20f}, 0.85f + 0.3f * meso), valley * 0.55f);
      // Above the trees: alpine meadow first, then bare rock and scree.
      c = mix(c, scale(mix(Rgb{0.40f, 0.45f, 0.26f}, Rgb{0.50f, 0.49f, 0.36f}, 0.5f + 0.5f * meso),
                       0.9f + 0.2f * micro), g.alpine * (1.f - g.bare) * 0.75f);
      c = mix(c, scale(mix(rock, Rgb{0.62f, 0.60f, 0.56f}, 0.5f + 0.5f * micro), 0.9f + 0.2f * meso),
              g.bare * 0.85f);
      const float polar = sstep(58.f, 64.f, static_cast<float>(std::abs(f.clat)));
      const float snow_line = 4900.f - 85.f * std::max(0.f, static_cast<float>(std::abs(f.clat)) - 20.f);
      const float snowy = std::max(cv.snow * polar, sstep(snow_line, snow_line + 700.f, g.h + 500.f * meso));
      c = mix(c, scale(snow_c, 0.92f + 0.08f * micro), snowy * (1.f - 0.8f * g.woods));

      // Green belts along rivers in dry country.
      const float rd = d_river[k];
      if (wr >= 0) {
        const float belt_w = std::max(rw * 2.6f, 300.f) * (0.7f + 0.9f * (0.5f + 0.5f * meso));
        const float belt = sstep(belt_w, belt_w * 0.25f, rd) * std::max(cv.arid, 0.45f);
        const Rgb rip = scale(riparian, 0.8f + 0.5f * vnoise(X / 35.0, Y / 35.0, seed + 50u));
        c = mix(c, rip, belt * 0.85f);
        // Wet sand and bars at the bank.
        c = mix(c, scale(sand_light, 0.92f), sstep(55.f, 15.f, rd) * sstep(-5.f, 5.f, rd) * 0.5f);
      }
      // Irrigated land in dry country: small walled plots, orchards and
      // green fields along rivers and wherever the world imagery shows
      // green in the desert (Helmand, Nile, Indus, oases).
      if (cv.arid > 0.05f) {
        const float greenish = sstep(-0.07f, -0.01f, g.base.g - g.base.r) * sstep(0.62f, 0.45f, g.base.r);
        float irr = greenish;
        if (wr >= 0) {
          const float reach = std::max(rw * 6.f, 1500.f) * (0.6f + 0.8f * (0.5f + 0.5f * macro));
          irr = std::max(irr, sstep(reach, reach * 0.6f, rd));
        }
        // Towns in dry country sit in their own irrigated gardens.
        for (const Spot& tw : towns) {
          const auto tr = static_cast<float>(town_radius(tw.klass));
          const auto td = static_cast<float>(std::hypot(x - tw.x, y - tw.y)) *
                          (1.f + 0.45f * fbm(X, Y, 2200.0, 3, seed + 96u));
          if (td < tr * 3.f) {
            irr = std::max(irr, sstep(tr * 2.8f, tr * 1.3f, td));
          }
        }
        irr *= sstep(-0.35f, 0.0f, fbm(X, Y, 1800.0, 3, seed + 93u) + 0.3f * irr) * (1.f - g.bare);
        irr *= sstep(0.4f, 0.6f, 1.f - g.water) * sstep(1200.f, 500.f, g.relief);
        if (irr > 0.01f) {
          const auto ib = hash3(static_cast<std::int64_t>(std::floor(X / 1500.0)),
                                static_cast<std::int64_t>(std::floor(Y / 1500.0)), seed + 94u);
          const double ia = (unit(ib) - 0.5) * 0.8;
          const double iu = X * std::cos(ia) + Y * std::sin(ia);
          const double iv = -X * std::sin(ia) + Y * std::cos(ia);
          const double pw = 70.0 + 60.0 * unit(ib >> 7);
          const double ph = 110.0 + 90.0 * unit(ib >> 13);
          const auto pid = hash3(static_cast<std::int64_t>(std::floor(iu / pw)),
                                 static_cast<std::int64_t>(std::floor(iv / ph)), seed + 95u);
          const float pick = unit(pid);
          Rgb plot;
          if (pick < 0.3f) {
            // Orchard: rows of round crowns over bare soil.
            const double ru = iu / 9.0 - std::floor(iu / 9.0);
            const double rv = iv / 9.0 - std::floor(iv / 9.0);
            const float crown = sstep(0.42f, 0.2f, static_cast<float>(std::hypot(ru - 0.5, rv - 0.5)));
            plot = mix(Rgb{0.52f, 0.45f, 0.33f}, Rgb{0.18f, 0.27f, 0.11f}, crown);
          } else if (pick < 0.62f) {
            plot = scale(Rgb{0.36f, 0.48f, 0.17f}, 0.85f + 0.3f * unit(pid >> 9));  // wheat, green
          } else if (pick < 0.8f) {
            plot = scale(Rgb{0.47f, 0.52f, 0.24f}, 0.9f + 0.2f * unit(pid >> 9));  // young crop
          } else {
            plot = scale(Rgb{0.55f, 0.45f, 0.31f}, 0.85f + 0.25f * unit(pid >> 9));  // fallow
          }
          // Mud walls and ditches between plots.
          const double eu = std::min(iu / pw - std::floor(iu / pw), 1.0 - (iu / pw - std::floor(iu / pw))) * pw;
          const double ev = std::min(iv / ph - std::floor(iv / ph), 1.0 - (iv / ph - std::floor(iv / ph))) * ph;
          plot = mix(plot, Rgb{0.60f, 0.52f, 0.40f}, sstep(5.f, 1.5f, static_cast<float>(std::min(eu, ev))) * 0.6f);
          c = mix(c, plot, std::clamp(irr, 0.f, 1.f) * 0.9f);
        }
      }
      // Built-up areas: dense blocks in the core, houses and gardens around.
      // Villages at some country-road crossings (see the rural roads below).
      float village = 0.f;
      {
        const double gx = X / 3000.0;
        const double gy = Y / 3000.0;
        const auto nx = static_cast<std::int64_t>(std::llround(gx));
        const auto ny = static_cast<std::int64_t>(std::llround(gy));
        const std::uint32_t vh = hash3(nx, ny, seed + 80u);
        if (unit(vh) < 0.3f && cv.arid < 0.9f) {
          const double d = std::hypot(gx - nx, gy - ny) * 3000.0;
          const double r = 250.0 + 350.0 * unit(vh * 5u + 1u);
          village = sstep(static_cast<float>(r), static_cast<float>(r * 0.55), static_cast<float>(d + 120.0 * meso));
          // Not on peaks, glaciers or bare rock.
          village *= sstep(1400.f, 700.f, g.relief) * (1.f - snowy) * (1.f - g.bare) *
                     sstep(63.f, 59.f, static_cast<float>(std::abs(f.clat)));
        }
      }
      // Sample the urban outline through a domain warp: Natural Earth
      // outlines are coarse polygons and would read as hard squares.
      float urb_soft = 0.f;
      {
        const double ux0 = x + fbm(X, Y, 2600.0, 3, seed + 86u) * 900.0;
        const double uy0 = y + fbm(X, Y, 2600.0, 3, seed + 87u) * 900.0;
        const int ui = std::clamp(static_cast<int>((ux0 + W * 0.5) / px_m), 0, nc - 1);
        const int uj = std::clamp(static_cast<int>((H * 0.5 - uy0) / px_m), 0, nc - 1);
        const std::size_t uk = static_cast<std::size_t>(uj) * nc + ui;
        // The wide blur ramps over ~1.4 km, so noise on it eats into the
        // outline (and squares lose their corners).
        urb_soft = std::min(urban_soft[uk], sstep(0.15f, 0.55f, urban_core[uk] + 0.3f * fbm(X, Y, 1100.0, 3, seed + 88u)));
      }
      const float urb_raw = std::max(urb_soft, village * 0.8f);
      // Dense districts only in patches of the centre; the rest of a town is
      // low houses among gardens.
      const float core = sstep(0.82f, 0.98f, urban_core[k]) * sstep(-0.05f, 0.3f, fbm(X, Y, 2600.0, 2, seed + 90u));
      // Outer districts break up into parks, woods and fields, so a town
      // reads as a ragged cluster rather than a flat grey shape.
      const float holes = (1.f - 0.7f * core) * sstep(0.1f, 0.36f, fbm(X, Y, 1300.0, 3, seed + 57u));
      const float urb = sstep(0.35f, 0.6f, urb_raw + 0.55f * fbm(X, Y, 2400.0, 4, seed + 55u) - 0.6f * holes);
      if (urb > 0.01f) {
        const std::uint32_t th = hash3(static_cast<std::int64_t>(std::floor(X / 4000.0)),
                                       static_cast<std::int64_t>(std::floor(Y / 4000.0)), seed + 51u);
        const double a = unit(th) * 0.6 - 0.3;
        const double ux = X * std::cos(a) + Y * std::sin(a);
        const double uy = -X * std::sin(a) + Y * std::cos(a);
        const double bw = mix(110.f, 170.f, core);
        const double bh2 = mix(80.f, 120.f, core);
        const double bxf = ux / bw - std::floor(ux / bw);
        const double byf = uy / bh2 - std::floor(uy / bh2);
        const bool street = bxf < 14.0 / bw || byf < 14.0 / bh2;
        const auto blk = hash3(static_cast<std::int64_t>(std::floor(ux / bw)),
                               static_cast<std::int64_t>(std::floor(uy / bh2)), seed + 54u);
        const Rgb asphalt = mix(Rgb{0.40f, 0.39f, 0.37f}, Rgb{0.66f, 0.58f, 0.47f}, cv.arid);
        const Rgb garden = mix(Rgb{0.27f, 0.34f, 0.17f}, Rgb{0.55f, 0.47f, 0.35f}, cv.arid);
        const std::array<Rgb, 4> roofs = {Rgb{0.56f, 0.36f, 0.28f}, Rgb{0.60f, 0.60f, 0.58f},
                                          Rgb{0.45f, 0.40f, 0.36f}, Rgb{0.70f, 0.66f, 0.58f}};
        // Plots of ~25 x 30 m; a house on most of them.
        const auto pid = hash3(static_cast<std::int64_t>(std::floor(ux / 25.0)),
                               static_cast<std::int64_t>(std::floor(uy / 30.0)), seed + 52u);
        const Rgb roof = scale(roofs[pid % roofs.size()], 0.85f + 0.3f * unit(pid >> 8));
        const float built = mix(0.38f, 0.85f, core);
        // Gardens in humid towns are mostly tree crowns.
        const float crowns = vnoise(X / 9.0, Y / 9.0, seed + 56u);
        const Rgb yard = mix(scale(garden, 0.8f + 0.4f * crowns),
                             scale(Rgb{0.17f, 0.24f, 0.12f}, 0.6f + 0.8f * crowns),
                             (1.f - cv.arid) * (1.f - 0.6f * core) * 0.75f);
        Rgb u = unit(pid * 7u + 3u) < built ? roof : yard;
        // Industrial estates: big pale sheds and yards on the outskirts.
        const std::uint32_t ih = hash3(static_cast<std::int64_t>(std::floor(ux / 650.0)),
                                       static_cast<std::int64_t>(std::floor(uy / 650.0)), seed + 58u);
        const bool industry = unit(ih) < 0.16f && core < 0.6f;
        if (industry) {
          const auto sh = hash3(static_cast<std::int64_t>(std::floor(ux / 90.0)),
                                static_cast<std::int64_t>(std::floor(uy / 60.0)), seed + 59u);
          u = unit(sh) < 0.55f ? scale(Rgb{0.68f, 0.68f, 0.66f}, 0.85f + 0.25f * unit(sh >> 8))
                               : scale(Rgb{0.48f, 0.46f, 0.42f}, 0.9f + 0.2f * crowns);
          // Sheds stand a few metres tall: a shadow along the side away
          // from the map light (north-west), on the yard next door.
          const double su = ux / 90.0 - std::floor(ux / 90.0);
          const double sv = uy / 60.0 - std::floor(uy / 60.0);
          const auto west = hash3(static_cast<std::int64_t>(std::floor(ux / 90.0)) - 1,
                                  static_cast<std::int64_t>(std::floor(uy / 60.0)), seed + 59u);
          const auto north = hash3(static_cast<std::int64_t>(std::floor(ux / 90.0)),
                                   static_cast<std::int64_t>(std::floor(uy / 60.0)) + 1, seed + 59u);
          const bool shaded = unit(sh) >= 0.55f && ((su < 0.14 && unit(west) < 0.55f) || (sv > 0.8 && unit(north) < 0.55f));
          if (shaded) {
            u = scale(u, 0.55f);
          }
        } else if (unit(blk) < 0.08f) {
          u = scale(Rgb{0.20f, 0.28f, 0.14f}, 0.7f + 0.6f * crowns);  // park
        } else if (core > 0.5f && unit(blk) > 0.88f) {
          u = scale(roofs[1], 0.9f + 0.2f * unit(blk >> 4));  // big flat roofs
        }
        // Main streets every few blocks, wider and paler than the rest.
        const double mfx = ux / 640.0 - std::round(ux / 640.0);
        const double mfy = uy / 560.0 - std::round(uy / 560.0);
        const bool avenue = std::abs(mfx) * 640.0 < 13.0 || std::abs(mfy) * 560.0 < 13.0;
        // Street trees and garden canopy in humid towns, in clumps that
        // span several plots (houses peek out between them).
        if (!industry) {
          const float canopy = sstep(-0.05f, 0.3f, fbm(X, Y, 160.0, 3, seed + 89u)) * (1.f - cv.arid) *
                               (1.f - 0.65f * core) * 0.85f;
          u = mix(u, scale(Rgb{0.17f, 0.24f, 0.12f}, 0.6f + 0.8f * crowns), canopy);
        }
        if (avenue) {
          u = scale(asphalt, 1.25f);
        } else if (street && !industry) {
          u = asphalt;
        }
        c = mix(c, u, std::clamp(urb, 0.f, 0.97f));
      }
      // Country roads: an irregular grid of dirt roads between field blocks.
      {
        const double fxr = wx / 3000.0 - std::round(wx / 3000.0);
        const double fyr = wy / 3000.0 - std::round(wy / 3000.0);
        const float dx = static_cast<float>(std::abs(fxr) * 3000.0);
        const float dy = static_cast<float>(std::abs(fyr) * 3000.0);
        const bool on_x = unit(hash3(static_cast<std::int64_t>(std::llround(wx / 3000.0)),
                                     static_cast<std::int64_t>(std::floor(wy / 3000.0)), seed + 83u)) < 0.6f;
        const bool on_y = unit(hash3(static_cast<std::int64_t>(std::floor(wx / 3000.0)),
                                     static_cast<std::int64_t>(std::llround(wy / 3000.0)), seed + 84u)) < 0.6f;
        const float half = static_cast<float>(px_m) * 1.3f;
        float road = 0.f;
        if (on_x) road = std::max(road, sstep(half + 2.f, half - 2.f, dx));
        if (on_y) road = std::max(road, sstep(half + 2.f, half - 2.f, dy));
        const float rural = (1.f - sstep(0.4f, 0.6f, g.water)) * (1.f - std::clamp(urb, 0.f, 1.f)) * (1.f - snowy) *
                            (1.f - 0.8f * g.woods) * sstep(1800.f, 900.f, g.relief) *
                            sstep(63.f, 59.f, static_cast<float>(std::abs(f.clat)));
        const Rgb dirt = mix(Rgb{0.66f, 0.60f, 0.48f}, Rgb{0.74f, 0.64f, 0.48f}, cv.arid);
        c = mix(c, dirt, road * rural * 0.85f);
      }
      // Railways: pale ballast bed, dark track down the middle.
      if (w_rail[k] >= 0 && d_rail[k] < 50.f) {
        const float dr2 = d_rail[k];
        const float aa = static_cast<float>(px_m) * 0.6f;
        const float bed = sstep(aa, -aa, dr2);
        const float track = sstep(aa - 10.f, -aa - 10.f, dr2);
        c = mix(c, scale(c, 0.8f), sstep(aa * 2.f + 16.f, 0.f, dr2) * (1.f - bed) * 0.5f);
        c = mix(c, Rgb{0.50f, 0.47f, 0.43f}, bed);
        c = mix(c, Rgb{0.21f, 0.20f, 0.19f}, track * 0.9f);
      }
      // Roads.
      const float dr = d_road[k];
      if (w_road[k] >= 0 && dr < 60.f) {
        const auto& road = roads[static_cast<std::size_t>(w_road[k])];
        const float aa = static_cast<float>(px_m) * 0.6f;
        const float core = sstep(aa, -aa, dr);
        const float edge = sstep(aa * 2.f + 20.f, 0.f, dr) * (1.f - core);
        const Rgb pave = road.klass == 0 ? Rgb{0.27f, 0.26f, 0.25f}
                                          : road.klass == 1 ? Rgb{0.36f, 0.34f, 0.31f}
                                                            : Rgb{0.70f, 0.60f, 0.46f};
        c = mix(c, scale(c, 0.8f), edge * 0.6f);
        c = mix(c, pave, core);
      }
      // Lakes, rivers, sea.
      float wet = static_cast<float>(m_lake[k]);
      if (wr >= 0) {
        wet = std::max(wet, sstep(static_cast<float>(px_m) * 0.7f, -static_cast<float>(px_m) * 0.7f, rd));
      }
      if (wet > 0.f) {
        const float depth = std::clamp(-rd / std::max(rw * 0.5f, 1.f), 0.f, 1.f);
        const Rgb wc = scale(water_c, 1.08f - 0.25f * depth + 0.05f * micro);
        c = mix(c, wc, wet);
      }
      // Beach strip, then the sea.
      const float beach = sstep(0.28f, 0.4f, g.water) * sstep(0.6f, 0.45f, g.water);
      c = mix(c, scale(sand_light, 1.05f + 0.05f * micro), beach * 0.8f);
      const float sea = sstep(0.4f, 0.6f, g.water) * (1.f - static_cast<float>(m_lake[k]));
      if (sea > 0.f) {
        c = mix(c, scale(ocean_c, 1.f + 0.06f * meso), sea);
      }
      std::uint8_t* o = t.color.bytes.data() + k * 4;
      o[0] = static_cast<std::uint8_t>(std::clamp(c.r, 0.f, 1.f) * 255.f + 0.5f);
      o[1] = static_cast<std::uint8_t>(std::clamp(c.g, 0.f, 1.f) * 255.f + 0.5f);
      o[2] = static_cast<std::uint8_t>(std::clamp(c.b, 0.f, 1.f) * 255.f + 0.5f);
      o[3] = 255;
    }
  });
  // Airports: runway, taxiway and apron, drawn over everything else.
  for (const Spot& ap : airports) {
    const double ang = unit(ap.h) * k_pi;
    const double len = ap.klass == 0 ? 3200.0 : ap.klass == 3 ? 2900.0 : ap.klass == 1 ? 2500.0 : 1700.0;
    const double ca = std::cos(ang);
    const double sa = std::sin(ang);
    const int i0 = std::max(0, static_cast<int>((ap.x - len + W * 0.5) / px_m));
    const int i1 = std::min(nc - 1, static_cast<int>((ap.x + len + W * 0.5) / px_m));
    const int j0 = std::max(0, static_cast<int>((H * 0.5 - ap.y - len) / px_m));
    const int j1 = std::min(nc - 1, static_cast<int>((H * 0.5 - ap.y + len) / px_m));
    for (int j = j0; j <= j1; ++j) {
      for (int i = i0; i <= i1; ++i) {
        const double x = -W * 0.5 + (i + 0.5) * px_m - ap.x;
        const double y = H * 0.5 - (j + 0.5) * px_m - ap.y;
        const double u = x * ca + y * sa;   // along the runway
        const double v = -x * sa + y * ca;  // across
        std::uint8_t* o = t.color.bytes.data() + (static_cast<std::size_t>(j) * nc + i) * 4;
        auto paint = [&](Rgb c, float a) {
          o[0] = static_cast<std::uint8_t>(mix(o[0] / 255.f, c.r, a) * 255.f);
          o[1] = static_cast<std::uint8_t>(mix(o[1] / 255.f, c.g, a) * 255.f);
          o[2] = static_cast<std::uint8_t>(mix(o[2] / 255.f, c.b, a) * 255.f);
        };
        const double half = len * 0.5;
        // Cleared strip, runway, centre line, taxiway, apron.
        if (std::abs(u) < half + 120 && std::abs(v) < 110) paint({0.62f, 0.55f, 0.45f}, 0.35f);
        if (std::abs(u) < half && std::abs(v) < 24) {
          const bool mark = std::abs(v) < 1.6 && std::fmod(std::abs(u), 60.0) < 30.0;
          const bool ends = std::abs(u) > half - 60 && std::fmod(std::abs(v), 6.0) < 3.0;
          paint(mark || ends ? Rgb{0.86f, 0.86f, 0.84f} : Rgb{0.27f, 0.27f, 0.28f}, 1.f);
        }
        if (std::abs(u) < half * 0.8 && std::abs(v - 190) < 9) paint({0.34f, 0.34f, 0.34f}, 1.f);
        if (std::abs(u - half * 0.15) < 420 && v > 200 && v < 380) paint({0.55f, 0.55f, 0.53f}, 1.f);
        if (std::abs(u - half * 0.15) < 380 && v > 390 && v < 470) {
          const bool bld = std::fmod(u + 1000.0, 90.0) < 70.0;
          paint(bld ? Rgb{0.70f, 0.70f, 0.68f} : Rgb{0.40f, 0.38f, 0.35f}, 1.f);
        }
      }
    }
  }
  build_mips(t.color, 4);

  t.sectors = make_sectors(t, 5, 4);
  describe_sectors(t, terrain, features);
  return t;
}

void describe_sectors(Theater& theater, const TerrainSet& terrain,
                      const FeatureSet* features) {
  std::vector<std::uint32_t> ids;
  if (features && features->loaded()) {
    features->query(theater.west, theater.south, theater.east, theater.north, ids);
  }
  WorldColor world;
  world.load(terrain.world_color(), theater.west - 0.1, theater.south - 0.1,
             theater.east + 0.1, theater.north + 0.1);
  std::map<std::string, int> used;
  int max_col = 0;
  int max_row = 0;
  for (const Sector& s : theater.sectors) {
    if (s.name.size() > 2) {
      max_col = std::max(max_col, s.name[0] - 'A');
      max_row = std::max(max_row, s.name[2] - '1');
    }
  }
  for (Sector& s : theater.sectors) {
    if (s.ring.size() < 3) {
      continue;
    }
    Feature poly;
    for (const LatLon& p : s.ring) {
      poly.lat.push_back(p.lat);
      poly.lon.push_back(p.lon);
    }
    auto inside = [&](double lat, double lon) { return point_in_ring(poly, lat, lon); };
    bool airport = false;
    bool military = false;
    int best_rank = 99;
    std::string town;
    bool urban = false;
    int road_pts = 0;
    int rail_pts = 0;
    int river_pts = 0;
    bool crossing = false;
    bool junction = false;
    std::vector<std::array<double, 4>> rd;
    std::vector<std::array<double, 4>> rv;
    for (std::uint32_t id : ids) {
      const Feature& f = features->at(id);
      switch (f.kind) {
        case FeatureKind::Airport:
          if (inside(f.lat[0], f.lon[0])) {
            airport = true;
            military = military || f.klass == 3;
          }
          break;
        case FeatureKind::Town:
          if (inside(f.lat[0], f.lon[0]) && f.klass < best_rank) {
            best_rank = f.klass;
            town = f.name;
          }
          break;
        case FeatureKind::Urban:
          if (inside(s.label.lat, s.label.lon) && point_in_ring(f, s.label.lat, s.label.lon)) {
            urban = true;
          }
          break;
        case FeatureKind::Railway:
          for (std::size_t k = 0; k < f.lon.size(); ++k) {
            rail_pts += inside(f.lat[k], f.lon[k]) ? 1 : 0;
          }
          break;
        case FeatureKind::Road:
        case FeatureKind::River:
          for (std::size_t k = 0; k + 1 < f.lon.size(); ++k) {
            const bool in = inside(f.lat[k], f.lon[k]) || inside(f.lat[k + 1], f.lon[k + 1]);
            if (!in) {
              continue;
            }
            auto& list = f.kind == FeatureKind::Road ? rd : rv;
            list.push_back({f.lon[k], f.lat[k], f.lon[k + 1], f.lat[k + 1]});
            (f.kind == FeatureKind::Road ? road_pts : river_pts) += 1;
          }
          break;
        default:
          break;
      }
    }
    for (const auto& a : rd) {
      for (const auto& b : rv) {
        crossing = crossing || segments_cross(a[0], a[1], a[2], a[3], b[0], b[1], b[2], b[3]);
      }
    }
    for (std::size_t i = 0; i < rd.size() && !junction; ++i) {
      for (std::size_t j = i + 2; j < rd.size(); ++j) {
        const auto& a = rd[i];
        const auto& b = rd[j];
        if (segments_cross(a[0], a[1], a[2], a[3], b[0], b[1], b[2], b[3])) {
          junction = true;
          break;
        }
      }
    }
    // Terrain at the label and nearby.
    float water = 0;
    float elev_lo = 1e9f;
    float elev_hi = -1e9f;
    Cover cover;
    const int ns = 5;
    for (int j = 0; j < ns; ++j) {
      for (int i = 0; i < ns; ++i) {
        const double lat = s.label.lat + (j - 2) * 0.012;
        const double lon = s.label.lon + (i - 2) * 0.012;
        water += sea_or_water(terrain, lat, lon);
        const float e = terrain.height_m(lat, lon);
        elev_lo = std::min(elev_lo, e);
        elev_hi = std::max(elev_hi, e);
        if (!world.rgb.empty()) {
          const Cover c = classify(world.at(lat, lon), e, static_cast<float>(std::abs(lat)));
          cover.arid += c.arid;
          cover.veg += c.veg;
          cover.forest += c.forest;
          cover.snow += c.snow;
        }
      }
    }
    const float nsamp = ns * ns;
    water /= nsamp;
    cover.arid /= nsamp;
    cover.veg /= nsamp;
    cover.forest /= nsamp;
    cover.snow /= nsamp;
    if (s.fitted) {
      // Fitted to real coastlines: trust them over the world water mask.
      water = s.sea ? 1.f : std::min(water, 0.3f);
    }
    const float elev = terrain.height_m(s.label.lat, s.label.lon);
    {
      // Humid mid-latitude mountains (as in the imagery): pale world
      // texels there are rock and snow, not desert.
      float lo = 1e9f;
      float hi = -1e9f;
      for (int j = -2; j <= 2; ++j) {
        for (int i = -2; i <= 2; ++i) {
          const float e = terrain.world_height_m(s.label.lat + j * 0.05, s.label.lon + i * 0.05);
          lo = std::min(lo, e);
          hi = std::max(hi, e);
        }
      }
      const float wet = sstep(300.f, 800.f, hi - std::max(lo, 0.f)) *
                        sstep(40.f, 45.f, static_cast<float>(std::abs(s.label.lat)));
      cover.snow = std::max(cover.snow, cover.arid * wet * sstep(1800.f, 2600.f, elev));
      cover.veg = std::max(cover.veg, cover.arid * wet);
      cover.arid *= 1.f - wet;
      elev_lo = std::min(elev_lo, lo);
      elev_hi = std::max(elev_hi, hi);
    }

    // Direction from the sector's place in the grid, as an operations map
    // would name it ("Southern Farmland", "West High Ground").
    const int col = s.name.empty() ? 0 : s.name[0] - 'A';
    const int row = s.name.size() > 2 ? s.name[2] - '1' : 0;
    std::string dir = "Central";
    if (row == 0) dir = "Northern";
    else if (row >= max_row) dir = "Southern";
    else if (col == 0) dir = "West";
    else if (col >= max_col) dir = "East";

    // Candidates, most telling first; each can be used a limited number of
    // times per theater so neighbouring sectors read differently.
    std::vector<std::pair<std::string, int>> cand;
    if (water > 0.6f) {
      // Open water: never name it after land cover.
      cand.push_back({"Coastal Waters", 1});
      cand.push_back({dir + " Waters", 1});
      cand.push_back({"Approaches", 1});
      cand.push_back({"Open Sea", 99});  // always wins over land names below
    }
    if (airport) cand.push_back({military ? "Airbase" : "Airport", 1});
    if (!town.empty()) cand.push_back({town, 1});
    if (urban || !town.empty()) {
      cand.push_back({"Urban Center", 1});
      cand.push_back({"Industrial Outskirts", 1});
      cand.push_back({dir + " Outskirts", 1});
    }
    if (crossing) {
      cand.push_back({"River Crossing", 1});
      cand.push_back({"Central Crossings", 1});
    }
    if (river_pts > 0 && road_pts > 0) cand.push_back({dir + " Bridgehead", 1});
    if (junction) cand.push_back({"Highway Junction", 1});
    if (rail_pts > 0) {
      cand.push_back({"Rail Yard / Depot", 1});
      cand.push_back({"Rail Line", 1});
    }
    if (river_pts > 0) {
      cand.push_back({"River Bend", 1});
      cand.push_back({water > 0.2f ? "Shoreline" : "Riverbank", 2});
    }
    if (road_pts > 0) cand.push_back({"Highway", 1});
    const bool high = elev_hi - elev_lo > 350.f || elev > 2500.f;
    if (cover.snow > 0.5f || elev > 4200.f) cand.push_back({"Snowfields", 2});
    if (high) {
      cand.push_back({dir + " High Ground", 1});
      cand.push_back({"Ridge Line", 1});
      cand.push_back({"Highlands", 2});
    }
    if (cover.forest > 0.4f) {
      cand.push_back({elev_hi - elev_lo > 150.f ? "Forest Ridge" : dir + " Woods", 1});
      cand.push_back({"Forest", 2});
    }
    if (cover.veg > 0.4f) {
      cand.push_back({dir + " Farmland", 1});
      cand.push_back({"Grassland", 1});
      cand.push_back({"Farmland", 2});
    }
    if (cover.arid > 0.4f) {
      cand.push_back({dir + " Dunes", 1});
      cand.push_back({"Open Desert", 2});
      cand.push_back({"Dune Field", 2});
    }
    if (water > 0.2f) cand.push_back({"Shoreline", 2});
    // Boreal and polar lowlands (the imagery draws taiga and tundra there).
    const float alat = static_cast<float>(std::abs(s.label.lat));
    if (alat > 58.f && !high) {
      cand.push_back({dir + " Taiga", 1});
      cand.push_back({"Taiga Belt", 1});
      if (alat > 63.f) {
        cand.push_back({"Lake Country", 1});
        cand.push_back({dir + " Tundra", 1});
        cand.push_back({"Permafrost Flats", 1});
        cand.push_back({"Tundra", 2});
      }
    }
    cand.push_back({dir + " Plain", 1});
    cand.push_back({"Open Ground", 3});
    std::string sub = cand.back().first;
    for (const auto& [name, limit] : cand) {
      if (used[name] < limit) {
        sub = name;
        break;
      }
    }
    ++used[sub];
    s.subtitle = sub;
  }
}

namespace {

// Nearest-seed offsets by vector propagation (8SSEDT-style, two passes).
// `seed[i]` marks seed pixels; on return off[i] is the offset to the nearest
// seed found (or a large value when there is none).
void nearest_seed(const std::vector<std::uint8_t>& seed, int n, std::vector<std::int32_t>& ox,
                  std::vector<std::int32_t>& oy) {
  const std::int32_t far = 1 << 14;
  ox.assign(seed.size(), far);
  oy.assign(seed.size(), far);
  for (std::size_t i = 0; i < seed.size(); ++i) {
    if (seed[i] != 0) {
      ox[i] = 0;
      oy[i] = 0;
    }
  }
  auto d2 = [](std::int64_t x, std::int64_t y) { return x * x + y * y; };
  auto relax = [&](int i, int j, int di, int dj) {
    const int ii = i + di;
    const int jj = j + dj;
    if (ii < 0 || jj < 0 || ii >= n || jj >= n) {
      return;
    }
    const std::size_t a = static_cast<std::size_t>(j) * n + i;
    const std::size_t b = static_cast<std::size_t>(jj) * n + ii;
    if (ox[b] >= far) {
      return;
    }
    const std::int32_t cx = ox[b] + di;
    const std::int32_t cy = oy[b] + dj;
    if (ox[a] >= far || d2(cx, cy) < d2(ox[a], oy[a])) {
      ox[a] = cx;
      oy[a] = cy;
    }
  };
  for (int j = 0; j < n; ++j) {
    for (int i = 0; i < n; ++i) {
      relax(i, j, -1, 0);
      relax(i, j, 0, -1);
      relax(i, j, -1, -1);
      relax(i, j, 1, -1);
    }
    for (int i = n - 1; i >= 0; --i) {
      relax(i, j, 1, 0);
    }
  }
  for (int j = n - 1; j >= 0; --j) {
    for (int i = n - 1; i >= 0; --i) {
      relax(i, j, 1, 0);
      relax(i, j, 0, 1);
      relax(i, j, 1, 1);
      relax(i, j, -1, 1);
    }
    for (int i = 0; i < n; ++i) {
      relax(i, j, -1, 0);
    }
  }
}

}  // namespace

LandPatch make_land_patch(const TerrainSet& terrain, const AdminSet& admin, double west,
                          double south, double east, double north, int size) {
  LandPatch out;
  out.west = west;
  out.south = south;
  out.east = east;
  out.north = north;
  out.size = size;
  const int n = size;
  if (n <= 0 || east <= west || north <= south) {
    return out;
  }
  const double sx = n / (east - west);
  const double sy = n / (north - south);

  // Land mask: each area filled even-odd from its own rings (so lakes cut
  // out of a province stay water), then OR-ed together. Crossings are
  // gathered per row from each edge, so huge outlines stay cheap.
  std::vector<std::uint8_t> land(static_cast<std::size_t>(n) * n, 0);
  std::vector<std::uint32_t> ids;
  admin.query(west, south, east, north, ids);
  std::vector<std::vector<float>> rows(static_cast<std::size_t>(n));
  std::vector<int> touched;
  // Outline edges for the state lines, thinned to about one pixel.
  const double thin = (north - south) / n;
  for (std::uint32_t id : ids) {
    for (const auto& ring : admin.at(id).rings) {
      const LatLon* last = nullptr;
      for (std::size_t a = 0; a <= ring.size(); ++a) {
        const LatLon& p = ring[a % ring.size()];
        if (last && a < ring.size() && std::abs(p.lat - last->lat) < thin &&
            std::abs(p.lon - last->lon) < thin) {
          continue;
        }
        if (last) {
          const bool in = (p.lat > south && p.lat < north && p.lon > west && p.lon < east) ||
                          (last->lat > south && last->lat < north && last->lon > west &&
                           last->lon < east);
          // An islet thinned to one point leaves nothing to draw.
          const bool line = p.lat != last->lat || p.lon != last->lon;
          if (in && line) {
            out.edges.push_back({*last, p});
          }
        }
        last = &p;
      }
    }
    touched.clear();
    for (const auto& ring : admin.at(id).rings) {
      const std::size_t m = ring.size();
      for (std::size_t a = 0; a < m; ++a) {
        const LatLon& p = ring[a];
        const LatLon& q = ring[(a + 1) % m];
        // Row centres y_j = j + 0.5 (from the north edge).
        const double ya = (north - p.lat) * sy - 0.5;
        const double yb = (north - q.lat) * sy - 0.5;
        if (ya == yb) {
          continue;
        }
        const double lo = std::min(ya, yb);
        const double hi = std::max(ya, yb);
        const int j0 = std::max(0, static_cast<int>(std::ceil(lo)));
        const int j1 = std::min(n - 1, static_cast<int>(std::ceil(hi)) - 1);
        if (j0 > j1) {
          continue;
        }
        const double xa = (p.lon - west) * sx - 0.5;
        const double xb = (q.lon - west) * sx - 0.5;
        for (int j = j0; j <= j1; ++j) {
          const double t = (j - ya) / (yb - ya);
          auto& r = rows[static_cast<std::size_t>(j)];
          if (r.empty()) {
            touched.push_back(j);
          }
          r.push_back(static_cast<float>(xa + (xb - xa) * t));
        }
      }
    }
    for (int j : touched) {
      auto& r = rows[static_cast<std::size_t>(j)];
      std::sort(r.begin(), r.end());
      for (std::size_t k = 0; k + 1 < r.size(); k += 2) {
        const int i0 = std::max(0, static_cast<int>(std::ceil(r[k])));
        const int i1 = std::min(n - 1, static_cast<int>(std::floor(r[k + 1])));
        for (int i = i0; i <= i1; ++i) {
          land[static_cast<std::size_t>(j) * n + i] = 1;
        }
      }
      r.clear();
    }
  }

  // Signed distance to the coast, in pixels.
  std::vector<std::int32_t> ox;
  std::vector<std::int32_t> oy;
  std::vector<std::uint8_t> sea(land.size());
  for (std::size_t i = 0; i < land.size(); ++i) {
    sea[i] = land[i] != 0 ? 0 : 1;
  }
  std::vector<float> sd(land.size(), 0.f);
  nearest_seed(sea, n, ox, oy);  // land pixels: distance to the sea
  for (std::size_t i = 0; i < land.size(); ++i) {
    if (land[i] != 0) {
      sd[i] = ox[i] >= (1 << 14) ? 64.f
                                 : static_cast<float>(std::sqrt(static_cast<double>(ox[i]) * ox[i] +
                                                                static_cast<double>(oy[i]) * oy[i])) -
                                       0.5f;
    }
  }
  nearest_seed(land, n, ox, oy);  // sea pixels: distance to land
  for (std::size_t i = 0; i < land.size(); ++i) {
    if (land[i] == 0) {
      sd[i] = ox[i] >= (1 << 14) ? -64.f
                                 : -(static_cast<float>(std::sqrt(static_cast<double>(ox[i]) * ox[i] +
                                                                  static_cast<double>(oy[i]) * oy[i])) -
                                     0.5f);
    }
  }

  // Land colour from the world imagery, borrowed from the nearest land
  // texel where the imagery shows water (coarse grid, then upsampled).
  WorldColor world;
  const bool have_color = world.load(terrain.world_color(), west, south, east, north);
  const int nc = std::max(16, n / 8);
  std::vector<std::uint8_t> valid(static_cast<std::size_t>(nc) * nc, 0);
  std::vector<Rgb> col(static_cast<std::size_t>(nc) * nc, Rgb{0.36f, 0.38f, 0.28f});
  if (have_color) {
    for (int j = 0; j < nc; ++j) {
      const double lat = north - (j + 0.5) / nc * (north - south);
      for (int i = 0; i < nc; ++i) {
        const double lon = west + (i + 0.5) / nc * (east - west);
        const std::size_t k = static_cast<std::size_t>(j) * nc + i;
        if (terrain.water(lat, lon) < 0.35f) {
          valid[k] = 1;
          col[k] = world.at(lat, lon);
        }
      }
    }
    nearest_seed(valid, nc, ox, oy);
    std::vector<Rgb> filled = col;
    for (int j = 0; j < nc; ++j) {
      for (int i = 0; i < nc; ++i) {
        const std::size_t k = static_cast<std::size_t>(j) * nc + i;
        if (valid[k] == 0 && ox[k] < (1 << 14)) {
          const int si = std::clamp(i + ox[k], 0, nc - 1);
          const int sj = std::clamp(j + oy[k], 0, nc - 1);
          filled[k] = col[static_cast<std::size_t>(sj) * nc + si];
        }
      }
    }
    col.swap(filled);
  }

  out.rgba.resize(static_cast<std::size_t>(n) * n * 4);
  for (int j = 0; j < n; ++j) {
    const double cy = std::clamp((j + 0.5) / n * nc - 0.5, 0.0, nc - 1.0);
    const int cj = std::min(nc - 2, static_cast<int>(cy));
    const auto fy = static_cast<float>(cy - cj);
    for (int i = 0; i < n; ++i) {
      const std::size_t k = static_cast<std::size_t>(j) * n + i;
      std::uint8_t* px = out.rgba.data() + k * 4;
      px[0] = static_cast<std::uint8_t>(std::clamp(128.f + sd[k] * 8.f, 0.f, 255.f));
      const double cx = std::clamp((i + 0.5) / n * nc - 0.5, 0.0, nc - 1.0);
      const int ci = std::min(nc - 2, static_cast<int>(cx));
      const auto fx = static_cast<float>(cx - ci);
      auto c = [&](int a, int b) { return col[static_cast<std::size_t>(b) * nc + a]; };
      const Rgb v = mix(mix(c(ci, cj), c(ci + 1, cj), fx), mix(c(ci, cj + 1), c(ci + 1, cj + 1), fx), fy);
      px[1] = static_cast<std::uint8_t>(std::clamp(v.r * 255.f, 0.f, 255.f));
      px[2] = static_cast<std::uint8_t>(std::clamp(v.g * 255.f, 0.f, 255.f));
      px[3] = static_cast<std::uint8_t>(std::clamp(v.b * 255.f, 0.f, 255.f));
    }
  }
  return out;
}

}  // namespace gsg::terrain
