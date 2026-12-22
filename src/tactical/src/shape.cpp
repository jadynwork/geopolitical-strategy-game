#include "shape.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace gsg::tactical::gfx {
namespace {

constexpr float k_two_pi = 6.2831853f;

float signed_pow(float v, float e) { return std::copysign(std::pow(std::fabs(v), e), v); }

float catmull(float a, float b, float c, float d, float t) {
  const float t2 = t * t;
  const float t3 = t2 * t;
  return 0.5f * (2.f * b + (c - a) * t + (2.f * a - 5.f * b + 4.f * c - d) * t2 +
                 (3.f * b - a - 3.f * c + d) * t3);
}

V3 catmull(V3 a, V3 b, V3 c, V3 d, float t) {
  return {catmull(a.x, b.x, c.x, d.x, t), catmull(a.y, b.y, c.y, d.y, t),
          catmull(a.z, b.z, c.z, d.z, t)};
}

}  // namespace

Frame Frame::yawed(float ang) const {
  const float c = std::cos(ang);
  const float s = std::sin(ang);
  return {o, x * c - z * s, y, z * c + x * s};
}

Frame Frame::pitched(float ang) const {
  const float c = std::cos(ang);
  const float s = std::sin(ang);
  return {o, x * c + y * s, y * c - x * s, z};
}

Frame Frame::rolled(float ang) const {
  const float c = std::cos(ang);
  const float s = std::sin(ang);
  return {o, x, y * c + z * s, z * c - y * s};
}

Frame frame_along(V3 origin, V3 dir, V3 up) {
  Frame f;
  f.o = origin;
  f.x = normalize(dir);
  V3 side = cross(f.x, up);
  if (length(side) < 1e-4f) {
    side = cross(f.x, std::fabs(f.x.y) > 0.9f ? V3{-1.f, 0.f, 0.f} : V3{0.f, 1.f, 0.f});
  }
  f.z = normalize(side);
  f.y = cross(f.z, f.x);
  return f;
}

Frame blend(const Frame& a, const Frame& b, float t) {
  Frame f = frame_along(lerp(a.o, b.o, t), lerp(a.x, b.x, t), lerp(a.y, b.y, t));
  return f;
}

void skin_grid(Mesh& m, int rows, int segs, const std::function<V3(int, int)>& at,
               const std::function<V3(int)>& middle, const std::function<Col(int, int)>& col,
               Mat mat) {
  std::vector<Vtx> grid(static_cast<std::size_t>(rows * segs));
  auto g = [&](int r, int s) -> Vtx& {
    return grid[static_cast<std::size_t>(r * segs + (s % segs + segs) % segs)];
  };
  for (int r = 0; r < rows; ++r) {
    for (int s = 0; s < segs; ++s) {
      g(r, s).p = at(r, s);
      g(r, s).c = col(r, s);
    }
  }
  for (int r = 0; r < rows; ++r) {
    const V3 mid = middle(r);
    for (int s = 0; s < segs; ++s) {
      const V3 across = g(r, s + 1).p - g(r, s - 1).p;
      const V3 along = g(std::min(r + 1, rows - 1), s).p - g(std::max(r - 1, 0), s).p;
      V3 n = cross(across, along);
      const V3 outward = g(r, s).p - mid;
      if (length(n) < 1e-9f) {
        n = outward;
      }
      if (dot(n, outward) < 0.f) {
        n = n * -1.f;
      }
      g(r, s).n = normalize(n);
    }
  }
  m.tris.reserve(m.tris.size() + static_cast<std::size_t>((rows - 1) * segs * 2));
  for (int r = 0; r + 1 < rows; ++r) {
    for (int s = 0; s < segs; ++s) {
      m.smooth(g(r, s), g(r, s + 1), g(r + 1, s + 1), mat);
      m.smooth(g(r, s), g(r + 1, s + 1), g(r + 1, s), mat);
    }
  }
}

