#include "gsg/terrain/terrain.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <sstream>

namespace gsg::terrain {
namespace {

constexpr double k_pi = 3.14159265358979323846;

std::vector<std::string> split(const std::string& s, char sep) {
  std::vector<std::string> out;
  std::string cur;
  for (char c : s) {
    if (c == sep) {
      out.push_back(cur);
      cur.clear();
    } else {
      cur.push_back(c);
    }
  }
  out.push_back(cur);
  return out;
}

float sample_u8(const std::vector<std::uint8_t>& img, int w, int h, double lat,
                double lon) noexcept {
  if (img.empty()) {
    return 0.f;
  }
  // Texel centres: u = (lon + 180) / 360 * w - 0.5, wrap in x, clamp in y.
  double x = (lon + 180.0) / 360.0 * w - 0.5;
  double y = (90.0 - lat) / 180.0 * h - 0.5;
  y = std::clamp(y, 0.0, static_cast<double>(h - 1));
  const double fx0 = std::floor(x);
  const double fy0 = std::floor(y);
  const double fx = x - fx0;
  const double fy = y - fy0;
  auto wrap = [w](long v) { return static_cast<int>(((v % w) + w) % w); };
  const int x0 = wrap(static_cast<long>(fx0));
  const int x1 = wrap(static_cast<long>(fx0) + 1);
  const int y0 = static_cast<int>(fy0);
  const int y1 = std::min(h - 1, y0 + 1);
  auto at = [&](int xx, int yy) {
    return static_cast<double>(img[static_cast<std::size_t>(yy) * w + xx]);
  };
  const double a = at(x0, y0) * (1 - fx) + at(x1, y0) * fx;
  const double b = at(x0, y1) * (1 - fx) + at(x1, y1) * fx;
  return static_cast<float>(a * (1 - fy) + b * fy);
}

/// Small deterministic PRNG (splitmix64) so sectors never change between runs.
struct Rng {
  std::uint64_t s;
  double next() noexcept {
    std::uint64_t z = (s += 0x9e3779b97f4a7c15ull);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
    z ^= z >> 31;
    return static_cast<double>(z >> 11) * (1.0 / 9007199254740992.0);
  }
};

struct P2 {
  double x = 0.0;
  double y = 0.0;
};

/// Keep the part of convex polygon `poly` where dot(p - m, n) <= 0.
std::vector<P2> clip_half_plane(const std::vector<P2>& poly, P2 m, P2 n) {
  std::vector<P2> out;
  const std::size_t count = poly.size();
  for (std::size_t i = 0; i < count; ++i) {
    const P2 a = poly[i];
    const P2 b = poly[(i + 1) % count];
    const double da = (a.x - m.x) * n.x + (a.y - m.y) * n.y;
    const double db = (b.x - m.x) * n.x + (b.y - m.y) * n.y;
    if (da <= 0) {
      out.push_back(a);
    }
    if ((da < 0 && db > 0) || (da > 0 && db < 0)) {
      const double t = da / (da - db);
      out.push_back({a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t});
    }
  }
  return out;
}

}  // namespace

float decode_elevation(float code) noexcept {
  if (code >= 127.5f) {
    const float t = std::max(0.f, (code - 128.f) / 127.f);
    return 8850.f * t * t;
  }
  const float t = std::max(0.f, (127.f - code) / 127.f);
  return -11000.f * t * t;
}

float Theater::height_m(double lat, double lon) const noexcept {
  if (height.empty() || height.format != TexFormat::R16) {
    return 0.f;
  }
  const MipLevel& m = height.mips[0];
  const double x = std::clamp((lon - west) / (east - west) * m.width - 0.5, 0.0,
                              static_cast<double>(m.width - 1));
  const double y = std::clamp((north - lat) / (north - south) * m.height - 0.5,
                              0.0, static_cast<double>(m.height - 1));
  const int x0 = static_cast<int>(x);
  const int y0 = static_cast<int>(y);
  const int x1 = std::min(m.width - 1, x0 + 1);
  const int y1 = std::min(m.height - 1, y0 + 1);
  const double fx = x - x0;
  const double fy = y - y0;
  const std::uint8_t* d = height.level_data(0);
  auto at = [&](int xx, int yy) {
    const std::uint8_t* p = d + (static_cast<std::size_t>(yy) * m.width + xx) * 2;
    return static_cast<double>(p[0] | (p[1] << 8)) - 32768.0;
  };
  const double a = at(x0, y0) * (1 - fx) + at(x1, y0) * fx;
  const double b = at(x0, y1) * (1 - fx) + at(x1, y1) * fx;
  return static_cast<float>(a * (1 - fy) + b * fy);
}

bool TerrainSet::load(const std::string& root, std::string& error) {
  error.clear();
  if (!load_dds(root + "/world/color.dds", world_color_, error)) {
    return false;
  }
  if (!load_dds(root + "/world/terrain.dds", world_terrain_, error)) {
    world_color_ = {};
    return false;
  }
  if (!decode_bc_channel(world_terrain_, 0, elev_code_) ||
      !decode_bc_channel(world_terrain_, 1, water_)) {
    error = "world terrain.dds must be BC5";
    world_color_ = {};
    world_terrain_ = {};
    return false;
  }
  elev_w_ = world_terrain_.width;
  elev_h_ = world_terrain_.height;

  std::ifstream index(root + "/theaters/theaters.txt");
  std::string line;
  while (std::getline(index, line)) {
    if (line.empty() || line[0] == '#') {
      continue;
    }
    const auto f = split(line, '|');
    if (f.size() < 8) {
      continue;
    }
    Theater t;
    t.id = f[0];
    t.name = f[1];
    try {
      t.center = {std::stod(f[2]), std::stod(f[3])};
      t.west = std::stod(f[4]);
      t.south = std::stod(f[5]);
      t.east = std::stod(f[6]);
      t.north = std::stod(f[7]);
    } catch (...) {
      error += "bad theater line: " + line + "\n";
      continue;
    }
    std::string err;
    const std::string dir = root + "/theaters/" + t.id;
    if (!load_dds(dir + "/color.dds", t.color, err) ||
        !load_dds(dir + "/height.dds", t.height, err)) {
      error += err + "\n";
      continue;
    }
    t.sectors = make_sectors(t, 5, 4);
    theaters_.push_back(std::move(t));
  }
  return true;
}

float TerrainSet::height_m(double lat, double lon) const noexcept {
  if (const Theater* t = theater_at(lat, lon)) {
    return t->height_m(lat, lon);
  }
  return decode_elevation(sample_u8(elev_code_, elev_w_, elev_h_, lat, lon));
}

float TerrainSet::world_height_m(double lat, double lon) const noexcept {
  return decode_elevation(sample_u8(elev_code_, elev_w_, elev_h_, lat, lon));
}

float TerrainSet::water(double lat, double lon) const noexcept {
  return sample_u8(water_, elev_w_, elev_h_, lat, lon) / 255.f;
}

float TerrainSet::displacement_units(double lat, double lon,
                                     float exaggeration) const noexcept {
  const float h = std::max(0.f, height_m(lat, lon));
  return static_cast<float>(h * exaggeration / k_earth_radius_m);
}

const Theater* TerrainSet::theater_at(double lat, double lon) const noexcept {
  for (const Theater& t : theaters_) {
    if (t.contains(lat, lon)) {
      return &t;
    }
  }
  return nullptr;
}

const Theater* TerrainSet::nearest_theater(double lat, double lon,
                                           double max_deg) const noexcept {
  const Theater* best = nullptr;
  double best_d = max_deg;
  const double la = lat * k_pi / 180.0;
  for (const Theater& t : theaters_) {
    const double lb = t.center.lat * k_pi / 180.0;
    const double dl = (t.center.lon - lon) * k_pi / 180.0;
    const double c = std::sin(la) * std::sin(lb) + std::cos(la) * std::cos(lb) * std::cos(dl);
    const double d = std::acos(std::clamp(c, -1.0, 1.0)) * 180.0 / k_pi;
    if (d <= best_d) {
      best_d = d;
      best = &t;
    }
  }
  return best;
}

std::vector<Sector> make_sectors(const Theater& t, int cols, int rows) {
  std::vector<Sector> out;
  if (cols <= 0 || rows <= 0) {
    return out;
  }
  // Local metric frame: x = east (lon scaled by cos lat), y = north.
  const double k = std::cos(t.center.lat * k_pi / 180.0);
  // Sectors cover the central two thirds of the pack, so the imagery runs on
  // past the outer sector edges like the operational-map plate.
  const double cx = t.center.lon * k;
  const double cy = t.center.lat;
  const double hw = (t.east - t.west) * k * (1.0 / 3.0);
  const double hh = (t.north - t.south) * (1.0 / 3.0);
  const std::vector<P2> frame = {
      {cx - hw, cy - hh}, {cx + hw, cy - hh}, {cx + hw, cy + hh}, {cx - hw, cy + hh}};

  std::uint64_t seed = 1469598103934665603ull;
  for (char c : t.id) {
    seed = (seed ^ static_cast<unsigned char>(c)) * 1099511628211ull;
  }
  Rng rng{seed};
  const double cw = 2 * hw / cols;
  const double ch = 2 * hh / rows;
  std::vector<P2> sites;
  for (int r = 0; r < rows; ++r) {
    for (int c = 0; c < cols; ++c) {
      // Offset alternate rows half a cell so cells read as irregular plates.
      const double shift = (r % 2 == 0 ? -0.18 : 0.18) * cw;
      const double jx = (rng.next() - 0.5) * 0.42 * cw;
      const double jy = (rng.next() - 0.5) * 0.42 * ch;
      sites.push_back({cx - hw + (c + 0.5) * cw + shift + jx,
                       cy + hh - (r + 0.5) * ch + jy});
    }
  }
  for (int r = 0; r < rows; ++r) {
    for (int c = 0; c < cols; ++c) {
      const std::size_t i = static_cast<std::size_t>(r * cols + c);
      std::vector<P2> poly = frame;
      for (std::size_t j = 0; j < sites.size() && !poly.empty(); ++j) {
        if (j == i) {
          continue;
        }
        const P2 m{(sites[i].x + sites[j].x) * 0.5, (sites[i].y + sites[j].y) * 0.5};
        const P2 n{sites[j].x - sites[i].x, sites[j].y - sites[i].y};
        poly = clip_half_plane(poly, m, n);
      }
      if (poly.size() < 3) {
        continue;
      }
      Sector s;
      s.name = std::string(1, static_cast<char>('A' + c)) + "-" + std::to_string(r + 1);
      double ax = 0;
      double ay = 0;
      for (const P2& p : poly) {
        s.ring.push_back({p.y, p.x / k});
        ax += p.x;
        ay += p.y;
      }
      s.label = {ay / poly.size(), ax / poly.size() / k};
      out.push_back(std::move(s));
    }
  }
  return out;
}

int sector_at(const std::vector<Sector>& sectors, double lat,
              double lon) noexcept {
  for (std::size_t i = 0; i < sectors.size(); ++i) {
    const auto& ring = sectors[i].ring;
    bool inside = true;
    for (std::size_t a = 0; a < ring.size() && inside; ++a) {
      const LatLon& p = ring[a];
      const LatLon& q = ring[(a + 1) % ring.size()];
      const double cr = (q.lon - p.lon) * (lat - p.lat) - (q.lat - p.lat) * (lon - p.lon);
      inside = cr >= -1e-12;
    }
    if (inside) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

}  // namespace gsg::terrain
