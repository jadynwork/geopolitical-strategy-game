#include "gsg/globe/highlight.hpp"

#include "gsg/globe/pick.hpp"
#include "gsg/globe/thin_outline.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <numeric>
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

/// Inside the triangle and not on its edge: outlines may touch themselves.
bool inside_tri(V2 p, V2 a, V2 b, V2 c) noexcept {
  return cross2(a, b, p) > k_area_eps && cross2(b, c, p) > k_area_eps &&
         cross2(c, a, p) > k_area_eps;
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

/// Whether the line from a to b crosses the one from c to d. Touching it does
/// not count.
bool lines_cross(V2 a, V2 b, V2 c, V2 d) noexcept {
  return cross2(a, b, c) * cross2(a, b, d) < 0.0 &&
         cross2(c, d, a) * cross2(c, d, b) < 0.0;
}

/// Thinning can make the shores of a narrow bay cross. Two lines that do are
/// joined the other way round, until the polygon no longer crosses itself. Each
/// time makes it shorter, so this ends.
void uncross(std::vector<V2>& poly) {
  struct Line {
    double south;
    double north;
    std::size_t at;
  };
  const std::size_t n = poly.size();
  std::vector<Line> lines(n);
  bool crossed = true;
  for (int pass = 0; crossed && pass < 32; ++pass) {
    crossed = false;
    for (std::size_t i = 0; i < n; ++i) {
      const auto [south, north] = std::minmax(poly[i].y, poly[(i + 1) % n].y);
      lines[i] = {south, north, i};
    }
    std::sort(lines.begin(), lines.end(),
              [](const Line& a, const Line& b) { return a.south < b.south; });
    for (std::size_t a = 0; a < n; ++a) {
      for (std::size_t b = a + 1; b < n && lines[b].south <= lines[a].north; ++b) {
        const auto [i, j] = std::minmax(lines[a].at, lines[b].at);
        if (lines_cross(poly[i], poly[i + 1], poly[j], poly[(j + 1) % n])) {
          std::reverse(poly.begin() + static_cast<std::ptrdiff_t>(i + 1),
                       poly.begin() + static_cast<std::ptrdiff_t>(j + 1));
          crossed = true;
        }
      }
    }
  }
  if (signed_area(poly) < 0.0) {
    std::reverse(poly.begin(), poly.end());
  }
}

/// Cuts the polygon into triangles, one free corner after the other. There is
/// always one, but for rounding: then the smallest corner goes.
std::vector<std::uint32_t> triangulate(const std::vector<V2>& poly) {
  std::vector<std::uint32_t> tris;
  std::vector<std::uint32_t> left(poly.size());
  std::iota(left.begin(), left.end(), 0u);
  std::size_t from = 0;
  while (left.size() >= 3) {
    const std::size_t n = left.size();
    std::size_t cut = n;
    std::size_t smallest = 0;
    double smallest_area = std::numeric_limits<double>::max();
    for (std::size_t k = 0; k < n && cut == n; ++k) {
      const std::size_t i = (from + k) % n;
      const std::size_t before = (i + n - 1) % n;
      const std::size_t after = (i + 1) % n;
      const V2 a = poly[left[before]];
      const V2 b = poly[left[i]];
      const V2 c = poly[left[after]];
      const double area = cross2(a, b, c);
      if (std::fabs(area) < smallest_area) {
        smallest_area = std::fabs(area);
        smallest = i;
      }
      if (area <= k_area_eps) {
        continue;
      }
      bool free = true;
      for (std::size_t j = 0; j < n && free; ++j) {
        free = j == before || j == i || j == after || !inside_tri(poly[left[j]], a, b, c);
      }
      if (free) {
        cut = i;
      }
    }
    if (cut == n) {
      cut = smallest;
    }
    tris.insert(tris.end(), {left[(cut + n - 1) % n], left[cut], left[(cut + 1) % n]});
    left.erase(left.begin() + static_cast<std::ptrdiff_t>(cut));
    from = cut;
  }
  return tris;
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

Vec3 unit_from_v2(V2 p) noexcept {
  return lat_lon_to_unit(static_cast<float>(p.y), static_cast<float>(p.x));
}

/// Splits a triangle until no edge is longer than `max_edge`. Half way is half
/// way on the map: a border along a parallel stays on it, while the straight
/// line on the globe runs nearer to the pole, across the neighbour's land.
void subdivide_emit(HighlightMesh& mesh, V2 a, V2 b, V2 c, float radius,
                    double max_edge) {
  constexpr double k_rad = std::numbers::pi / 180.0;
  struct Corner {
    V2 at;
    Vec3 p;
  };
  struct Tri {
    std::array<Corner, 3> corners;
    int depth;
  };
  auto corner = [](V2 at) { return Corner{at, unit_from_v2(at)}; };
  auto length_of = [](V2 from, V2 to) {
    const double east =
        (to.x - from.x) * k_rad * std::cos(0.5 * (from.y + to.y) * k_rad);
    const double north = (to.y - from.y) * k_rad;
    return std::sqrt(east * east + north * north);
  };
  std::vector<Tri> stack{Tri{{corner(a), corner(b), corner(c)}, 0}};
  while (!stack.empty()) {
    const Tri tri = stack.back();
    stack.pop_back();
    const auto& t = tri.corners;
    std::size_t longest = 0;
    double edge = 0.0;
    for (std::size_t i = 0; i < 3; ++i) {
      const double len = length_of(t[i].at, t[(i + 1) % 3].at);
      if (len > edge) {
        edge = len;
        longest = i;
      }
    }
    if (edge <= max_edge || tri.depth >= 12) {
      emit_triangle(mesh, t[0].p, t[1].p, t[2].p, radius);
      continue;
    }
    const Corner& from = t[longest];
    const Corner& to = t[(longest + 1) % 3];
    const Corner& apex = t[(longest + 2) % 3];
    const Corner middle =
        corner({0.5 * (from.at.x + to.at.x), 0.5 * (from.at.y + to.at.y)});
    stack.push_back(Tri{{from, middle, apex}, tri.depth + 1});
    stack.push_back(Tri{{middle, to, apex}, tri.depth + 1});
  }
}

/// Lines of the tint need no points for the hills: it lies above the ground.
constexpr float k_any_length_m = 1e9f;

/// `ring` is thinned to `tolerance_m` already.
void append_fill(HighlightMesh& mesh, const LatLonRing& ring, float tolerance_m,
                 const HighlightStyle& style) {
  auto poly = ring_to_poly(ring);
  if (poly.size() < 3 || signed_area(poly) <= 1e-4) {
    return;
  }
  const auto most = static_cast<std::size_t>(std::max(3, style.max_fill_vertices));
  while (poly.size() > most && tolerance_m < 1e6f) {
    tolerance_m *= 1.5f;
    poly = ring_to_poly(
        thin_outline(std::span(&ring, 1), tolerance_m, k_any_length_m).front());
  }
  uncross(poly);
  const auto tris = triangulate(poly);
  const float max_edge = style.max_edge > 1e-3f ? style.max_edge : 0.07f;
  const float radius = style.fill_radius > 0.f ? style.fill_radius : 1.f;
  for (std::size_t i = 0; i + 2 < tris.size(); i += 3) {
    const V2& a = poly[tris[i]];
    const V2& b = poly[tris[i + 1]];
    const V2& c = poly[tris[i + 2]];
    if (cross2(a, b, c) <= k_area_eps) {
      continue;
    }
    subdivide_emit(mesh, a, b, c, radius, max_edge);
  }
}

/// How far the tint may stray from the outline: about a pixel while its
/// largest ring fills the window.
float tint_tolerance_m(std::span<const LatLonRing> rings) {
  float largest_deg = 0.f;
  for (const auto& ring : rings) {
    float south = 90.f;
    float north = -90.f;
    for (const auto& p : ring.points) {
      south = std::min(south, p.latitude_deg);
      north = std::max(north, p.latitude_deg);
    }
    largest_deg = std::max(largest_deg, north - south);
  }
  return largest_deg * 111.2f;  // a thousandth, in metres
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
  const float tolerance_m = tint_tolerance_m(rings);
  for (const auto& ring : thin_outline(rings, tolerance_m, k_any_length_m)) {
    append_fill(out.fill, ring, tolerance_m, style);
  }
  for (const auto& ring : rings) {
    if (style.ribbon) {
      append_outline(out.outline, ring, style);
    }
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