void loft(Mesh& m, std::span<const Ring> rings, int segs, int sub, Mat mat, bool cap_start,
          bool cap_end) {
  const int n = static_cast<int>(rings.size());
  if (n < 2) {
    return;
  }
  if (m.coarse) {
    segs = std::max(6, (segs * 3 + 3) / 4);
    sub = 1;
  }
  const int rows = (n - 1) * sub + 1;
  std::vector<Ring> all(static_cast<std::size_t>(rows));
  for (int r = 0; r < rows; ++r) {
    const int i = std::min(r / sub, n - 2);
    const float t = static_cast<float>(r - i * sub) / static_cast<float>(sub);
    const Ring& a = rings[static_cast<std::size_t>(std::max(i - 1, 0))];
    const Ring& b = rings[static_cast<std::size_t>(i)];
    const Ring& c = rings[static_cast<std::size_t>(i + 1)];
    const Ring& d = rings[static_cast<std::size_t>(std::min(i + 2, n - 1))];
    Ring& o = all[static_cast<std::size_t>(r)];
    o.c = catmull(a.c, b.c, c.c, d.c, t);
    o.u = normalize(lerp(b.u, c.u, t));
    o.v = normalize(lerp(b.v, c.v, t));
    o.front = std::max(0.f, catmull(a.front, b.front, c.front, d.front, t));
    o.back = std::max(0.f, catmull(a.back, b.back, c.back, d.back, t));
    o.side = std::max(0.f, catmull(a.side, b.side, c.side, d.side, t));
    o.square = b.square + (c.square - b.square) * t;
    o.col = mix(b.col, c.col, t);
  }
  auto point = [&](int r, int s) {
    const Ring& k = all[static_cast<std::size_t>(r)];
    const float ang = k_two_pi * static_cast<float>(s) / static_cast<float>(segs);
    const float cu = signed_pow(std::cos(ang), k.square);
    const float sv = signed_pow(std::sin(ang), k.square);
    return k.c + k.u * (cu * (cu >= 0.f ? k.front : k.back)) + k.v * (sv * k.side);
  };
  skin_grid(
      m, rows, segs, point, [&](int r) { return all[static_cast<std::size_t>(r)].c; },
      [&](int r, int) { return all[static_cast<std::size_t>(r)].col; }, mat);
  auto cap = [&](int r, V3 out) {
    const Ring& k = all[static_cast<std::size_t>(r)];
    for (int s = 0; s < segs; ++s) {
      m.smooth({k.c, out, k.col}, {point(r, s), out, k.col}, {point(r, s + 1), out, k.col}, mat);
    }
  };
  if (cap_start) {
    cap(0, normalize(all[0].c - all[1].c));
  }
  if (cap_end) {
    cap(rows - 1, normalize(all[static_cast<std::size_t>(rows - 1)].c -
                            all[static_cast<std::size_t>(rows - 2)].c));
  }
}

