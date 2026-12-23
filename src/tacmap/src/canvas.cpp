#include "gsg/tacmap/canvas.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace gsg::tacmap {

namespace {

constexpr float k_pi = 3.14159265358979f;
constexpr int k_sub = 4; // sub-rows per pixel
constexpr int k_max_segs = 96;

struct Edge {
  float x0, y0, x1, y1; // runs down the image
  int dir;
};

/// Closed contours as the edges a fill crosses, and the box around them.
/// Contours wholly outside the image are left out.
class Shape {
public:
  Shape(const draw::Image& image, std::size_t edges)
      : w_(static_cast<float>(image.width())), h_(static_cast<float>(image.height())) {
    edges_.reserve(edges);
  }

  void add(const Pt* points, std::size_t n, float scale) {
    if (n < 3) return;
    float minx = 1e30f, miny = 1e30f, maxx = -1e30f, maxy = -1e30f;
    const std::size_t before = edges_.size();
    for (std::size_t i = 0; i < n; ++i) {
      const Pt a = points[i] * scale;
      const Pt b = points[i + 1 < n ? i + 1 : 0] * scale;
      minx = std::min(minx, a.x);
      maxx = std::max(maxx, a.x);
      miny = std::min(miny, a.y);
      maxy = std::max(maxy, a.y);
      if (a.y == b.y) continue;
      if (!std::isfinite(a.x) || !std::isfinite(a.y) || !std::isfinite(b.x) || !std::isfinite(b.y)) {
        broken_ = true;
        return;
      }
      if (a.y < b.y) {
        edges_.push_back({a.x, a.y, b.x, b.y, 1});
      } else {
        edges_.push_back({b.x, b.y, a.x, a.y, -1});
      }
    }
    if (maxx < 0.f || maxy < 0.f || minx > w_ || miny > h_) {
      edges_.resize(before);
      return;
    }
    minx_ = std::min(minx_, minx);
    maxx_ = std::max(maxx_, maxx);
    miny_ = std::min(miny_, miny);
    maxy_ = std::max(maxy_, maxy);
  }

