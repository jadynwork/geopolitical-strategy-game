#include "gsg/terrain/props.hpp"

#include "gsg/terrain/dds.hpp"
#include "gsg/terrain/features.hpp"
#include "gsg/terrain/terrain.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace gsg::terrain {
namespace {

constexpr double k_pi = 3.14159265358979323846;
constexpr double k_m_per_deg = 111320.0;

std::uint32_t mix32(std::uint32_t h) {
  h ^= h >> 16;
  h *= 0x7feb352du;
  h ^= h >> 15;
  h *= 0x846ca68bu;
  h ^= h >> 16;
  return h;
}

float unit(std::uint32_t h) { return static_cast<float>(mix32(h) >> 8) / 16777216.f; }

std::uint32_t cell_hash(int x, int y, std::uint32_t seed, std::uint32_t salt) {
  return mix32(static_cast<std::uint32_t>(x) * 73856093u ^ static_cast<std::uint32_t>(y) * 19349663u ^
               seed * 83492791u ^ salt);
}

float sstep(float a, float b, float x) {
  const float t = std::clamp((x - a) / (b - a), 0.f, 1.f);
  return t * t * (3.f - 2.f * t);
}

// Summed-area table for box means at any radius.
class Integral {
public:
  Integral(const std::vector<float>& v, int w, int h) : w_(w), h_(h), s_((w + 1) * (h + 1), 0.0) {
    for (int y = 0; y < h; ++y) {
      double row = 0.0;
      for (int x = 0; x < w; ++x) {
        row += v[static_cast<std::size_t>(y) * w + x];
        s_[static_cast<std::size_t>(y + 1) * (w + 1) + x + 1] =
            s_[static_cast<std::size_t>(y) * (w + 1) + x + 1] + row;
      }
    }
  }
  [[nodiscard]] float mean(int cx, int cy, int r) const {
    const int x0 = std::max(0, cx - r);
    const int y0 = std::max(0, cy - r);
    const int x1 = std::min(w_, cx + r + 1);
    const int y1 = std::min(h_, cy + r + 1);
    const auto at = [&](int x, int y) { return s_[static_cast<std::size_t>(y) * (w_ + 1) + x]; };
    const double sum = at(x1, y1) - at(x0, y1) - at(x1, y0) + at(x0, y0);
    return static_cast<float>(sum / std::max(1, (x1 - x0) * (y1 - y0)));
  }

private:
  int w_;
  int h_;
  std::vector<double> s_;
};

struct Candidate {
  Prop prop;
  float score = 0.f;
  std::uint32_t hash = 0;
};

// Keep at most `cap`, dropping the weakest first and ties by hash, so the
// thinning is even and the same every run.
void thin(std::vector<Candidate>& c, std::size_t cap) {
  if (c.size() <= cap) {
    return;
  }
  std::nth_element(c.begin(), c.begin() + static_cast<std::ptrdiff_t>(cap), c.end(),
                   [](const Candidate& a, const Candidate& b) {
                     const float ka = a.score + 0.35f * unit(a.hash);
                     const float kb = b.score + 0.35f * unit(b.hash);
                     return ka > kb;
                   });
  c.resize(cap);
}

bool inside_ring(const Feature& f, double lat, double lon) {
  bool in = false;
  const std::size_t n = f.lon.size();
  for (std::size_t i = 0, j = n - 1; i < n; j = i++) {
    if ((f.lat[i] > lat) != (f.lat[j] > lat) &&
        lon < (f.lon[j] - f.lon[i]) * (lat - f.lat[i]) / (f.lat[j] - f.lat[i]) + f.lon[i]) {
      in = !in;
    }
  }
  return in;
}

}  // namespace

