#include "gsg/tacmap/canvas.hpp"

#include <algorithm>
#include <utility>
#include <vector>
#include <cmath>
#include <string>

namespace gsg::tacmap {

namespace {

constexpr float k_pi = 3.14159265358979f;
constexpr int k_sub = 4; // sub-rows per pixel

struct Edge {
  float x0, y0, x1, y1;
  int dir;
};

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
  return std::clamp(static_cast<int>(r * 1.2f) + 12, 12, 96);
}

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
  // Straight-alpha "over", so the result is right both on an opaque frame and
  // on the transparent UI layer the GPU path blends over the globe.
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
      const float sa = static_cast<float>(c * color.a) / (255.f * 255.f);
      if (sa <= 0.f) continue;
      std::uint8_t* d = &bytes[(static_cast<std::size_t>(py) * W + px) * 4];
      const float da = d[3] / 255.f;
      const float oa = sa + da * (1.f - sa);
      if (oa <= 0.f) continue;
      const float k = da * (1.f - sa);
      d[0] = static_cast<std::uint8_t>(std::lround((color.r * sa + d[0] * k) / oa));
      d[1] = static_cast<std::uint8_t>(std::lround((color.g * sa + d[1] * k) / oa));
      d[2] = static_cast<std::uint8_t>(std::lround((color.b * sa + d[2] * k) / oa));
      d[3] = static_cast<std::uint8_t>(std::lround(oa * 255.f));
    }
  }
}

void Canvas::fill(const std::vector<Polygon>& contours, Rgba color) {
  if (color.a == 0) return;
  float minx = 1e30f, miny = 1e30f, maxx = -1e30f, maxy = -1e30f;
  std::vector<Edge> edges;
  for (const auto& poly : contours) {
    const std::size_t n = poly.size();
    if (n < 3) continue;
    for (std::size_t i = 0; i < n; ++i) {
      const Pt a = poly[i] * scale_;
      const Pt b = poly[(i + 1) % n] * scale_;
      minx = std::min(minx, a.x);
      maxx = std::max(maxx, a.x);
      miny = std::min(miny, a.y);
      maxy = std::max(maxy, a.y);
      if (a.y == b.y) continue;
      if (!std::isfinite(a.x) || !std::isfinite(a.y) || !std::isfinite(b.x) || !std::isfinite(b.y)) {
        return;
      }
      if (a.y < b.y) {
        edges.push_back({a.x, a.y, b.x, b.y, 1});
      } else {
        edges.push_back({b.x, b.y, a.x, a.y, -1});
      }
    }
  }
  if (edges.empty()) return;
  const int x0 = std::max(0, static_cast<int>(std::floor(minx)));
  const int y0 = std::max(0, static_cast<int>(std::floor(miny)));
  const int x1 = std::min(image_.width(), static_cast<int>(std::ceil(maxx)) + 1);
  const int y1 = std::min(image_.height(), static_cast<int>(std::ceil(maxy)) + 1);
  if (x1 <= x0 || y1 <= y0) return;
  const int w = x1 - x0;
  const int h = y1 - y0;
  std::vector<float> acc(static_cast<std::size_t>(w + 2), 0.f);
  text::CoverageBuffer cov(w, h);
  struct Cross {
    float x;
    int dir;
  };
  std::vector<Cross> xs;
  for (int py = 0; py < h; ++py) {
    std::fill(acc.begin(), acc.end(), 0.f);
    bool any = false;
    for (int s = 0; s < k_sub; ++s) {
      const float sy = static_cast<float>(y0 + py) + (static_cast<float>(s) + 0.5f) / k_sub;
      xs.clear();
      for (const auto& e : edges) {
        if (sy < e.y0 || sy >= e.y1) continue;
        const float t = (sy - e.y0) / (e.y1 - e.y0);
        xs.push_back({e.x0 + (e.x1 - e.x0) * t, e.dir});
      }
      if (xs.size() < 2) continue;
      std::sort(xs.begin(), xs.end(), [](const Cross& a, const Cross& b) { return a.x < b.x; });
      int wind = 0;
      for (std::size_t i = 0; i + 1 < xs.size(); ++i) {
        wind += xs[i].dir;
        if (wind == 0) continue;
        float a = xs[i].x - static_cast<float>(x0);
        float b = xs[i + 1].x - static_cast<float>(x0);
        a = std::clamp(a, 0.f, static_cast<float>(w));
        b = std::clamp(b, 0.f, static_cast<float>(w));
        if (b <= a) continue;
        any = true;
        const int ia = static_cast<int>(a);
        const int ib = static_cast<int>(b);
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
    if (!any) continue;
    for (int x = 0; x < w; ++x) {
      const float v = std::clamp(acc[static_cast<std::size_t>(x)], 0.f, 1.f);
      cov.at(x, py) = static_cast<std::uint8_t>(std::lround(v * 255.f));
    }
  }
  blit(cov, x0, y0, color);
}

void Canvas::fill(const Polygon& polygon, Rgba color) { fill(std::vector<Polygon>{polygon}, color); }

void Canvas::stroke(const std::vector<Pt>& pts, float width, Rgba color, bool closed) {
  if (pts.size() < 2 || color.a == 0) return;
  // Build one compound outline: a quad per segment plus a disc per joint.
  // Non-zero winding with consistently oriented pieces makes overlaps solid.
  std::vector<Polygon> parts;
  const float r = width * 0.5f;
  const std::size_t n = pts.size();
  const std::size_t segs = closed ? n : n - 1;
  for (std::size_t i = 0; i < segs; ++i) {
    const Pt a = pts[i];
    const Pt b = pts[(i + 1) % n];
    const float dx = b.x - a.x;
    const float dy = b.y - a.y;
    const float len = std::sqrt(dx * dx + dy * dy);
    if (len < 1e-4f) continue;
    const Pt nrm{-dy / len * r, dx / len * r};
    Polygon q{a + nrm, b + nrm, b - nrm, a - nrm};
    // Orient clockwise-consistently.
    float area = 0.f;
    for (std::size_t k = 0; k < 4; ++k) {
      const Pt p = q[k];
      const Pt o = q[(k + 1) % 4];
      area += p.x * o.y - o.x * p.y;
    }
    if (area < 0.f) std::reverse(q.begin(), q.end());
    parts.push_back(std::move(q));
  }
  if (r >= 1.0f) {
    for (std::size_t i = 0; i < n; ++i) {
      if (!closed && i != 0 && i != n - 1 && n > 2) {
        // interior joints
      }
      Polygon c = circle_poly(pts[i], r, r, segs_for(r));
      parts.push_back(std::move(c));
    }
  }
  fill(parts, color);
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
  const int passes = 4;
  for (int i = passes; i >= 1; --i) {
    const float f = static_cast<float>(i) / passes;
    stroke(pts, width + spread * f * 2.f, with_alpha(color, 0.10f + 0.10f * (1.f - f)), closed);
  }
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