  void fill(draw::Image& image, Rgba color) const;

private:
  float w_, h_;
  std::vector<Edge> edges_;
  float minx_ = 1e30f, miny_ = 1e30f, maxx_ = -1e30f, maxy_ = -1e30f;
  bool broken_ = false; // a point that is not a number: draw nothing
};

/// std::lround for values of 0 and up, without the library call.
[[nodiscard]] unsigned round_up_from_half(float v) noexcept {
  const auto whole = static_cast<unsigned>(v);
  return whole + (v - static_cast<float>(whole) >= 0.5f ? 1u : 0u);
}

/// Straight-alpha "over" of `color` at opacity `sa` (its own alpha is not
/// used), so the result is right both on an opaque frame and on the
/// transparent UI layer the GPU path blends over the globe.
void blend(std::uint8_t* d, float sa, Rgba color) {
  if (sa <= 0.f) return;
  if (d[3] == 0) {
    d[0] = color.r;
    d[1] = color.g;
    d[2] = color.b;
    d[3] = static_cast<std::uint8_t>(round_up_from_half(sa * 255.f));
    return;
  }
  const float da = d[3] / 255.f;
  const float oa = sa + da * (1.f - sa);
  const float k = da * (1.f - sa);
  d[0] = static_cast<std::uint8_t>(round_up_from_half((color.r * sa + d[0] * k) / oa));
  d[1] = static_cast<std::uint8_t>(round_up_from_half((color.g * sa + d[1] * k) / oa));
  d[2] = static_cast<std::uint8_t>(round_up_from_half((color.b * sa + d[2] * k) / oa));
  d[3] = static_cast<std::uint8_t>(round_up_from_half(oa * 255.f));
}

/// Opacity of `coverage` (0 to 255) of `color`.
[[nodiscard]] float opacity(unsigned coverage, Rgba color) noexcept {
  return static_cast<float>(coverage * color.a) / (255.f * 255.f);
}

void Shape::fill(draw::Image& image, Rgba color) const {
  if (broken_ || edges_.empty()) return;
  const int x0 = static_cast<int>(std::max(0.f, minx_));
  const int y0 = static_cast<int>(std::max(0.f, miny_));
  const int x1 = std::min(image.width(), static_cast<int>(std::ceil(std::min(w_, maxx_))) + 1);
  const int y1 = std::min(image.height(), static_cast<int>(std::ceil(std::min(h_, maxy_))) + 1);
  if (x1 <= x0 || y1 <= y0) return;
  const int w = x1 - x0;
  const int h = y1 - y0;

  // Edges by the sub-row they first cross, so that each sub-row looks only at
  // the ones that reach it.
  const auto sub_row_y = [&](int s) {
    return static_cast<float>(y0) + (static_cast<float>(s) + 0.5f) / k_sub;
  };
  constexpr std::uint32_t k_none = 0xffffffffu;
  std::vector<std::uint32_t> first(static_cast<std::size_t>(h) * k_sub, k_none);
  std::vector<std::uint32_t> next(edges_.size(), k_none);
  for (std::size_t i = 0; i < edges_.size(); ++i) {
    const Edge& e = edges_[i];
    if (e.y0 >= static_cast<float>(y1)) continue;
    const float down = (e.y0 - static_cast<float>(y0)) * k_sub - 0.5f;
    const int s = down <= 0.f ? 0 : static_cast<int>(std::ceil(down));
    if (s >= h * k_sub || sub_row_y(s) >= e.y1) continue;
    next[i] = first[static_cast<std::size_t>(s)];
    first[static_cast<std::size_t>(s)] = static_cast<std::uint32_t>(i);
  }

  // The edges the current sub-row crosses, left to right.
  struct Cross {
    float x;
    Edge edge;
  };
  std::vector<Cross> open;
  const auto left_to_right = [](const Cross& a, const Cross& b) { return a.x < b.x; };
  // Coverage of one row, and which stretches of it hold any.
  constexpr int k_stretch = 16;
  std::vector<float> acc(static_cast<std::size_t>(w), 0.f);
  std::vector<std::uint8_t> touched(static_cast<std::size_t>(w / k_stretch + 1), 0);
  auto& bytes = image.bytes();
  // The last pixel blended: its neighbours are mostly the same again.
  std::uint32_t from = 0;
  std::uint32_t to = 0;
  unsigned from_coverage = 0;
  for (int py = 0; py < h; ++py) {
    for (int s = py * k_sub; s < (py + 1) * k_sub; ++s) {
      const float sy = sub_row_y(s);
      std::size_t kept = 0;
      for (const Cross& c : open) {
        if (sy < c.edge.y1) open[kept++] = c;
      }
      open.resize(kept);
      for (auto i = first[static_cast<std::size_t>(s)]; i != k_none; i = next[i]) {
        open.push_back({0.f, edges_[i]});
      }
      if (open.size() < 2) continue;
      for (Cross& c : open) {
        const float t = (sy - c.edge.y0) / (c.edge.y1 - c.edge.y0);
        c.x = c.edge.x0 + (c.edge.x1 - c.edge.x0) * t;
      }
      // Still nearly in order from the sub-row above, unless many joined.
      if ((open.size() - kept) * open.size() > 4096) {
        std::sort(open.begin(), open.end(), left_to_right);
      } else {
        for (std::size_t i = 1; i < open.size(); ++i) {
          if (open[i - 1].x <= open[i].x) continue;
          const Cross c = open[i];
          std::size_t j = i;
          for (; j > 0 && open[j - 1].x > c.x; --j) open[j] = open[j - 1];
          open[j] = c;
        }
      }
      int wind = 0;
      for (std::size_t i = 0; i + 1 < open.size(); ++i) {
        wind += open[i].edge.dir;
        if (wind == 0) continue;
        const float a = std::clamp(open[i].x - static_cast<float>(x0), 0.f, static_cast<float>(w));
        const float b = std::clamp(open[i + 1].x - static_cast<float>(x0), 0.f, static_cast<float>(w));
        if (b <= a) continue;
        const int ia = static_cast<int>(a);
        const int ib = static_cast<int>(b);
        for (int k = ia / k_stretch; k <= ib / k_stretch; ++k) touched[static_cast<std::size_t>(k)] = 1;
        const float wsub = 1.f / k_sub;
        if (ia == ib) {
          acc[static_cast<std::size_t>(ia)] += (b - a) * wsub;
        } else {
          acc[static_cast<std::size_t>(ia)] += (static_cast<float>(ia + 1) - a) * wsub;
          for (int x = ia + 1; x < ib; ++x) acc[static_cast<std::size_t>(x)] += wsub;
          if (ib < w) acc[static_cast<std::size_t>(ib)] += (b - static_cast<float>(ib)) * wsub;
        }
      }
    }
    std::uint8_t* const row =
        &bytes[(static_cast<std::size_t>(y0 + py) * static_cast<std::size_t>(image.width()) +
                static_cast<std::size_t>(x0)) * 4];
    for (std::size_t k = 0; k < touched.size(); ++k) {
      if (!touched[k]) continue;
      touched[k] = 0;
      const int end = std::min(w, static_cast<int>(k + 1) * k_stretch);
      for (int x = static_cast<int>(k) * k_stretch; x < end; ++x) {
        float& v = acc[static_cast<std::size_t>(x)];
        if (v <= 0.f) continue;
        const unsigned c = v >= 1.f ? 255u : round_up_from_half(v * 255.f);
        v = 0.f;
        if (c == 0) continue;
        std::uint8_t* const d = row + static_cast<std::size_t>(x) * 4;
        std::uint32_t here = 0;
        std::memcpy(&here, d, 4);
        if (c != from_coverage || here != from) {
          from = here;
          from_coverage = c;
          blend(d, opacity(c, color), color);
          std::memcpy(&to, d, 4);
        } else {
          std::memcpy(d, &to, 4);
        }
      }
    }
  }
}

Polygon circle_poly(Pt c, float rx, float ry, int segs) {
  Polygon p;
  p.reserve(static_cast<std::size_t>(segs));
  for (int i = 0; i < segs; ++i) {
    const float a = 2.f * k_pi * static_cast<float>(i) / static_cast<float>(segs);
    p.push_back({c.x + rx * std::cos(a), c.y + ry * std::sin(a)});
  }
  return p;
}

int segs_for(float r) {
  return std::clamp(static_cast<int>(r * 1.2f) + 12, 12, k_max_segs);
}

/// How far each pixel is from a line, for the pixels within `reach` of it.
/// Kept in small tiles, so a long line only pays for the band along it.
class LineDistance {
public:
  LineDistance(const draw::Image& image, float reach)
      : w_(image.width()), h_(image.height()), across_((w_ + k_tile - 1) / k_tile), reach_(reach),
        tile_at_(static_cast<std::size_t>(across_) *
                     static_cast<std::size_t>((h_ + k_tile - 1) / k_tile),
                 -1) {}