void bevel_box(Mesh& m, const Frame& f, V3 half, float bevel, Col col, Mat mat, float top) {
  bevel = std::min(bevel, 0.98f * std::min({half.x, half.y, half.z}));
  if (m.coarse && bevel < 0.0125f) {
    const V3 lo = half * -1.f;
    auto corner = [&](int i) {
      const V3 p{(i & 1) != 0 ? half.x : lo.x, (i & 2) != 0 ? half.y : lo.y, (i & 4) != 0 ? half.z : lo.z};
      const float k = p.y > 0.f ? top : 1.f;
      return f.at(p.x * k, p.y, p.z * k);
    };
    m.face(corner(2), corner(3), corner(7), corner(6), f.y, col, mat);
    m.face(corner(0), corner(1), corner(5), corner(4), f.y * -1.f, col, mat);
    m.face(corner(1), corner(3), corner(7), corner(5), f.x, col, mat);
    m.face(corner(0), corner(2), corner(6), corner(4), f.x * -1.f, col, mat);
    m.face(corner(4), corner(5), corner(7), corner(6), f.z, col, mat);
    m.face(corner(0), corner(1), corner(3), corner(2), f.z * -1.f, col, mat);
    return;
  }
  // Every corner of the box becomes three points, one on each face.
  auto pt = [&](int face_axis, int sx, int sy, int sz) {
    V3 p{(half.x - (face_axis == 0 ? 0.f : bevel)) * static_cast<float>(sx),
         (half.y - (face_axis == 1 ? 0.f : bevel)) * static_cast<float>(sy),
         (half.z - (face_axis == 2 ? 0.f : bevel)) * static_cast<float>(sz)};
    const float k = 1.f + (top - 1.f) * (p.y / (2.f * half.y) + 0.5f);
    p.x *= k;
    p.z *= k;
    const V3 n = face_axis == 0 ? f.x * static_cast<float>(sx)
                 : face_axis == 1 ? f.y * static_cast<float>(sy)
                                  : f.z * static_cast<float>(sz);
    return Vtx{f.at(p), n, col};
  };
  auto quad = [&](const Vtx& a, const Vtx& b, const Vtx& c, const Vtx& d) {
    m.smooth(a, b, c, mat);
    m.smooth(a, c, d, mat);
  };
  for (int s = -1; s <= 1; s += 2) {
    quad(pt(0, s, -1, -1), pt(0, s, 1, -1), pt(0, s, 1, 1), pt(0, s, -1, 1));
    quad(pt(1, -1, s, -1), pt(1, 1, s, -1), pt(1, 1, s, 1), pt(1, -1, s, 1));
    quad(pt(2, -1, -1, s), pt(2, 1, -1, s), pt(2, 1, 1, s), pt(2, -1, 1, s));
    for (int t = -1; t <= 1; t += 2) {
      quad(pt(0, s, t, -1), pt(0, s, t, 1), pt(1, s, t, 1), pt(1, s, t, -1));
      quad(pt(0, s, -1, t), pt(0, s, 1, t), pt(2, s, 1, t), pt(2, s, -1, t));
      quad(pt(1, -1, s, t), pt(1, 1, s, t), pt(2, 1, s, t), pt(2, -1, s, t));
      for (int r = -1; r <= 1; r += 2) {
        m.smooth(pt(0, s, t, r), pt(1, s, t, r), pt(2, s, t, r), mat);
      }
    }
  }
}

void bevel_box(Mesh& m, const Frame& f, V3 lo, V3 hi, float bevel, Col col, Mat mat) {
  const V3 c = (lo + hi) * 0.5f;
  const V3 h = (hi - lo) * 0.5f;
  bevel_box(m, f.moved(c.x, c.y, c.z), V3{std::fabs(h.x), std::fabs(h.y), std::fabs(h.z)}, bevel,
            col, mat);
}