std::vector<float> settlement_mask(const FeatureSet& features, double west, double south,
                                   double east, double north, int mask_w) {
  const int mw = std::max(8, mask_w);
  std::vector<float> hard(static_cast<std::size_t>(mw) * mw, 0.f);
  if (!features.loaded()) {
    return hard;
  }
  std::vector<std::uint32_t> ids;
  features.query(west - 0.05, south - 0.05, east + 0.05, north + 0.05, ids);
  const double cos_lat = std::cos(0.5 * (north + south) * k_pi / 180.0);
  const double cell_m = (north - south) * k_m_per_deg / mw;
  const auto lat_of = [&](int j) { return north - (j + 0.5) / mw * (north - south); };
  const auto lon_of = [&](int i) { return west + (i + 0.5) / mw * (east - west); };
  for (std::uint32_t id : ids) {
    const Feature& f = features.at(id);
    if (f.kind == FeatureKind::Urban && f.lon.size() >= 3) {
      for (int j = 0; j < mw; ++j) {
        const double lat = lat_of(j);
        if (lat < f.south || lat > f.north) continue;
        for (int i = 0; i < mw; ++i) {
          const double lon = lon_of(i);
          if (lon < f.west || lon > f.east) continue;
          if (inside_ring(f, lat, lon)) hard[static_cast<std::size_t>(j) * mw + i] = 1.f;
        }
      }
    } else if ((f.kind == FeatureKind::Town || f.kind == FeatureKind::Airport) &&
               !f.lon.empty()) {
      // Same built-up radius as the synthesized map uses for a town with no
      // outline (rank 3, e.g. Kandahar, is about 5 km across). Airports get
      // their hangars, terminals and base camps.
      const double k = std::max(0, 10 - static_cast<int>(f.klass));
      const double r = f.kind == FeatureKind::Airport ? 1500.0 : 450.0 + k * k * 45.0;
      for (int j = 0; j < mw; ++j) {
        const double dy = (lat_of(j) - f.lat[0]) * k_m_per_deg;
        if (std::abs(dy) > r) continue;
        for (int i = 0; i < mw; ++i) {
          const double dx = (lon_of(i) - f.lon[0]) * k_m_per_deg * cos_lat;
          if (dx * dx + dy * dy <= r * r) hard[static_cast<std::size_t>(j) * mw + i] = 1.f;
        }
      }
    }
  }
  // Soft edge over ~300 m so the outskirts thin out.
  const int rad = std::max(1, static_cast<int>(std::lround(300.0 / std::max(1.0, cell_m))));
  const Integral ih(hard, mw, mw);
  std::vector<float> soft(hard.size());
  for (int j = 0; j < mw; ++j) {
    for (int i = 0; i < mw; ++i) {
      soft[static_cast<std::size_t>(j) * mw + i] = ih.mean(i, j, rad);
    }
  }
  return soft;
}