  void add_segment(Pt a, Pt b) {
    const int y0 = pixel(std::min(a.y, b.y) - reach_, h_);
    const int y1 = pixel(std::max(a.y, b.y) + reach_, h_);
    const int left = pixel(std::min(a.x, b.x) - reach_, w_);
    const int right = pixel(std::max(a.x, b.x) + reach_, w_);
    if (left >= right) return;
    const Pt u = b - a;
    const float len2 = u.x * u.x + u.y * u.y;
    const float inv_len2 = len2 > 1e-8f ? 1.f / len2 : 0.f;
    const bool slanted = std::fabs(u.y) > 1e-3f;
    const float half = slanted ? reach_ * std::sqrt(len2) / std::fabs(u.y) : 0.f;
    for (int y = y0; y < y1; ++y) {
      const float py = static_cast<float>(y) + 0.5f;
      int x0 = left;
      int x1 = right;
      if (slanted) {
        const float on_line = a.x + (py - a.y) * u.x / u.y;
        x0 = std::max(x0, pixel(on_line - half, w_));
        x1 = std::min(x1, pixel(on_line + half, w_));
      }
      const float dy = py - a.y;
      while (x0 < x1) {
        const int tx = x0 / k_tile;
        const int end = std::min(x1, (tx + 1) * k_tile);
        float* const near2 = tile(tx, y / k_tile).data() + (y % k_tile) * k_tile;
        const float first = static_cast<float>(tx * k_tile) + 0.5f - a.x;
        for (int i = x0 - tx * k_tile; i < end - tx * k_tile; ++i) {
          const float dx = first + static_cast<float>(i);
          const float t = std::clamp((dx * u.x + dy * u.y) * inv_len2, 0.f, 1.f);
          const float ex = dx - t * u.x;
          const float ey = dy - t * u.y;
          near2[i] = std::min(near2[i], ex * ex + ey * ey);
        }
        x0 = end;
      }
    }
  }

