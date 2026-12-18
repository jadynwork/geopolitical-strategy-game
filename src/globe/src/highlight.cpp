#include "gsg/globe/highlight.hpp"

#include "gsg/globe/pick.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace gsg::globe {
namespace {

constexpr double k_area_eps = 1e-10;

struct V2 {
  double x = 0.0;
  double y = 0.0;
};

double cross2(V2 a, V2 b, V2 c) noexcept {
  return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

double signed_area(const std::vector<V2>& poly) noexcept {
  if (poly.size() < 3) {
    return 0.0;
  }
  double a = 0.0;
  for (std::size_t i = 0; i < poly.size(); ++i) {
    const V2& p = poly[i];
    const V2& q = poly[(i + 1) % poly.size()];
    a += p.x * q.y - q.x * p.y;
  }
  return 0.5 * a;
}

bool point_in_tri(V2 p, V2 a, V2 b, V2 c) noexcept {
  const double c1 = cross2(a, b, p);
  const double c2 = cross2(b, c, p);
  const double c3 = cross2(c, a, p);
  const bool has_neg = (c1 < -k_area_eps) || (c2 < -k_area_eps) ||
                       (c3 < -k_area_eps);
  const bool has_pos = (c1 > k_area_eps) || (c2 > k_area_eps) ||
                       (c3 > k_area_eps);
  return !(has_neg && has_pos);
}

std::vector<double> unwrap_lons(const LatLonRing& ring) {
  std::vector<double> u;
  u.reserve(ring.points.size());
  if (ring.points.empty()) {
    return u;
  }
  u.push_back(ring.points[0].longitude_deg);
  for (std::size_t i = 1; i < ring.points.size(); ++i) {
    double lon = ring.points[i].longitude_deg;
    const double prev = u.back();
    while (lon - prev > 180.0) {
      lon -= 360.0;
    }
    while (prev - lon > 180.0) {
      lon += 360.0;
    }
    u.push_back(lon);
  }
  return u;
}

std::vector<V2> ring_to_poly(const LatLonRing& ring) {
  const auto ulon = unwrap_lons(ring);
  std::vector<V2> poly;
  poly.reserve(ring.points.size());
  for (std::size_t i = 0; i < ring.points.size(); ++i) {
    const V2 p{ulon[i], static_cast<double>(ring.points[i].latitude_deg)};
    if (!poly.empty()) {
      const double dx = p.x - poly.back().x;
      const double dy = p.y - poly.back().y;
      if (dx * dx + dy * dy < 1e-12) {
        continue;
      }
    }
    poly.push_back(p);
  }
  if (poly.size() >= 2) {
    const double dx = poly.front().x - poly.back().x;
    const double dy = poly.front().y - poly.back().y;
    if (dx * dx + dy * dy < 1e-12) {
      poly.pop_back();
    }
  }
  return poly;
}

void decimate_poly(std::vector<V2>& poly, int max_verts) {
  if (max_verts < 3 || static_cast<int>(poly.size()) <= max_verts) {
    return;
  }
  // Degree-space spacing. Scale longitude by cos(lat) so polar rings don't
  // keep a point at every meridian sample.
  auto keep_stride = [&](double min_deg) {
    std::vector<V2> kept;
    kept.reserve(static_cast<std::size_t>(max_verts));
    kept.push_back(poly.front());
    for (std::size_t i = 1; i + 1 < poly.size(); ++i) {
      const V2& prev = kept.back();
      const V2& p = poly[i];
      const double lat = 0.5 * (prev.y + p.y) * 0.017453292519943295;
      const double dx = (p.x - prev.x) * std::cos(lat);
      const double dy = p.y - prev.y;
      if (dx * dx + dy * dy >= min_deg * min_deg) {
        kept.push_back(p);
      }
    }
    kept.push_back(poly.back());
    if (kept.size() >= 2) {
      const double dx = kept.front().x - kept.back().x;
      const double dy = kept.front().y - kept.back().y;
      if (dx * dx + dy * dy < 1e-12) {
        kept.pop_back();
      }
    }
    return kept;
  };

  double min_deg = 0.35;
  std::vector<V2> best = poly;
  for (int attempt = 0; attempt < 8; ++attempt) {
    best = keep_stride(min_deg);
    if (static_cast<int>(best.size()) <= max_verts) {
      poly = std::move(best);
      return;
    }
    min_deg *= 1.7;
  }
  // Still too dense: take a uniform stride so ear clipping stays bounded.
  if (static_cast<int>(best.size()) > max_verts) {
    std::vector<V2> uniform;
    uniform.reserve(static_cast<std::size_t>(max_verts));
    const double step =
        static_cast<double>(best.size()) / static_cast<double>(max_verts);
    double acc = 0.0;
    for (int i = 0; i < max_verts; ++i) {
      const auto idx = static_cast<std::size_t>(acc);
      uniform.push_back(best[std::min(idx, best.size() - 1)]);
      acc += step;
    }
    best = std::move(uniform);
  }
  poly = std::move(best);
}

bool ear_clip(const std::vector<V2>& poly, std::vector<std::uint32_t>& tris) {
  const int n = static_cast<int>(poly.size());
  if (n < 3) {
    return false;
  }
  if (n == 3) {
    tris.push_back(0);
    tris.push_back(1);
    tris.push_back(2);
    return true;
  }
  std::vector<int> prev(static_cast<std::size_t>(n));
  std::vector<int> next(static_cast<std::size_t>(n));
  std::vector<char> alive(static_cast<std::size_t>(n), 1);
  for (int i = 0; i < n; ++i) {
    prev[static_cast<std::size_t>(i)] = (i + n - 1) % n;
    next[static_cast<std::size_t>(i)] = (i + 1) % n;
  }
  int remaining = n;
  const int guard_max = n * n;
  for (int guard = 0; remaining > 3 && guard < guard_max; ++guard) {
    bool clipped = false;
    for (int i = 0; i < n; ++i) {
      if (!alive[static_cast<std::size_t>(i)]) {
        continue;
      }
      const int ip = prev[static_cast<std::size_t>(i)];
      const int in = next[static_cast<std::size_t>(i)];
      const V2 a = poly[static_cast<std::size_t>(ip)];
      const V2 b = poly[static_cast<std::size_t>(i)];
      const V2 c = poly[static_cast<std::size_t>(in)];
      if (cross2(a, b, c) <= k_area_eps) {
        continue;
      }
      bool ear = true;
      for (int j = 0; j < n; ++j) {
        if (!alive[static_cast<std::size_t>(j)] || j == i || j == ip ||
            j == in) {
          continue;
        }
        if (point_in_tri(poly[static_cast<std::size_t>(j)], a, b, c)) {
          ear = false;
          break;
        }
      }
      if (!ear) {
        continue;
      }
      tris.push_back(static_cast<std::uint32_t>(ip));
      tris.push_back(static_cast<std::uint32_t>(i));
      tris.push_back(static_cast<std::uint32_t>(in));
      next[static_cast<std::size_t>(ip)] = in;
      prev[static_cast<std::size_t>(in)] = ip;
      alive[static_cast<std::size_t>(i)] = 0;
      --remaining;
      clipped = true;
      break;
    }
    if (!clipped) {
      return false;
    }
  }
  if (remaining != 3) {
    return false;
  }
  int start = -1;
  for (int i = 0; i < n; ++i) {
    if (alive[static_cast<std::size_t>(i)]) {
      start = i;
      break;
    }
  }
  if (start < 0) {
    return false;
  }
  const int b = next[static_cast<std::size_t>(start)];
  const int c = next[static_cast<std::size_t>(b)];
  tris.push_back(static_cast<std::uint32_t>(start));
  tris.push_back(static_cast<std::uint32_t>(b));
  tris.push_back(static_cast<std::uint32_t>(c));
  return true;
}

void fan_triangulate(const std::vector<V2>& poly,
                     std::vector<std::uint32_t>& tris) {
  tris.clear();
  if (poly.size() < 3) {
    return;
  }
  for (std::uint32_t i = 1; i + 1 < poly.size(); ++i) {
    tris.push_back(0);
    tris.push_back(i);
    tris.push_back(i + 1);
  }
}

float chord_len(Vec3 a, Vec3 b) noexcept { return length(b - a); }

void emit_triangle(HighlightMesh& mesh, Vec3 a, Vec3 b, Vec3 c,
                   float radius) {
  const Vec3 na = normalize(a);
  const Vec3 nb = normalize(b);
  const Vec3 nc = normalize(c);
  if (length(na) < 0.5f || length(nb) < 0.5f || length(nc) < 0.5f) {
    return;
  }
  if (length(cross(nb - na, nc - na)) < 1e-8f) {
    return;
  }
  const auto base = static_cast<std::uint32_t>(mesh.positions.size());
  mesh.positions.push_back(na * radius);
  mesh.positions.push_back(nb * radius);
  mesh.positions.push_back(nc * radius);
  mesh.indices.push_back(base);
  mesh.indices.push_back(base + 1);
  mesh.indices.push_back(base + 2);
}

void subdivide_emit(HighlightMesh& mesh, Vec3 a, Vec3 b, Vec3 c, float radius,
                    float max_edge) {
  struct Tri {
    Vec3 a;
    Vec3 b;
    Vec3 c;
    int depth;
  };
  std::vector<Tri> stack;
  stack.push_back(Tri{normalize(a), normalize(b), normalize(c), 0});
  while (!stack.empty()) {
    const Tri t = stack.back();
    stack.pop_back();
    const float ab = chord_len(t.a, t.b);
    const float bc = chord_len(t.b, t.c);
    const float ca = chord_len(t.c, t.a);
    const float longest = std::max(ab, std::max(bc, ca));
    if (longest > max_edge && t.depth < 10) {
      auto midpoint = [](Vec3 u, Vec3 v) {
        Vec3 sum = u + v;
        if (length(sum) < 1e-3f) {
          Vec3 axis = cross(u, Vec3{0.f, 1.f, 0.f});
          if (length(axis) < 1e-4f) {
            axis = cross(u, Vec3{1.f, 0.f, 0.f});
          }
          sum = axis;
        }
        return normalize(sum);
      };
      if (ab >= bc && ab >= ca) {
        const Vec3 m = midpoint(t.a, t.b);
        stack.push_back(Tri{t.a, m, t.c, t.depth + 1});
        stack.push_back(Tri{m, t.b, t.c, t.depth + 1});
      } else if (bc >= ab && bc >= ca) {
        const Vec3 m = midpoint(t.b, t.c);
        stack.push_back(Tri{t.a, t.b, m, t.depth + 1});
        stack.push_back(Tri{t.a, m, t.c, t.depth + 1});
      } else {
        const Vec3 m = midpoint(t.c, t.a);
        stack.push_back(Tri{t.a, t.b, m, t.depth + 1});
        stack.push_back(Tri{m, t.b, t.c, t.depth + 1});
      }
      continue;
    }
    emit_triangle(mesh, t.a, t.b, t.c, radius);
  }
}

Vec3 unit_from_v2(V2 p) noexcept {
  return lat_lon_to_unit(static_cast<float>(p.y), static_cast<float>(p.x));
}

void append_fill(HighlightMesh& mesh, std::vector<V2> poly,
                 const HighlightStyle& style) {
  if (poly.size() < 3 || signed_area(poly) <= 1e-4) {
    return;
  }
  decimate_poly(poly, style.max_fill_vertices);
  if (poly.size() < 3 || signed_area(poly) <= 1e-4) {
    return;
  }
  std::vector<std::uint32_t> tris;
  tris.reserve(poly.size() * 3);
  if (!ear_clip(poly, tris)) {
    fan_triangulate(poly, tris);
  }
  const float max_edge = style.max_edge > 1e-3f ? style.max_edge : 0.07f;
  const float radius = style.fill_radius > 0.f ? style.fill_radius : 1.f;
  for (std::size_t i = 0; i + 2 < tris.size(); i += 3) {
    const V2& a = poly[tris[i]];
    const V2& b = poly[tris[i + 1]];
    const V2& c = poly[tris[i + 2]];
    if (std::fabs(cross2(a, b, c)) <= k_area_eps) {
      continue;
    }
    subdivide_emit(mesh, unit_from_v2(a), unit_from_v2(b), unit_from_v2(c),
                   radius, max_edge);
  }
}

void append_ribbon_segment(HighlightMesh& mesh, Vec3 a, Vec3 b, float radius,
                           float half_width, float max_edge, int depth) {
  a = normalize(a);
  b = normalize(b);
  if (depth < 12 && chord_len(a, b) > max_edge) {
    Vec3 sum = a + b;
    if (length(sum) < 1e-3f) {
      Vec3 axis = cross(a, Vec3{0.f, 1.f, 0.f});
      if (length(axis) < 1e-4f) {
        axis = cross(a, Vec3{1.f, 0.f, 0.f});
      }
      sum = axis;
    }
    const Vec3 m = normalize(sum);
    append_ribbon_segment(mesh, a, m, radius, half_width, max_edge, depth + 1);
    append_ribbon_segment(mesh, m, b, radius, half_width, max_edge, depth + 1);
    return;
  }
  if (chord_len(a, b) < 1e-5f) {
    return;
  }
  const Vec3 tangent = normalize(b - a);
  const Vec3 a2 = normalize(a - tangent * half_width);
  const Vec3 b2 = normalize(b + tangent * half_width);
  Vec3 side = cross(normalize(a2 + b2), b2 - a2);
  if (length(side) < 1e-8f) {
    return;
  }
  side = normalize(side);
  const Vec3 aL = normalize(a2 + side * half_width) * radius;
  const Vec3 aR = normalize(a2 - side * half_width) * radius;
  const Vec3 bL = normalize(b2 + side * half_width) * radius;
  const Vec3 bR = normalize(b2 - side * half_width) * radius;
  const auto base = static_cast<std::uint32_t>(mesh.positions.size());
  mesh.positions.push_back(aL);
  mesh.positions.push_back(aR);
  mesh.positions.push_back(bR);
  mesh.positions.push_back(bL);
  mesh.indices.push_back(base);
  mesh.indices.push_back(base + 1);
  mesh.indices.push_back(base + 2);
  mesh.indices.push_back(base);
  mesh.indices.push_back(base + 2);
  mesh.indices.push_back(base + 3);
}

void append_outline(HighlightMesh& mesh, const LatLonRing& ring,
                    const HighlightStyle& style) {
  if (ring.points.size() < 2) {
    return;
  }
  const float radius = style.outline_radius > 0.f ? style.outline_radius : 1.f;
  const float half_width =
      style.outline_half_width > 0.f ? style.outline_half_width : 0.004f;
  const float max_edge = style.max_edge > 1e-3f ? style.max_edge : 0.07f;

  std::vector<Vec3> pts;
  pts.reserve(ring.points.size());
  for (const auto& ll : ring.points) {
    const Vec3 p = lat_lon_to_unit(ll.latitude_deg, ll.longitude_deg);
    if (!pts.empty() && chord_len(pts.back(), p) < 1e-5f) {
      continue;
    }
    pts.push_back(p);
  }
  if (pts.size() >= 2 && chord_len(pts.front(), pts.back()) < 1e-4f) {
    pts.pop_back();
  }
  if (pts.size() < 2) {
    return;
  }
  for (std::size_t i = 0; i < pts.size(); ++i) {
    const Vec3& a = pts[i];
    const Vec3& b = pts[(i + 1) % pts.size()];
    if (pts.size() == 2 && i == 1) {
      break;
    }
    append_ribbon_segment(mesh, a, b, radius, half_width, max_edge, 0);
  }
}

bool ray_hits_triangle(Vec3 origin, Vec3 dir, Vec3 v0, Vec3 v1,
                       Vec3 v2) noexcept {
  constexpr float k_eps = 1e-6f;
  const Vec3 e1 = v1 - v0;
  const Vec3 e2 = v2 - v0;
  const Vec3 p = cross(dir, e2);
  const float det = dot(e1, p);
  if (std::fabs(det) < k_eps) {
    return false;
  }
  const float inv = 1.f / det;
  const Vec3 s = origin - v0;
  const float u = dot(s, p) * inv;
  if (u < -1e-4f || u > 1.0001f) {
    return false;
  }
  const Vec3 q = cross(s, e1);
  const float v = dot(dir, q) * inv;
  if (v < -1e-4f || u + v > 1.0001f) {
    return false;
  }
  const float t = dot(e2, q) * inv;
  return t > k_eps;
}

std::uint8_t blend_channel(std::uint8_t dst, std::uint8_t src,
                           std::uint8_t cover) noexcept {
  const unsigned c = cover;
  return static_cast<std::uint8_t>(
      (static_cast<unsigned>(src) * c +
       static_cast<unsigned>(dst) * (255u - c)) /
      255u);
}

}  // namespace

bool border_line_radius_accepts(float len_sq, float globe_radius) noexcept {
  if (!(globe_radius > 0.f) || !(len_sq >= 0.f)) {
    return false;
  }
  const float r2 = globe_radius * globe_radius;
  return len_sq >= r2 * k_border_line_min_r2 &&
         len_sq <= r2 * k_border_line_max_r2;
}

bool highlight_shell_visible(Vec3 world, Vec3 eye, Vec3 center,
                             float globe_radius) noexcept {
  if (!(globe_radius > 0.f)) {
    return false;
  }
  const Vec3 pc = world - center;
  const Vec3 ec = eye - center;
  const float len_p2 = dot(pc, pc);
  const float r2 = globe_radius * globe_radius;
  // clip(lenP2 - radiusSq * k_highlight_min_r2) keeps equality.
  if (len_p2 < r2 * k_highlight_min_r2 || len_p2 > r2 * k_highlight_max_r2) {
    return false;
  }
  const float len_p = std::sqrt(len_p2);
  // clip(dot(pc, ec) - lenP * globeRadius) keeps equality (the horizon).
  return dot(pc, ec) >= len_p * globe_radius;
}

SelectionHighlight build_selection_highlight(std::span<const LatLonRing> rings,
                                             const HighlightStyle& style) {
  SelectionHighlight out;
  for (const auto& ring : rings) {
    append_outline(out.outline, ring, style);
    append_fill(out.fill, ring_to_poly(ring), style);
    Vec3 prev{};
    bool have = false;
    for (const auto& ll : ring.points) {
      const Vec3 p = lat_lon_to_unit(ll.latitude_deg, ll.longitude_deg);
      if (have && chord_len(prev, p) > 1e-6f) {
        out.edges.push_back({prev, p});
      }
      prev = p;
      have = true;
    }
    if (ring.points.size() > 2) {
      const auto& f = ring.points.front();
      const Vec3 p = lat_lon_to_unit(f.latitude_deg, f.longitude_deg);
      if (chord_len(prev, p) > 1e-6f) {
        out.edges.push_back({prev, p});
      }
    }
  }
  return out;
}

bool highlight_mesh_covers_direction(const HighlightMesh& mesh,
                                     Vec3 unit_dir) noexcept {
  const Vec3 dir = normalize(unit_dir);
  if (length(dir) < 0.5f || mesh.indices.size() < 3) {
    return false;
  }
  const Vec3 origin{0.f, 0.f, 0.f};
  for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
    const auto i0 = mesh.indices[i];
    const auto i1 = mesh.indices[i + 1];
    const auto i2 = mesh.indices[i + 2];
    if (i0 >= mesh.positions.size() || i1 >= mesh.positions.size() ||
        i2 >= mesh.positions.size()) {
      continue;
    }
    if (ray_hits_triangle(origin, dir, mesh.positions[i0], mesh.positions[i1],
                          mesh.positions[i2])) {
      return true;
    }
  }
  return false;
}