std::vector<Prop> scatter_props_rgb(const std::uint8_t* rgb, int w, int h, double west,
                                    double south, double east, double north,
                                    const std::vector<float>& settled, int mask_w,
                                    std::uint32_t seed) {
  std::vector<Prop> out;
  if (!rgb || w < 16 || h < 16 || north <= south || east <= west) {
    return out;
  }
  const double mid_lat = 0.5 * (north + south);
  const double mpp_y = (north - south) * k_m_per_deg / h;
  const double mpp_x = (east - west) * k_m_per_deg * std::cos(mid_lat * k_pi / 180.0) / w;
  const double mpp = 0.5 * (mpp_x + mpp_y);
  // Props only make sense where a pixel is about a house or a tree crown.
  if (mpp > 40.0 || mpp < 1.0) {
    return out;
  }
  // Everything is measured straight from the imagery around each candidate
  // (no full-size working maps: a 4096 px pack would need hundreds of MB).
  const auto px_lum = [&](int x, int y) {
    x = std::clamp(x, 0, w - 1);
    y = std::clamp(y, 0, h - 1);
    const std::uint8_t* p = rgb + (static_cast<std::size_t>(y) * w + x) * 3;
    return (0.299f * p[0] + 0.587f * p[1] + 0.114f * p[2]) / 255.f;
  };
  const auto px_green = [&](int x, int y) {
    x = std::clamp(x, 0, w - 1);
    y = std::clamp(y, 0, h - 1);
    const std::uint8_t* p = rgb + (static_cast<std::size_t>(y) * w + x) * 3;
    return (p[1] - 0.5f * (p[0] + p[2])) / 255.f;
  };
  struct Stats {
    float mean = 0.f;  ///< Luminance
    float sd = 0.f;    ///< Luminance spread
    float green = 0.f;
    float sat = 0.f;
  };
  const auto stats = [&](int cx, int cy, int r) {
    double s1 = 0, s2 = 0, sg = 0, ss = 0;
    int cnt = 0;
    for (int y = std::max(0, cy - r); y <= std::min(h - 1, cy + r); ++y) {
      for (int x = std::max(0, cx - r); x <= std::min(w - 1, cx + r); ++x) {
        const std::uint8_t* p = rgb + (static_cast<std::size_t>(y) * w + x) * 3;
        const float rr = p[0] / 255.f, gg = p[1] / 255.f, bb = p[2] / 255.f;
        const float l = 0.299f * rr + 0.587f * gg + 0.114f * bb;
        s1 += l;
        s2 += l * l;
        sg += gg - 0.5f * (rr + bb);
        ss += std::max({rr, gg, bb}) - std::min({rr, gg, bb});
        ++cnt;
      }
    }
    Stats st;
    if (cnt > 0) {
      st.mean = static_cast<float>(s1 / cnt);
      st.sd = static_cast<float>(std::sqrt(std::max(0.0, s2 / cnt - (s1 / cnt) * (s1 / cnt))));
      st.green = static_cast<float>(sg / cnt);
      st.sat = static_cast<float>(ss / cnt);
    }
    return st;
  };

  // Built-up ground, one value per building cell: fine light-and-dark
  // texture (roofs, walls, yards and their shadows), not green, not
  // saturated sand or soil.
  const int cb = std::max(2, static_cast<int>(std::lround(36.0 / mpp)));
  const int cw = w / cb;
  const int ch = h / cb;
  std::vector<float> built(static_cast<std::size_t>(cw) * ch);
  for (int j = 0; j < ch; ++j) {
    for (int i = 0; i < cw; ++i) {
      const Stats st = stats(i * cb + cb / 2, j * cb + cb / 2, std::max(2, cb / 2 + 1));
      built[static_cast<std::size_t>(j) * cw + i] =
          sstep(0.025f, 0.05f, st.sd) * (1.f - sstep(0.03f, 0.07f, st.green)) *
          (1.f - sstep(0.52f, 0.60f, st.sat)) * sstep(0.48f, 0.58f, st.mean);
    }
  }
  const Integral ib(built, cw, ch);
  // Town texture density around a pixel, over `r_px` pixels.
  const auto town_at = [&](int px, int py, int r_px) {
    return ib.mean(std::min(px / cb, cw - 1), std::min(py / cb, ch - 1),
                   std::max(1, r_px / cb));
  };
  const int town_r = std::max(2, static_cast<int>(std::lround(60.0 / mpp)));

  const auto lat_of = [&](double py) { return north - (py + 0.5) / h * (north - south); };
  const auto lon_of = [&](double px) { return west + (px + 0.5) / w * (east - west); };
  const auto color_at = [&](int cx, int cy, float scale, std::uint8_t* dst) {
    float acc[3] = {0, 0, 0};
    int cnt = 0;
    for (int dy = -1; dy <= 1; ++dy) {
      for (int dx = -1; dx <= 1; ++dx) {
        const int x = std::clamp(cx + dx, 0, w - 1);
        const int y = std::clamp(cy + dy, 0, h - 1);
        const std::size_t i = (static_cast<std::size_t>(y) * w + x) * 3;
        acc[0] += rgb[i];
        acc[1] += rgb[i + 1];
        acc[2] += rgb[i + 2];
        ++cnt;
      }
    }
    for (int k = 0; k < 3; ++k) {
      dst[k] = static_cast<std::uint8_t>(std::clamp(acc[k] / cnt * scale, 0.f, 255.f));
    }
  };
  // Street direction from the luminance structure tensor, so blocks line up
  // with the roads around them.
  const auto street_yaw = [&](int cx, int cy, int r) {
    double jxx = 0, jyy = 0, jxy = 0;
    for (int y = std::max(1, cy - r); y <= std::min(h - 2, cy + r); ++y) {
      for (int x = std::max(1, cx - r); x <= std::min(w - 2, cx + r); ++x) {
        const double gx = px_lum(x + 1, y) - px_lum(x - 1, y);
        const double gy = -(px_lum(x, y + 1) - px_lum(x, y - 1));  // north up
        jxx += gx * gx;
        jyy += gy * gy;
        jxy += gx * gy;
      }
    }
    return static_cast<float>(0.5 * std::atan2(2.0 * jxy, jxx - jyy));
  };

  // A Natural Earth town is a point or a rough outline; the real town runs
  // on past it. Grow the mask through connected built-up ground for up to
  // ~2.5 km, so the whole town gets houses but bare rock beyond does not.
  std::vector<float> grown;
  const bool have_mask =
      mask_w > 0 && settled.size() == static_cast<std::size_t>(mask_w) * mask_w;
  if (have_mask) {
    grown = settled;
    const double mask_cell_m = (north - south) * k_m_per_deg / mask_w;
    const int steps = std::max(1, static_cast<int>(2500.0 / mask_cell_m));
    std::vector<float> coarse(grown.size());
    for (int j = 0; j < mask_w; ++j) {
      for (int i = 0; i < mask_w; ++i) {
        const int cx = (2 * i + 1) * w / (2 * mask_w);
        const int cy = (2 * j + 1) * h / (2 * mask_w);
        coarse[static_cast<std::size_t>(j) * mask_w + i] =
            town_at(cx, cy, std::max(1, w / mask_w / 2));
      }
    }
    std::vector<int> front;
    for (int k = 0; k < mask_w * mask_w; ++k) {
      if (grown[static_cast<std::size_t>(k)] >= 0.5f) front.push_back(k);
    }
    for (int s = 0; s < steps && !front.empty(); ++s) {
      std::vector<int> next;
      for (int k : front) {
        const int i = k % mask_w;
        const int j = k / mask_w;
        static constexpr int dx[4] = {1, -1, 0, 0};
        static constexpr int dy[4] = {0, 0, 1, -1};
        for (int d = 0; d < 4; ++d) {
          const int ni = i + dx[d];
          const int nj = j + dy[d];
          if (ni < 0 || nj < 0 || ni >= mask_w || nj >= mask_w) continue;
          const auto q = static_cast<std::size_t>(nj) * mask_w + ni;
          if (grown[q] >= 0.5f || coarse[q] < 0.3f) continue;
          grown[q] = 0.85f;
          next.push_back(static_cast<int>(q));
        }
      }
      front = std::move(next);
    }
  }
  const auto settled_at = [&](int px, int py) {
    if (!have_mask) {
      return 0.f;
    }
    const int i = std::clamp(px * mask_w / w, 0, mask_w - 1);
    const int j = std::clamp(py * mask_w / h, 0, mask_w - 1);
    return grown[static_cast<std::size_t>(j) * mask_w + i];
  };

  std::vector<Candidate> buildings;
  const float cell_m = static_cast<float>(cb * mpp);
  for (int gy = 0; gy + cb <= h; gy += cb) {
    for (int gx = 0; gx + cb <= w; gx += cb) {
      const std::uint32_t hs = cell_hash(gx, gy, seed, 0xB1u);
      const int px = gx + static_cast<int>(unit(hs) * cb);
      const int py = gy + static_cast<int>(unit(hs ^ 0x55u) * cb);
      // Inside a town, a roof is any lit, textured pixel that is not
      // garden or field green; the town's own texture decides how dense.
      const float psd = stats(px, py, 1).sd;
      const float roof = (1.f - sstep(0.0f, 0.04f, px_green(px, py))) *
                         sstep(0.28f, 0.38f, px_lum(px, py)) * sstep(0.02f, 0.05f, psd);
      const float town = town_at(px, py, town_r);
      const float p = settled_at(px, py) * roof * (0.55f + 0.45f * sstep(0.1f, 0.4f, town));
      if (unit(hs ^ 0x99u) >= p) {
        continue;
      }
      Candidate c;
      c.hash = hs;
      c.score = town;
      Prop& b = c.prop;
      b.kind = PropKind::Building;
      b.lat = lat_of(py);
      b.lon = lon_of(px);
      const float u1 = unit(hs ^ 0x1234u);
      const float u2 = unit(hs ^ 0x4321u);
      const float u3 = unit(hs ^ 0x7777u);
      const float span = cell_m * 0.82f;
      b.width_m = std::min(span, 12.f + 14.f * u1);
      b.depth_m = std::min(span, 10.f + 12.f * u2);
      // Mostly one or two storeys; a few taller blocks in the densest core.
      b.height_m = 3.2f + 3.8f * u3;
      if (town > 0.6f && u3 > 0.9f) {
        b.height_m += 6.f + 10.f * unit(hs ^ 0xABCDu);
      }
      b.yaw = street_yaw(px, py, std::max(3, town_r / 2)) +
              (unit(hs ^ 0x2468u) - 0.5f) * 0.12f;
      color_at(px, py, 1.08f, b.rgb);
      buildings.push_back(c);
    }
  }
  thin(buildings, k_max_buildings);

  // Tree crowns: green and darker than the ground around them.
  std::vector<Candidate> trees;
  const int ct = std::max(1, static_cast<int>(std::lround(12.0 / mpp)));
  for (int gy = 2; gy + ct <= h - 2; gy += ct) {
    for (int gx = 2; gx + ct <= w - 2; gx += ct) {
      const std::uint32_t hs = cell_hash(gx, gy, seed, 0x7Eu);
      const int px = gx + static_cast<int>(unit(hs) * ct);
      const int py = gy + static_cast<int>(unit(hs ^ 0x55u) * ct);
      const float here = px_lum(px, py);
      if (here > 0.55f || px_green(px, py) < -0.02f) {
        continue;
      }
      // A crown is darker than the ground all round it; a river or marsh
      // edge is dark on one side only.
      float ring_min = 1.f;
      for (int k = 0; k < 8; ++k) {
        static constexpr int ox[8] = {2, 2, 0, -2, -2, -2, 0, 2};
        static constexpr int oy[8] = {0, 2, 2, 2, 0, -2, -2, -2};
        ring_min = std::min(ring_min, px_lum(px + ox[k], py + oy[k]) - here);
      }
      if (ring_min < 0.01f) {
        continue;
      }
      // Woods and lone trees are dark crowns on lighter ground; a marsh or
      // a river is a dark, smooth mass, so the ground around must be lit.
      const float around = stats(px, py, 3).mean;
      const Stats near = stats(px, py, 2);
      const float score = sstep(0.0f, 0.04f, stats(px, py, 1).green) *
                          sstep(0.03f, 0.08f, around - here) * sstep(0.02f, 0.04f, near.sd) *
                          sstep(0.33f, 0.42f, around);
      if (unit(hs ^ 0x99u) >= score * 1.4f) {
        continue;
      }
      Candidate c;
      c.hash = hs;
      c.score = score;
      Prop& t = c.prop;
      t.kind = PropKind::Tree;
      t.lat = lat_of(py + (unit(hs ^ 0x31u) - 0.5));
      t.lon = lon_of(px + (unit(hs ^ 0x13u) - 0.5));
      const float r = 3.f + 3.5f * unit(hs ^ 0x1234u);
      t.width_m = 2.f * r;
      t.depth_m = 2.f * r;
      t.height_m = 1.6f * r + 3.f * unit(hs ^ 0x4321u);
      t.yaw = unit(hs ^ 0x2468u) * static_cast<float>(2.0 * k_pi);
      color_at(px, py, 0.95f, t.rgb);
      trees.push_back(c);
    }
  }
  thin(trees, k_max_trees);

  out.reserve(buildings.size() + trees.size());
  for (const auto& c : buildings) {
    out.push_back(c.prop);
  }
  for (const auto& c : trees) {
    out.push_back(c.prop);
  }
  return out;
}