  /// Calls `paint(x, y, distance)` for every pixel within reach.
  template <class Paint> void each(Paint&& paint) const {
    for (std::size_t at = 0; at < tile_at_.size(); ++at) {
      if (tile_at_[at] < 0) continue;
      const auto& near2 = tiles_[static_cast<std::size_t>(tile_at_[at])];
      const int x0 = static_cast<int>(at) % across_ * k_tile;
      const int y0 = static_cast<int>(at) / across_ * k_tile;
      for (int i = 0; i < k_tile * k_tile; ++i) {
        const float d2 = near2[static_cast<std::size_t>(i)];
        if (d2 < reach_ * reach_) paint(x0 + i % k_tile, y0 + i / k_tile, std::sqrt(d2));
      }
    }
  }

private:
  static constexpr int k_tile = 16;
  using Tile = std::array<float, static_cast<std::size_t>(k_tile) * k_tile>;

  /// First pixel whose centre is right of (below) `v`, kept on the image.
  [[nodiscard]] static int pixel(float v, int size) {
    return static_cast<int>(std::clamp(std::ceil(v - 0.5f), 0.f, static_cast<float>(size)));
  }
  [[nodiscard]] Tile& tile(int tx, int ty) {
    auto& at = tile_at_[static_cast<std::size_t>(ty) * static_cast<std::size_t>(across_) +
                        static_cast<std::size_t>(tx)];
    if (at < 0) {
      at = static_cast<std::int32_t>(tiles_.size());
      tiles_.emplace_back().fill(1e30f);
    }
    return tiles_[static_cast<std::size_t>(at)];
  }

  int w_, h_, across_;
  float reach_;
  std::vector<std::int32_t> tile_at_; // index into tiles_, or -1
  std::vector<Tile> tiles_;
};

} // namespace

Rgba with_alpha(Rgba c, float a) noexcept {
  a = std::clamp(a, 0.f, 1.f);
  c.a = static_cast<std::uint8_t>(std::lround(c.a * a));
  return c;
}

Rgba mix(Rgba a, Rgba b, float t) noexcept {
  t = std::clamp(t, 0.f, 1.f);
  auto m = [t](std::uint8_t x, std::uint8_t y) {
    return static_cast<std::uint8_t>(std::lround(x + (y - x) * t));
  };
  return {m(a.r, b.r), m(a.g, b.g), m(a.b, b.b), m(a.a, b.a)};
}

std::string upper(std::string_view s) {
  std::string out(s);
  for (auto& c : out) {
    if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
  }
  return out;
}

void Canvas::blit(const text::CoverageBuffer& cov, int x0, int y0, Rgba color) {
  const int W = image_.width();
  const int H = image_.height();
  auto& bytes = image_.bytes();
  for (int row = 0; row < cov.height; ++row) {
    const int py = y0 + row;
    if (py < 0 || py >= H) continue;
    for (int col = 0; col < cov.width; ++col) {
      const int px = x0 + col;
      if (px < 0 || px >= W) continue;
      const unsigned c = cov.pixels[static_cast<std::size_t>(row * cov.width + col)];
      if (c == 0) continue;
      blend(&bytes[(static_cast<std::size_t>(py) * W + px) * 4], opacity(c, color), color);
    }
  }
}