void paint_highlight_mesh(gsg::draw::Image& image, const OrbitCamera& camera,
                          const HighlightMesh& mesh,
                          gsg::draw::Rgba color) noexcept {
  if (color.a == 0 || mesh.indices.size() < 3 || image.width() <= 0 ||
      image.height() <= 0) {
    return;
  }
  const int w = image.width();
  const int h = image.height();
  const float aspect = static_cast<float>(w) / static_cast<float>(h);
  const Mat4 vp = camera.view_projection_matrix(aspect);
  const Vec3 eye = camera.eye_position();
  const Vec3 center = camera.target;

  std::vector<std::uint8_t> cover(static_cast<std::size_t>(w * h), 0);

  auto mark = [&](int x, int y) {
    if (x < 0 || y < 0 || x >= w || y >= h) {
      return;
    }
    cover[static_cast<std::size_t>(y * w + x)] = 1;
  };

  for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
    const auto i0 = mesh.indices[i];
    const auto i1 = mesh.indices[i + 1];
    const auto i2 = mesh.indices[i + 2];
    if (i0 >= mesh.positions.size() || i1 >= mesh.positions.size() ||
        i2 >= mesh.positions.size()) {
      continue;
    }
    const Vec3 a = mesh.positions[i0];
    const Vec3 b = mesh.positions[i1];
    const Vec3 c = mesh.positions[i2];
    const bool fa = highlight_shell_visible(a, eye, center, 1.f);
    const bool fb = highlight_shell_visible(b, eye, center, 1.f);
    const bool fc = highlight_shell_visible(c, eye, center, 1.f);
    if (!fa && !fb && !fc) {
      continue;
    }
    // Rasterize the triangle where it sits on the unit globe. The mesh itself
    // is a shell just outside that surface; projecting the shell shifts the
    // footprint by a fraction of a pixel and misses the country after a turn.
    auto on_globe = [&](Vec3 p) {
      const Vec3 n = normalize(p - center);
      return center + n;
    };
    float ax = 0.f;
    float ay = 0.f;
    float bx = 0.f;
    float by = 0.f;
    float cx = 0.f;
    float cy = 0.f;
    if (!project_to_pixel(vp, on_globe(a), w, h, ax, ay) ||
        !project_to_pixel(vp, on_globe(b), w, h, bx, by) ||
        !project_to_pixel(vp, on_globe(c), w, h, cx, cy)) {
      continue;
    }
    const float area = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
    if (std::fabs(area) < 1e-3f) {
      continue;
    }
    const float inv_area = 1.f / area;
    int min_x = static_cast<int>(std::floor(std::min(ax, std::min(bx, cx))));
    int max_x = static_cast<int>(std::ceil(std::max(ax, std::max(bx, cx))));
    int min_y = static_cast<int>(std::floor(std::min(ay, std::min(by, cy))));
    int max_y = static_cast<int>(std::ceil(std::max(ay, std::max(by, cy))));
    min_x = std::max(0, min_x);
    min_y = std::max(0, min_y);
    max_x = std::min(w - 1, max_x);
    max_y = std::min(h - 1, max_y);
    for (int y = min_y; y <= max_y; ++y) {
      for (int x = min_x; x <= max_x; ++x) {
        const float px = static_cast<float>(x) + 0.5f;
        const float py = static_cast<float>(y) + 0.5f;
        const float w0 = ((bx - px) * (cy - py) - (by - py) * (cx - px)) * inv_area;
        const float w1 = ((cx - px) * (ay - py) - (cy - py) * (ax - px)) * inv_area;
        const float w2 = 1.f - w0 - w1;
        if (w0 < -0.02f || w1 < -0.02f || w2 < -0.02f) {
          continue;
        }
        const Ray ray = ray_from_pixel(camera, x, y, w, h);
        const auto t = intersect_sphere(ray, center, 1.f);
        if (!t) {
          continue;
        }
        const Vec3 hit = ray.origin + normalize(ray.direction) * (*t);
        const Vec3 dir = normalize(hit - center);
        if (!ray_hits_triangle(center, dir, a, b, c)) {
          continue;
        }
        mark(x, y);
      }
    }
  }

  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      if (cover[static_cast<std::size_t>(y * w + x)] == 0) {
        continue;
      }
      const gsg::draw::Rgba dst = image.get(x, y);
      gsg::draw::Rgba out;
      out.r = blend_channel(dst.r, color.r, color.a);
      out.g = blend_channel(dst.g, color.g, color.a);
      out.b = blend_channel(dst.b, color.b, color.a);
      out.a = 255;
      image.set(x, y, out);
    }
  }
}

}  // namespace gsg::globe