void turned(Mesh& m, V3 origin, V3 axis, std::span<const Turn> profile, int segs, Col col,
            Mat mat) {
  const int n = static_cast<int>(profile.size());
  if (n < 2) {
    return;
  }
  if (m.coarse) {
    segs = std::max(6, (segs * 3 + 3) / 4);
  }
  const Frame f = frame_along(origin, axis, std::fabs(axis.y) > 0.9f ? V3{1, 0, 0} : V3{0, 1, 0});
  // Outward direction of each segment in (along, radius) space.
  std::vector<std::array<float, 2>> dirs(static_cast<std::size_t>(n - 1));
  for (int i = 0; i + 1 < n; ++i) {
    const Turn a = profile[static_cast<std::size_t>(i)];
    const Turn b = profile[static_cast<std::size_t>(i + 1)];
    const float da = b.along - a.along;
    const float dr = b.radius - a.radius;
    const float l = std::max(1e-6f, std::sqrt(da * da + dr * dr));
    dirs[static_cast<std::size_t>(i)] = {-dr / l, da / l};
  }
  auto normal = [&](int seg, int point) {
    const auto d = dirs[static_cast<std::size_t>(seg)];
    const int other = point == seg ? seg - 1 : seg + 1;
    if (other < 0 || other >= n - 1) {
      return d;
    }
    const auto e = dirs[static_cast<std::size_t>(other)];
    if (d[0] * e[0] + d[1] * e[1] < 0.82f) {
      return d;
    }
    return std::array<float, 2>{(d[0] + e[0]) * 0.5f, (d[1] + e[1]) * 0.5f};
  };
  for (int i = 0; i + 1 < n; ++i) {
    const Turn a = profile[static_cast<std::size_t>(i)];
    const Turn b = profile[static_cast<std::size_t>(i + 1)];
    const auto na = normal(i, i);
    const auto nb = normal(i, i + 1);
    for (int s = 0; s < segs; ++s) {
      const float a0 = k_two_pi * static_cast<float>(s) / static_cast<float>(segs);
      const float a1 = k_two_pi * static_cast<float>(s + 1) / static_cast<float>(segs);
      const V3 d0 = f.y * std::cos(a0) + f.z * std::sin(a0);
      const V3 d1 = f.y * std::cos(a1) + f.z * std::sin(a1);
      auto vtx = [&](Turn t, std::array<float, 2> k, V3 d) {
        return Vtx{f.o + f.x * t.along + d * t.radius, normalize(f.x * k[0] + d * k[1]), col};
      };
      if (a.radius > 1e-5f) {
        m.smooth(vtx(a, na, d0), vtx(a, na, d1), vtx(b, nb, d1), mat);
      }
      if (b.radius > 1e-5f) {
        m.smooth(vtx(a, na, d0), vtx(b, nb, d1), vtx(b, nb, d0), mat);
      }
    }
  }
}

// --- blocks ------------------------------------------------------------------

Block& Block::cut(V3 n, V3 through) {
  n = normalize(n);
  planes_.push_back({n, dot(n, through), false, {}});
  return *this;
}

Block& Block::cut(V3 n, V3 through, Col col) {
  n = normalize(n);
  planes_.push_back({n, dot(n, through), true, col});
  return *this;
}

Block& Block::profile(std::span<const V3> prof, float half, float half_top, float y0, float y1) {
  V3 cen{};
  for (const V3 p : prof) {
    cen = cen + p * (1.f / static_cast<float>(prof.size()));
  }
  for (std::size_t i = 0; i < prof.size(); ++i) {
    const V3 a = prof[i];
    const V3 b = prof[(i + 1) % prof.size()];
    V3 n{b.y - a.y, a.x - b.x, 0.f};
    if (dot(n, (a + b) * 0.5f - cen) < 0.f) {
      n = n * -1.f;
    }
    cut(n, a);
  }
  const float slope = (half - half_top) / std::max(1e-4f, y1 - y0);
  cut({0.f, slope, 1.f}, {0.f, y0, half});
  cut({0.f, slope, -1.f}, {0.f, y0, -half});
  return *this;
}