void Canvas::fill(const std::vector<Polygon>& contours, Rgba color) {
  if (color.a == 0) return;
  std::size_t edges = 0;
  for (const auto& poly : contours) edges += poly.size();
  Shape shape(image_, edges);
  for (const auto& poly : contours) shape.add(poly.data(), poly.size(), scale_);
  shape.fill(image_, color);
}

void Canvas::fill(const Polygon& polygon, Rgba color) { fill(std::vector<Polygon>{polygon}, color); }

void Canvas::stroke(const std::vector<Pt>& pts, float width, Rgba color, bool closed) {
  if (pts.size() < 2 || color.a == 0) return;
  // Build one compound outline: a quad per segment plus a disc per joint.
  // Non-zero winding with consistently oriented pieces makes overlaps solid.
  const float r = width * 0.5f;
  const std::size_t n = pts.size();
  const std::size_t segs = closed ? n : n - 1;
  std::array<Pt, k_max_segs> disc;
  const std::size_t disc_n = r >= 1.0f ? static_cast<std::size_t>(segs_for(r)) : 0;
  for (std::size_t i = 0; i < disc_n; ++i) {
    const float a = 2.f * k_pi * static_cast<float>(i) / static_cast<float>(disc_n);
    disc[i] = {r * std::cos(a), r * std::sin(a)};
  }
  Shape shape(image_, segs * 4 + n * disc_n);
  for (std::size_t i = 0; i < segs; ++i) {
    const Pt a = pts[i];
    const Pt b = pts[(i + 1) % n];
    const float dx = b.x - a.x;
    const float dy = b.y - a.y;
    const float len = std::sqrt(dx * dx + dy * dy);
    if (len < 1e-4f) continue;
    const Pt nrm{-dy / len * r, dx / len * r};
    std::array<Pt, 4> q{a + nrm, b + nrm, b - nrm, a - nrm};
    // Orient clockwise-consistently.
    float area = 0.f;
    for (std::size_t k = 0; k < 4; ++k) {
      const Pt p = q[k];
      const Pt o = q[(k + 1) % 4];
      area += p.x * o.y - o.x * p.y;
    }
    if (area < 0.f) std::reverse(q.begin(), q.end());
    shape.add(q.data(), q.size(), scale_);
  }
  if (disc_n > 0) {
    std::array<Pt, k_max_segs> joint;
    for (const Pt c : pts) {
      for (std::size_t i = 0; i < disc_n; ++i) joint[i] = c + disc[i];
      shape.add(joint.data(), disc_n, scale_);
    }
  }
  shape.fill(image_, color);
}

void Canvas::dashed(const std::vector<Pt>& pts, float width, float dash, float gap, Rgba color,
                    float phase) {
  if (pts.size() < 2 || dash <= 0.f) return;
  const float period = dash + gap;
  float t = std::fmod(phase, period);
  if (t < 0.f) t += period;
  std::vector<Pt> cur;
  bool on = t < dash;
  float left = on ? dash - t : period - t;
  if (on) cur.push_back(pts[0]);
  for (std::size_t i = 0; i + 1 < pts.size(); ++i) {
    Pt a = pts[i];
    const Pt b = pts[i + 1];
    float seg = std::hypot(b.x - a.x, b.y - a.y);
    while (seg > 0.f) {
      const float step = std::min(seg, left);
      const float f = step / seg;
      const Pt p{a.x + (b.x - a.x) * f, a.y + (b.y - a.y) * f};
      seg -= step;
      left -= step;
      a = p;
      if (on) cur.push_back(p);
      if (left <= 1e-4f) {
        if (on) {
          stroke(cur, width, color);
          cur.clear();
          on = false;
          left = gap;
        } else {
          on = true;
          left = dash;
          cur.push_back(p);
        }
      }
    }
  }
  if (on && cur.size() >= 2) stroke(cur, width, color);
}