std::vector<Prop> scatter_props(const Theater& theater, const FeatureSet* features,
                                std::uint32_t seed) {
  const Texture& tex = theater.color;
  if (tex.empty()) {
    return {};
  }
  const int w = tex.width;
  const int h = tex.height;
  std::vector<std::uint8_t> rgb;
  if (tex.format == TexFormat::Bc1) {
    if (!decode_bc1_region(tex, 0, 0, 0, w, h, rgb)) {
      return {};
    }
  } else if (tex.format == TexFormat::Rgba8) {
    rgb.resize(static_cast<std::size_t>(w) * h * 3);
    const std::uint8_t* d = tex.level_data(0);
    for (std::size_t i = 0; i < static_cast<std::size_t>(w) * h; ++i) {
      rgb[i * 3] = d[i * 4];
      rgb[i * 3 + 1] = d[i * 4 + 1];
      rgb[i * 3 + 2] = d[i * 4 + 2];
    }
  } else {
    return {};
  }
  constexpr int k_mask = 512;
  std::vector<float> settled;
  if (features) {
    settled = settlement_mask(*features, theater.west, theater.south, theater.east,
                              theater.north, k_mask);
  }
  return scatter_props_rgb(rgb.data(), w, h, theater.west, theater.south, theater.east,
                           theater.north, settled, features ? k_mask : 0, seed);
}

}  // namespace gsg::terrain