void Block::build(Mesh& m, float bevel, Col col, Mat mat) const {
  using Poly = std::vector<V3>;
  auto face_of = [](const std::vector<Plane>& ps, std::size_t i) {
    const Plane& p = ps[i];
    const Frame f = frame_along(p.n * p.d, p.n, std::fabs(p.n.y) > 0.9f ? V3{1, 0, 0} : V3{0, 1, 0});
    constexpr float big = 20.f;
    Poly poly = {f.at(0, -big, -big), f.at(0, big, -big), f.at(0, big, big), f.at(0, -big, big)};
    for (std::size_t j = 0; j < ps.size() && !poly.empty(); ++j) {
      if (j == i) {
        continue;
      }
      Poly next;
      for (std::size_t k = 0; k < poly.size(); ++k) {
        const V3 a = poly[k];
        const V3 b = poly[(k + 1) % poly.size()];
        const float da = dot(ps[j].n, a) - ps[j].d;
        const float db = dot(ps[j].n, b) - ps[j].d;
        if (da <= 0.f) {
          next.push_back(a);
        }
        if ((da < 0.f && db > 0.f) || (da > 0.f && db < 0.f)) {
          next.push_back(lerp(a, b, da / (da - db)));
        }
      }
      poly = std::move(next);
    }
    // Drop repeated points left by cuts that meet in a corner.
    Poly clean;
    for (const V3 p2 : poly) {
      if (clean.empty() || length(p2 - clean.back()) > 1e-5f) {
        clean.push_back(p2);
      }
    }
    while (clean.size() > 1 && length(clean.front() - clean.back()) <= 1e-5f) {
      clean.pop_back();
    }
    return clean.size() >= 3 ? clean : Poly{};
  };

  const std::size_t base = planes_.size();
  std::vector<Plane> all = planes_;
  if (bevel > 0.f) {
    std::vector<Poly> faces;
    for (std::size_t i = 0; i < base; ++i) {
      faces.push_back(face_of(planes_, i));
    }
    for (std::size_t i = 0; i < base; ++i) {
      for (std::size_t j = i + 1; j < base; ++j) {
        const float c = dot(planes_[i].n, planes_[j].n);
        if (c > 0.985f) {
          continue;  // nearly flush, no edge to break
        }
        int shared = 0;
        V3 on{};
        for (const V3 p : faces[i]) {
          if (std::fabs(dot(planes_[j].n, p) - planes_[j].d) < 1e-4f) {
            ++shared;
            on = p;
          }
        }
        if (shared < 2) {
          continue;
        }
        const V3 n = normalize(planes_[i].n + planes_[j].n);
        const float depth = bevel * std::sqrt(std::max(0.f, (1.f - c) * 0.5f));
        Plane p{n, dot(n, on) - depth, false, {}};
        p.tinted = planes_[i].tinted && planes_[j].tinted;
        p.col = planes_[i].col;
        all.push_back(p);
      }
    }
  }
  for (std::size_t i = 0; i < all.size(); ++i) {
    const Poly poly = face_of(all, i);
    if (poly.empty()) {
      continue;
    }
    const Col c = all[i].tinted ? all[i].col : col;
    std::vector<Vtx> vs;
    for (const V3 p : poly) {
      V3 n = all[i].n;
      if (i >= base) {
        // Chamfers shade smoothly from one face to the next.
        V3 sum{};
        for (std::size_t j = 0; j < base; ++j) {
          if (std::fabs(dot(all[j].n, p) - all[j].d) < 1e-4f) {
            sum = sum + all[j].n;
          }
        }
        if (length(sum) > 1e-4f) {
          n = normalize(sum);
        }
      }
      vs.push_back({p, n, c});
    }
    for (std::size_t k = 1; k + 1 < vs.size(); ++k) {
      m.smooth(vs[0], vs[k], vs[k + 1], mat);
    }
  }
}

V3 bend_joint(V3 a, V3& b, float upper, float lower, V3 pole) {
  V3 d = b - a;
  float len = length(d);
  const float reach = (upper + lower) * 0.998f;
  if (len > reach) {
    b = a + d * (reach / len);
    d = b - a;
    len = reach;
  }
  const V3 f = normalize(d);
  const float along = std::clamp((upper * upper - lower * lower + len * len) / (2.f * std::max(len, 1e-4f)),
                                 -upper, upper);
  const float off = std::sqrt(std::max(0.f, upper * upper - along * along));
  V3 side = pole - f * dot(pole, f);
  if (length(side) < 1e-4f) {
    side = V3{0.f, 1.f, 0.f} - f * f.y;
  }
  return a + f * along + normalize(side) * off;
}

}  // namespace gsg::tactical::gfx