void Canvas::glow_stroke(const std::vector<Pt>& pts, float width, Rgba color, float spread,
                         bool closed) {
  if (pts.size() < 2 || color.a == 0) return;
  // Four strokes over one another, each narrower and stronger than the last.
  // What a pixel gets of them depends only on its distance from the line.
  constexpr int k_passes = 4;
  constexpr float k_steps = 16.f; // per pixel of distance
  const float reach = (width + spread * 2.f) * 0.5f * scale_ + 0.5f;
  if (!(reach > 0.5f)) return;
  std::vector<float> glow(static_cast<std::size_t>(reach * k_steps) + 2, 0.f);
  for (int i = k_passes; i >= 1; --i) {
    const float f = static_cast<float>(i) / k_passes;
    const float r = (width + spread * f * 2.f) * 0.5f * scale_;
    const float a = static_cast<float>(with_alpha(color, 0.10f + 0.10f * (1.f - f)).a) / 255.f;
    for (std::size_t s = 0; s < glow.size(); ++s) {
      const float covered = std::clamp(r + 0.5f - static_cast<float>(s) / k_steps, 0.f, 1.f);
      glow[s] += a * covered * (1.f - glow[s]);
    }
  }

  LineDistance line(image_, reach);
  for (const Pt& p : pts) {
    if (!std::isfinite(p.x) || !std::isfinite(p.y)) return;
  }
  const std::size_t n = pts.size();
  for (std::size_t i = 0; i < (closed ? n : n - 1); ++i) {
    line.add_segment(pts[i] * scale_, pts[(i + 1) % n] * scale_);
  }
  auto& bytes = image_.bytes();
  const auto across = static_cast<std::size_t>(image_.width());
  line.each([&](int x, int y, float distance) {
    blend(&bytes[(static_cast<std::size_t>(y) * across + static_cast<std::size_t>(x)) * 4],
          glow[static_cast<std::size_t>(distance * k_steps + 0.5f)], color);
  });
}

void Canvas::circle(Pt c, float r, Rgba color) { fill(circle_poly(c, r, r, segs_for(r)), color); }

void Canvas::ellipse(Pt c, float rx, float ry, Rgba color) {
  fill(circle_poly(c, rx, ry, segs_for(std::max(rx, ry))), color);
}

void Canvas::ring(Pt c, float r, float width, Rgba color) { ellipse_ring(c, r, r, width, color); }

void Canvas::ellipse_ring(Pt c, float rx, float ry, float width, Rgba color) {
  const int segs = segs_for(std::max(rx, ry));
  Polygon outer = circle_poly(c, rx + width * 0.5f, ry + width * 0.5f, segs);
  Polygon inner = circle_poly(c, std::max(0.f, rx - width * 0.5f),
                              std::max(0.f, ry - width * 0.5f), segs);
  std::reverse(inner.begin(), inner.end());
  fill(std::vector<Polygon>{outer, inner}, color);
}

void Canvas::ellipse_arc(Pt c, float rx, float ry, float a0, float a1, float width, Rgba color) {
  std::vector<Pt> pts;
  const int segs = std::max(4, static_cast<int>(std::fabs(a1 - a0) * std::max(rx, ry) / 3.f));
  for (int i = 0; i <= segs; ++i) {
    const float a = a0 + (a1 - a0) * static_cast<float>(i) / segs;
    pts.push_back({c.x + rx * std::cos(a), c.y + ry * std::sin(a)});
  }
  stroke(pts, width, color);
}

void Canvas::rect(RectF r, Rgba color) {
  fill(Polygon{{r.x, r.y}, {r.x + r.w, r.y}, {r.x + r.w, r.y + r.h}, {r.x, r.y + r.h}}, color);
}

void Canvas::rect_outline(RectF r, float width, Rgba color) {
  const float hw = width * 0.5f;
  Polygon outer{{r.x - hw, r.y - hw}, {r.x + r.w + hw, r.y - hw}, {r.x + r.w + hw, r.y + r.h + hw},
                {r.x - hw, r.y + r.h + hw}};
  Polygon inner{{r.x + hw, r.y + hw}, {r.x + hw, r.y + r.h - hw}, {r.x + r.w - hw, r.y + r.h - hw},
                {r.x + r.w - hw, r.y + hw}};
  fill(std::vector<Polygon>{outer, inner}, color);
}

void Canvas::panel(RectF r, Rgba fill_color, Rgba edge, float glow) {
  if (glow > 0.f) {
    for (int i = 3; i >= 1; --i) {
      const float g = glow * static_cast<float>(i) / 3.f;
      rect_outline({r.x - g * 0.5f, r.y - g * 0.5f, r.w + g, r.h + g}, g,
                   with_alpha(edge, 0.08f + 0.06f * (3 - i)));
    }
  }
  rect(r, fill_color);
  rect_outline(r, 1.2f, edge);
}

void Canvas::arrow_head(Pt from, Pt tip, float length, float half_width, Rgba color) {
  const float dx = tip.x - from.x;
  const float dy = tip.y - from.y;
  const float len = std::hypot(dx, dy);
  if (len < 1e-4f) return;
  const Pt d{dx / len, dy / len};
  const Pt n{-d.y, d.x};
  const Pt base = tip - d * length;
  fill(Polygon{tip, base + n * half_width, base + d * (length * 0.25f), base - n * half_width},
       color);
}

int Canvas::text(std::string_view s, float x, float y, int px, Rgba color, text::Face face,
                 bool shadow) {
  if (s.empty()) return 0;
  text::ScopedFace scope(face);
  px = static_cast<int>(std::lround(static_cast<float>(px) * scale_));
  const auto m = text::measure(s, px);
  const int lh = text::cell_height(px);
  const int pad = 2;
  text::CoverageBuffer cov(m.width + pad * 2 + 2, lh + pad * 2);
  text::rasterize(s, cov, pad, pad, 255, px);
  const int ix = static_cast<int>(std::lround(x * scale_)) - pad;
  const int iy = static_cast<int>(std::lround(y * scale_)) - pad;
  if (shadow) {
    blit(cov, ix + 1, iy + 1, Rgba{0, 0, 0, static_cast<std::uint8_t>(std::min(255, color.a * 3 / 4))});
  }
  blit(cov, ix, iy, color);
  return static_cast<int>(std::lround(static_cast<float>(m.width) / scale_));
}

int Canvas::text_width(std::string_view s, int px, text::Face face) {
  text::ScopedFace scope(face);
  return text::measure(s, px).width;
}

int Canvas::line_height(int px, text::Face face) {
  text::ScopedFace scope(face);
  return text::cell_height(px);
}

std::vector<Pt> smooth_path(const std::vector<Pt>& p, int steps) {
  if (p.size() < 3) return p;
  std::vector<Pt> out;
  const std::size_t n = p.size();
  for (std::size_t i = 0; i + 1 < n; ++i) {
    const Pt p0 = i == 0 ? p[0] : p[i - 1];
    const Pt p1 = p[i];
    const Pt p2 = p[i + 1];
    const Pt p3 = i + 2 < n ? p[i + 2] : p[i + 1];
    for (int s = 0; s < steps; ++s) {
      const float t = static_cast<float>(s) / steps;
      const float t2 = t * t;
      const float t3 = t2 * t;
      const auto f = [&](float a, float b, float c, float d) {
        return 0.5f * ((2.f * b) + (-a + c) * t + (2.f * a - 5.f * b + 4.f * c - d) * t2 +
                       (-a + 3.f * b - 3.f * c + d) * t3);
      };
      out.push_back({f(p0.x, p1.x, p2.x, p3.x), f(p0.y, p1.y, p2.y, p3.y)});
    }
  }
  out.push_back(p.back());
  return out;
}

} // namespace gsg::tacmap
