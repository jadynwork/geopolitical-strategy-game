#include "gsg/borders/fill_mesh.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace gsg::borders {
namespace {

constexpr char kMagic[4] = {'G', 'S', 'B', 'F'};
constexpr std::uint16_t kVersion = 1;
constexpr std::int32_t kScale = 10'000'000;
constexpr std::size_t kMaxPackBytes = 40ull * 1024 * 1024;
constexpr std::uint8_t kKindAdm0 = 0;
constexpr std::uint8_t kKindAdm1 = 1;

[[noreturn]] void fail(const std::string& detail) {
  throw std::runtime_error("borders: " + detail);
}

double signed_area_ring(const Ring& ring) {
  if (ring.points.size() < 3) {
    return 0.0;
  }
  double a = 0.0;
  const std::size_t n = ring.points.size();
  for (std::size_t i = 0; i + 1 < n; ++i) {
    const auto& p = ring.points[i];
    const auto& q = ring.points[i + 1];
    a += p.lon * q.lat - q.lon * p.lat;
  }
  const auto& first = ring.points.front();
  const auto& last = ring.points.back();
  if (first.lon != last.lon || first.lat != last.lat) {
    a += last.lon * first.lat - first.lon * last.lat;
  }
  return 0.5 * a;
}

std::vector<double> unwrap_lons(const Ring& ring) {
  std::vector<double> u;
  u.reserve(ring.points.size());
  if (ring.points.empty()) {
    return u;
  }
  u.push_back(ring.points[0].lon);
  for (std::size_t i = 1; i < ring.points.size(); ++i) {
    double lon = ring.points[i].lon;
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

struct Part {
  std::size_t exterior = 0;
  std::vector<std::size_t> holes;
};

std::vector<Part> group_parts(const std::vector<Ring>& rings) {
  std::vector<Part> parts;
  Part cur;
  bool have = false;
  for (std::size_t i = 0; i < rings.size(); ++i) {
    if (rings[i].points.size() < 3) {
      continue;
    }
    const double area = signed_area_ring(rings[i]);
    if (area >= 0.0) {
      if (have) {
        parts.push_back(std::move(cur));
        cur = Part{};
      }
      cur.exterior = i;
      have = true;
    } else if (have) {
      cur.holes.push_back(i);
    }
  }
  if (have) {
    parts.push_back(std::move(cur));
  }
  return parts;
}

using EarPoint = std::array<double, 2>;

constexpr double kEps = 1e-12;

double cross2(const EarPoint& a, const EarPoint& b, const EarPoint& c) {
  return (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
}

double ring_area(const std::vector<EarPoint>& ring) {
  double a = 0.0;
  const std::size_t n = ring.size();
  for (std::size_t i = 0; i < n; ++i) {
    const auto& p = ring[i];
    const auto& q = ring[(i + 1) % n];
    a += p[0] * q[1] - q[0] * p[1];
  }
  return 0.5 * a;
}

bool point_in_triangle(const EarPoint& a, const EarPoint& b, const EarPoint& c,
                       const EarPoint& p) {
  // Barycentric; assumes a-b-c is CCW with positive area.
  const double area = cross2(a, b, c);
  if (std::fabs(area) <= kEps) {
    return false;
  }
  const double w0 = cross2(b, c, p);
  const double w1 = cross2(c, a, p);
  const double w2 = cross2(a, b, p);
  if (area > 0.0) {
    return w0 >= -kEps && w1 >= -kEps && w2 >= -kEps;
  }
  return w0 <= kEps && w1 <= kEps && w2 <= kEps;
}

bool segments_intersect_proper(const EarPoint& a, const EarPoint& b,
                               const EarPoint& c, const EarPoint& d) {
  const double d1 = cross2(a, b, c);
  const double d2 = cross2(a, b, d);
  const double d3 = cross2(c, d, a);
  const double d4 = cross2(c, d, b);
  if (((d1 > kEps && d2 < -kEps) || (d1 < -kEps && d2 > kEps)) &&
      ((d3 > kEps && d4 < -kEps) || (d3 < -kEps && d4 > kEps))) {
    return true;
  }
  return false;
}

std::vector<EarPoint> ring_to_ear_points(const Ring& ring,
                                         const std::vector<double>& ulon) {
  std::vector<EarPoint> out;
  out.reserve(ring.points.size());
  const std::size_t n = ring.points.size();
  std::size_t count = n;
  if (n >= 2) {
    const auto& a = ring.points.front();
    const auto& b = ring.points.back();
    if (std::fabs(a.lon - b.lon) <= 1e-12 &&
        std::fabs(a.lat - b.lat) <= 1e-12) {
      --count;
    }
  }
  for (std::size_t i = 0; i < count; ++i) {
    out.push_back({ulon[i], ring.points[i].lat});
  }
  // Drop consecutive duplicates that break ear clipping.
  std::vector<EarPoint> cleaned;
  cleaned.reserve(out.size());
  for (const auto& p : out) {
    if (!cleaned.empty() && std::fabs(cleaned.back()[0] - p[0]) <= kEps &&
        std::fabs(cleaned.back()[1] - p[1]) <= kEps) {
      continue;
    }
    cleaned.push_back(p);
  }
  if (cleaned.size() >= 2 &&
      std::fabs(cleaned.front()[0] - cleaned.back()[0]) <= kEps &&
      std::fabs(cleaned.front()[1] - cleaned.back()[1]) <= kEps) {
    cleaned.pop_back();
  }
  return cleaned;
}

bool point_in_poly(const std::vector<EarPoint>& ring, const EarPoint& p) {
  bool inside = false;
  const std::size_t n = ring.size();
  for (std::size_t e = 0, f = n - 1; e < n; f = e++) {
    const EarPoint& pe = ring[e];
    const EarPoint& pf = ring[f];
    if ((pe[1] > p[1]) == (pf[1] > p[1])) {
      continue;
    }
    const double denom = pf[1] - pe[1];
    if (std::fabs(denom) <= kEps) {
      continue;
    }
    const double xint = (pf[0] - pe[0]) * (p[1] - pe[1]) / denom + pe[0];
    if (p[0] < xint) {
      inside = !inside;
    }
  }
  return inside;
}

// Linked-list ear clip (required for hole bridges that duplicate a vertex).
std::vector<std::uint32_t> earclip_simple(const std::vector<EarPoint>& poly) {
  std::vector<std::uint32_t> indices;
  const std::size_t n0 = poly.size();
  if (n0 < 3) {
    return indices;
  }

  struct Node {
    EarPoint p{};
    std::uint32_t id = 0;
    int prev = -1;
    int next = -1;
    bool alive = true;
  };
  std::vector<Node> nodes(n0);
  for (std::size_t i = 0; i < n0; ++i) {
    nodes[i].p = poly[i];
    nodes[i].id = static_cast<std::uint32_t>(i);
    nodes[i].prev = static_cast<int>((i + n0 - 1) % n0);
    nodes[i].next = static_cast<int>((i + 1) % n0);
  }

  double minx = poly[0][0], maxx = poly[0][0];
  double miny = poly[0][1], maxy = poly[0][1];
  for (const auto& p : poly) {
    minx = std::min(minx, p[0]);
    maxx = std::max(maxx, p[0]);
    miny = std::min(miny, p[1]);
    maxy = std::max(maxy, p[1]);
  }
  const double span = std::max(maxx - minx, maxy - miny);
  const double cell =
      span > 0.0 ? span / std::max(8.0, std::sqrt(static_cast<double>(n0)))
                 : 1.0;
  const int gx =
      std::max(1, static_cast<int>(std::floor((maxx - minx) / cell)) + 1);
  const int gy =
      std::max(1, static_cast<int>(std::floor((maxy - miny) / cell)) + 1);
  std::vector<std::vector<int>> grid(static_cast<std::size_t>(gx * gy));
  for (std::size_t i = 0; i < n0; ++i) {
    int cx = static_cast<int>(std::floor((poly[i][0] - minx) / cell));
    int cy = static_cast<int>(std::floor((poly[i][1] - miny) / cell));
    cx = std::clamp(cx, 0, gx - 1);
    cy = std::clamp(cy, 0, gy - 1);
    grid[static_cast<std::size_t>(cy * gx + cx)].push_back(static_cast<int>(i));
  }

  auto near_pt = [](const EarPoint& a, const EarPoint& b) {
    return std::fabs(a[0] - b[0]) <= 1e-9 && std::fabs(a[1] - b[1]) <= 1e-9;
  };

  int remaining = static_cast<int>(n0);

  auto is_ear_at = [&](int i) {
    const Node& n = nodes[static_cast<std::size_t>(i)];
    if (!n.alive) {
      return false;
    }
    const EarPoint& a = nodes[static_cast<std::size_t>(n.prev)].p;
    const EarPoint& b = n.p;
    const EarPoint& c = nodes[static_cast<std::size_t>(n.next)].p;
    if (cross2(a, b, c) <= kEps) {
      return false;
    }
    // Reject ears whose triangle sits outside the current ring (guards
    // against bridges / near-degenerate geometry).
    {
      const EarPoint mid = {(a[0] + b[0] + c[0]) / 3.0,
                            (a[1] + b[1] + c[1]) / 3.0};
      std::vector<EarPoint> ring_pts;
      ring_pts.reserve(static_cast<std::size_t>(std::max(remaining, 0)));
      int cur = i;
      for (int k = 0; k < static_cast<int>(n0) + 2; ++k) {
        if (!nodes[static_cast<std::size_t>(cur)].alive) {
          break;
        }
        ring_pts.push_back(nodes[static_cast<std::size_t>(cur)].p);
        cur = nodes[static_cast<std::size_t>(cur)].next;
        if (cur == i) {
          break;
        }
      }
      if (ring_pts.size() >= 3 && !point_in_poly(ring_pts, mid)) {
        return false;
      }
    }
    const double tminx = std::min({a[0], b[0], c[0]});
    const double tmaxx = std::max({a[0], b[0], c[0]});
    const double tminy = std::min({a[1], b[1], c[1]});
    const double tmaxy = std::max({a[1], b[1], c[1]});
    int c0 = std::clamp(static_cast<int>(std::floor((tminx - minx) / cell)), 0,
                        gx - 1);
    int c1 = std::clamp(static_cast<int>(std::floor((tmaxx - minx) / cell)), 0,
                        gx - 1);
    int r0 = std::clamp(static_cast<int>(std::floor((tminy - miny) / cell)), 0,
                        gy - 1);
    int r1 = std::clamp(static_cast<int>(std::floor((tmaxy - miny) / cell)), 0,
                        gy - 1);
    for (int cy = r0; cy <= r1; ++cy) {
      for (int cx = c0; cx <= c1; ++cx) {
        for (int j : grid[static_cast<std::size_t>(cy * gx + cx)]) {
          if (!nodes[static_cast<std::size_t>(j)].alive) {
            continue;
          }
          if (j == i || j == n.prev || j == n.next) {
            continue;
          }
          const EarPoint& pj = nodes[static_cast<std::size_t>(j)].p;
          // Bridge duplicates sit on triangle corners — ignore them.
          if (near_pt(pj, a) || near_pt(pj, b) || near_pt(pj, c)) {
            continue;
          }
          if (point_in_triangle(a, b, c, pj)) {
            return false;
          }
        }
      }
    }
    return true;
  };

  auto collect_ring = [&](int start) {
    std::vector<int> ring;
    int cur = start;
    for (int k = 0; k < remaining + 2; ++k) {
      if (!nodes[static_cast<std::size_t>(cur)].alive) {
        break;
      }
      ring.push_back(cur);
      cur = nodes[static_cast<std::size_t>(cur)].next;
      if (cur == start) {
        break;
      }
    }
    return ring;
  };

  auto try_split = [&]() -> bool {
    // Find any alive start.
    int start = -1;
    for (std::size_t i = 0; i < n0; ++i) {
      if (nodes[i].alive) {
        start = static_cast<int>(i);
        break;
      }
    }
    if (start < 0 || remaining <= 3) {
      return false;
    }
    const auto ring = collect_ring(start);
    if (ring.size() != static_cast<std::size_t>(remaining)) {
      return false;
    }
    for (std::size_t i = 0; i < ring.size(); ++i) {
      for (std::size_t j = i + 2; j < ring.size(); ++j) {
        if (i == 0 && j == ring.size() - 1) {
          continue;
        }
        const int ia = ring[i];
        const int ib = ring[j];
        const EarPoint& a = nodes[static_cast<std::size_t>(ia)].p;
        const EarPoint& b = nodes[static_cast<std::size_t>(ib)].p;
        if (near_pt(a, b)) {
          continue;
        }
        // Diagonal must not cross boundary edges.
        bool crosses = false;
        for (std::size_t e = 0; e < ring.size(); ++e) {
          const int e0 = ring[e];
          const int e1 = ring[(e + 1) % ring.size()];
          if (e0 == ia || e0 == ib || e1 == ia || e1 == ib) {
            continue;
          }
          if (segments_intersect_proper(
                  a, b, nodes[static_cast<std::size_t>(e0)].p,
                  nodes[static_cast<std::size_t>(e1)].p)) {
            crosses = true;
            break;
          }
        }
        if (crosses) {
          continue;
        }
        const EarPoint mid = {0.5 * (a[0] + b[0]), 0.5 * (a[1] + b[1])};
        // Midpoint inside current ring.
        std::vector<EarPoint> ring_pts;
        ring_pts.reserve(ring.size());
        for (int idx : ring) {
          ring_pts.push_back(nodes[static_cast<std::size_t>(idx)].p);
        }
        if (!point_in_poly(ring_pts, mid)) {
          continue;
        }
        // Split ring into two polygons along diagonal ia—ib; build vertex
        // lists and recurse via fresh earclip_simple on each.
        std::vector<EarPoint> left;
        std::vector<EarPoint> right;
        std::vector<std::uint32_t> left_ids;
        std::vector<std::uint32_t> right_ids;
        for (std::size_t k = i; k <= j; ++k) {
          left.push_back(nodes[static_cast<std::size_t>(ring[k])].p);
          left_ids.push_back(nodes[static_cast<std::size_t>(ring[k])].id);
        }
        for (std::size_t k = j; k < ring.size(); ++k) {
          right.push_back(nodes[static_cast<std::size_t>(ring[k])].p);
          right_ids.push_back(nodes[static_cast<std::size_t>(ring[k])].id);
        }
        for (std::size_t k = 0; k <= i; ++k) {
          right.push_back(nodes[static_cast<std::size_t>(ring[k])].p);
          right_ids.push_back(nodes[static_cast<std::size_t>(ring[k])].id);
        }
        if (left.size() < 3 || right.size() < 3) {
          continue;
        }
        // Recurse on each half (new node arrays). Map local indices through ids.
        auto left_tris = earclip_simple(left);
        auto right_tris = earclip_simple(right);
        for (std::size_t t = 0; t + 2 < left_tris.size(); t += 3) {
          indices.push_back(left_ids[left_tris[t]]);
          indices.push_back(left_ids[left_tris[t + 1]]);
          indices.push_back(left_ids[left_tris[t + 2]]);
        }
        for (std::size_t t = 0; t + 2 < right_tris.size(); t += 3) {
          indices.push_back(right_ids[right_tris[t]]);
          indices.push_back(right_ids[right_tris[t + 1]]);
          indices.push_back(right_ids[right_tris[t + 2]]);
        }
        // Mark all current nodes dead so the outer loop finishes.
        for (int idx : ring) {
          nodes[static_cast<std::size_t>(idx)].alive = false;
        }
        remaining = 0;
        return true;
      }
    }
    return false;
  };

  int cursor = 0;
  int steps_since_clip = 0;
  const int max_steps = remaining * 4 + 64;
  while (remaining > 3 && steps_since_clip < max_steps) {
    if (!nodes[static_cast<std::size_t>(cursor)].alive) {
      cursor = (cursor + 1) % static_cast<int>(n0);
      continue;
    }
    if (is_ear_at(cursor)) {
      Node& n = nodes[static_cast<std::size_t>(cursor)];
      const int prev = n.prev;
      const int next = n.next;
      indices.push_back(nodes[static_cast<std::size_t>(prev)].id);
      indices.push_back(n.id);
      indices.push_back(nodes[static_cast<std::size_t>(next)].id);
      nodes[static_cast<std::size_t>(prev)].next = next;
      nodes[static_cast<std::size_t>(next)].prev = prev;
      n.alive = false;
      --remaining;
      steps_since_clip = 0;
      cursor = next;
    } else {
      cursor = nodes[static_cast<std::size_t>(cursor)].next;
      ++steps_since_clip;
    }
  }

  if (remaining > 3) {
    try_split();
  }

  if (remaining == 3) {
    int a = -1;
    for (std::size_t i = 0; i < n0; ++i) {
      if (nodes[i].alive) {
        a = static_cast<int>(i);
        break;
      }
    }
    if (a >= 0) {
      const int b = nodes[static_cast<std::size_t>(a)].next;
      const int c = nodes[static_cast<std::size_t>(b)].next;
      if (cross2(nodes[static_cast<std::size_t>(a)].p,
                 nodes[static_cast<std::size_t>(b)].p,
                 nodes[static_cast<std::size_t>(c)].p) > 0.0) {
        indices.push_back(nodes[static_cast<std::size_t>(a)].id);
        indices.push_back(nodes[static_cast<std::size_t>(b)].id);
        indices.push_back(nodes[static_cast<std::size_t>(c)].id);
      }
    }
  }
  return indices;
}

bool bridge_visible(const std::vector<EarPoint>& outer, std::size_t oi,
                    const std::vector<EarPoint>& hole, std::size_t hi) {
  const EarPoint& a = outer[oi];
  const EarPoint& b = hole[hi];
  if (std::fabs(a[0] - b[0]) <= kEps && std::fabs(a[1] - b[1]) <= kEps) {
    return true;
  }
  const EarPoint mid = {0.5 * (a[0] + b[0]), 0.5 * (a[1] + b[1])};
  if (!point_in_poly(outer, mid) || point_in_poly(hole, mid)) {
    return false;
  }
  for (std::size_t e = 0; e < outer.size(); ++e) {
    const std::size_t e1 = (e + 1) % outer.size();
    if (e == oi || e1 == oi) {
      continue;
    }
    if (segments_intersect_proper(a, b, outer[e], outer[e1])) {
      return false;
    }
  }
  for (std::size_t e = 0; e < hole.size(); ++e) {
    const std::size_t e1 = (e + 1) % hole.size();
    if (e == hi || e1 == hi) {
      continue;
    }
    if (segments_intersect_proper(a, b, hole[e], hole[e1])) {
      return false;
    }
  }
  return true;
}

// Find outer vertex mutually visible from hole[hi], preferring a ray cast to the
// right from the hole's rightmost vertex (classic hole-elimination bridge).
std::size_t find_bridge_outer(const std::vector<EarPoint>& outer,
                              const std::vector<EarPoint>& hole,
                              std::size_t hi) {
  const EarPoint& hp = hole[hi];

  // Intersection of horizontal ray (hp → +∞) with outer edges; take nearest.
  double best_x = std::numeric_limits<double>::infinity();
  std::size_t edge_i = 0;
  bool hit = false;
  for (std::size_t e = 0; e < outer.size(); ++e) {
    const EarPoint& a = outer[e];
    const EarPoint& b = outer[(e + 1) % outer.size()];
    if ((a[1] > hp[1]) == (b[1] > hp[1])) {
      continue;
    }
    const double denom = b[1] - a[1];
    if (std::fabs(denom) <= kEps) {
      continue;
    }
    const double t = (hp[1] - a[1]) / denom;
    const double x = a[0] + t * (b[0] - a[0]);
    if (x >= hp[0] - kEps && x < best_x) {
      best_x = x;
      edge_i = e;
      hit = true;
    }
  }

  if (hit) {
    // Candidate reflex/outer vertex of the hit edge that can see hp.
    const std::size_t a = edge_i;
    const std::size_t b = (edge_i + 1) % outer.size();
    // Prefer the endpoint with smaller tan angle from the ray, else nearer.
    const double tan_a =
        std::fabs(outer[a][1] - hp[1]) /
        std::max(std::fabs(outer[a][0] - hp[0]), 1e-18);
    const double tan_b =
        std::fabs(outer[b][1] - hp[1]) /
        std::max(std::fabs(outer[b][0] - hp[0]), 1e-18);
    std::size_t cand = (tan_a < tan_b) ? a : b;
    if (bridge_visible(outer, cand, hole, hi)) {
      return cand;
    }
    cand = (cand == a) ? b : a;
    if (bridge_visible(outer, cand, hole, hi)) {
      return cand;
    }
  }

  std::vector<std::pair<double, std::size_t>> candidates;
  candidates.reserve(outer.size());
  for (std::size_t i = 0; i < outer.size(); ++i) {
    const double dx = outer[i][0] - hp[0];
    const double dy = outer[i][1] - hp[1];
    candidates.push_back({dx * dx + dy * dy, i});
  }
  std::sort(candidates.begin(), candidates.end());
  for (const auto& cand : candidates) {
    if (bridge_visible(outer, cand.second, hole, hi)) {
      return cand.second;
    }
  }
  return candidates.front().second;
}

// Merge holes into outer via mutually visible bridges (outer CCW, holes CW).
std::vector<EarPoint> eliminate_holes(std::vector<EarPoint> outer,
                                      std::vector<std::vector<EarPoint>> holes) {
  std::sort(holes.begin(), holes.end(),
            [](const std::vector<EarPoint>& a, const std::vector<EarPoint>& b) {
              auto rightmost_x = [](const std::vector<EarPoint>& h) {
                std::size_t ri = 0;
                for (std::size_t i = 1; i < h.size(); ++i) {
                  if (h[i][0] > h[ri][0] ||
                      (h[i][0] == h[ri][0] && h[i][1] < h[ri][1])) {
                    ri = i;
                  }
                }
                return h[ri][0];
              };
              return rightmost_x(a) > rightmost_x(b);
            });

  for (auto& hole : holes) {
    if (hole.size() < 3) {
      continue;
    }
    std::size_t hi = 0;
    for (std::size_t i = 1; i < hole.size(); ++i) {
      if (hole[i][0] > hole[hi][0] ||
          (hole[i][0] == hole[hi][0] && hole[i][1] < hole[hi][1])) {
        hi = i;
      }
    }

    const std::size_t oi = find_bridge_outer(outer, hole, hi);

    // Bridge: … → outer[oi] → hole[hi] → (around hole) → hole[hi] → outer[oi] → …
    std::vector<EarPoint> merged;
    merged.reserve(outer.size() + hole.size() + 2);
    for (std::size_t i = 0; i <= oi; ++i) {
      merged.push_back(outer[i]);
    }
    for (std::size_t k = 0; k <= hole.size(); ++k) {
      merged.push_back(hole[(hi + k) % hole.size()]);
    }
    for (std::size_t i = oi; i < outer.size(); ++i) {
      merged.push_back(outer[i]);
    }
    outer = std::move(merged);
  }
  return outer;
}

FillMesh triangulate_rings(const std::vector<Ring>& rings) {
  FillMesh mesh;
  const auto parts = group_parts(rings);
  for (const Part& part : parts) {
    const Ring& ext = rings[part.exterior];
    const auto ext_ulon = unwrap_lons(ext);
    auto outer = ring_to_ear_points(ext, ext_ulon);
    if (outer.size() < 3) {
      continue;
    }
    if (ring_area(outer) < 0.0) {
      std::reverse(outer.begin(), outer.end());
    }

    std::vector<std::vector<EarPoint>> holes;
    holes.reserve(part.holes.size());
    for (std::size_t hi : part.holes) {
      const Ring& hole = rings[hi];
      const auto hulon = unwrap_lons(hole);
      auto hole_pts = ring_to_ear_points(hole, hulon);
      if (hole_pts.size() < 3) {
        continue;
      }
      if (ring_area(hole_pts) > 0.0) {
        std::reverse(hole_pts.begin(), hole_pts.end());
      }
      holes.push_back(std::move(hole_pts));
    }

    if (!holes.empty()) {
      outer = eliminate_holes(std::move(outer), std::move(holes));
    }
    if (outer.size() < 3) {
      continue;
    }

    const auto local = earclip_simple(outer);
    if (local.size() < 3) {
      // Leave part empty if ear clipping could not finish.
      continue;
    }

    const std::uint32_t base =
        static_cast<std::uint32_t>(mesh.vertices.size());
    for (const auto& p : outer) {
      mesh.vertices.push_back({p[0], p[1]});
    }
    for (std::uint32_t idx : local) {
      mesh.indices.push_back(base + idx);
    }
  }
  return mesh;
}

void append_u16(std::vector<std::uint8_t>& out, std::uint16_t v) {
  out.push_back(static_cast<std::uint8_t>(v & 0xff));
  out.push_back(static_cast<std::uint8_t>((v >> 8) & 0xff));
}
void append_u32(std::vector<std::uint8_t>& out, std::uint32_t v) {
  out.push_back(static_cast<std::uint8_t>(v & 0xff));
  out.push_back(static_cast<std::uint8_t>((v >> 8) & 0xff));
  out.push_back(static_cast<std::uint8_t>((v >> 16) & 0xff));
  out.push_back(static_cast<std::uint8_t>((v >> 24) & 0xff));
}
void append_i32(std::vector<std::uint8_t>& out, std::int32_t v) {
  append_u32(out, static_cast<std::uint32_t>(v));
}
void append_bytes(std::vector<std::uint8_t>& out, const void* p, std::size_t n) {
  const auto* b = static_cast<const std::uint8_t*>(p);
  out.insert(out.end(), b, b + n);
}
void write_uvarint(std::vector<std::uint8_t>& out, std::uint32_t value) {
  while (value > 0x7Fu) {
    out.push_back(static_cast<std::uint8_t>((value & 0x7Fu) | 0x80u));
    value >>= 7;
  }
  out.push_back(static_cast<std::uint8_t>(value & 0x7Fu));
}
std::uint32_t zigzag_encode(std::int32_t n) {
  return (static_cast<std::uint32_t>(n) << 1) ^
         static_cast<std::uint32_t>(n >> 31);
}

std::int32_t to_e7(double deg) {
  return static_cast<std::int32_t>(std::llround(deg * static_cast<double>(kScale)));
}

void encode_mesh(std::vector<std::uint8_t>& out, const FillMesh& mesh) {
  append_u32(out, static_cast<std::uint32_t>(mesh.vertices.size()));
  if (!mesh.vertices.empty()) {
    std::int32_t lon = to_e7(mesh.vertices[0].lon);
    std::int32_t lat = to_e7(mesh.vertices[0].lat);
    append_i32(out, lon);
    append_i32(out, lat);
    for (std::size_t i = 1; i < mesh.vertices.size(); ++i) {
      const std::int32_t lon_i = to_e7(mesh.vertices[i].lon);
      const std::int32_t lat_i = to_e7(mesh.vertices[i].lat);
      write_uvarint(out, zigzag_encode(lon_i - lon));
      write_uvarint(out, zigzag_encode(lat_i - lat));
      lon = lon_i;
      lat = lat_i;
    }
  }
  append_u32(out, static_cast<std::uint32_t>(mesh.indices.size()));
  for (std::uint32_t idx : mesh.indices) {
    append_u32(out, idx);
  }
}

class ByteReader {
 public:
  ByteReader(const std::uint8_t* data, std::size_t size, std::string ctx)
      : data_(data), size_(size), ctx_(std::move(ctx)) {}
  std::size_t tell() const { return pos_; }
  std::size_t size() const { return size_; }
  void read_exact(void* out, std::size_t n) {
    if (pos_ + n > size_) {
      fail(ctx_ + ": unexpected EOF");
    }
    std::memcpy(out, data_ + pos_, n);
    pos_ += n;
  }
  template <typename T>
  T read_le() {
    alignas(T) std::uint8_t buf[sizeof(T)];
    read_exact(buf, sizeof(T));
    T v{};
    std::memcpy(&v, buf, sizeof(T));
    return v;
  }
  std::uint32_t read_uvarint() {
    std::uint32_t result = 0;
    int shift = 0;
    for (int i = 0; i < 5; ++i) {
      std::uint8_t byte = 0;
      read_exact(&byte, 1);
      result |= static_cast<std::uint32_t>(byte & 0x7Fu) << shift;
      if ((byte & 0x80u) == 0) {
        return result;
      }
      shift += 7;
    }
    fail(ctx_ + ": uvarint overflow");
  }
  std::int32_t read_zigzag() {
    const std::uint32_t n = read_uvarint();
    return static_cast<std::int32_t>((n >> 1) ^ (~(n & 1u) + 1u));
  }
  std::string read_string_u16() {
    const auto n = read_le<std::uint16_t>();
    std::string s(n, '\0');
    if (n) {
      read_exact(s.data(), n);
    }
    return s;
  }

 private:
  const std::uint8_t* data_;
  std::size_t size_;
  std::size_t pos_ = 0;
  std::string ctx_;
};

std::vector<std::uint8_t> read_file(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    fail(path + ": could not open for reading");
  }
  in.seekg(0, std::ios::end);
  const auto n = static_cast<std::size_t>(in.tellg());
  in.seekg(0, std::ios::beg);
  std::vector<std::uint8_t> bytes(n);
  if (n) {
    in.read(reinterpret_cast<char*>(bytes.data()),
            static_cast<std::streamsize>(n));
    if (!in) {
      fail(path + ": short read");
    }
  }
  return bytes;
}

void write_file(const std::filesystem::path& path,
                const std::vector<std::uint8_t>& bytes) {
  std::ofstream out(path, std::ios::binary);
  if (!out) {
    fail(path.string() + ": could not open for writing");
  }
  out.write(reinterpret_cast<const char*>(bytes.data()),
            static_cast<std::streamsize>(bytes.size()));
  if (!out) {
    fail(path.string() + ": short write");
  }
}

std::string dirname_of(const std::string& path) {
  const auto pos = path.find_last_of("/\\");
  if (pos == std::string::npos) {
    return ".";
  }
  return path.substr(0, pos);
}

std::string join_path(const std::string& dir, const std::string& rel) {
  if (dir.empty() || dir == ".") {
    return rel;
  }
  if (dir.back() == '/' || dir.back() == '\\') {
    return dir + rel;
  }
  return dir + "/" + rel;
}

std::string fill_manifest_for_lod(const std::string& data_dir, int level) {
  std::string base = data_dir;
  if (!base.empty() && base.back() != '/' && base.back() != '\\') {
    base.push_back('/');
  }
  if (level == 0) {
    return base + "fill_meshes.gsbfm";
  }
  if (level == 1 || level == 2) {
    return base + "lod" + std::to_string(level) + "/fill_meshes.gsbfm";
  }
  fail("fill mesh LOD level must be 0, 1, or 2");
}

FillMesh decode_mesh(ByteReader& r) {
  FillMesh mesh;
  const auto nverts = r.read_le<std::uint32_t>();
  mesh.vertices.resize(nverts);
  if (nverts) {
    auto lon = r.read_le<std::int32_t>();
    auto lat = r.read_le<std::int32_t>();
    mesh.vertices[0] = {lon / static_cast<double>(kScale),
                        lat / static_cast<double>(kScale)};
    for (std::uint32_t i = 1; i < nverts; ++i) {
      lon += r.read_zigzag();
      lat += r.read_zigzag();
      mesh.vertices[i] = {lon / static_cast<double>(kScale),
                          lat / static_cast<double>(kScale)};
    }
  }
  const auto nidx = r.read_le<std::uint32_t>();
  if (nidx % 3 != 0) {
    fail("fill mesh index count not divisible by 3");
  }
  mesh.indices.resize(nidx);
  for (std::uint32_t i = 0; i < nidx; ++i) {
    mesh.indices[i] = r.read_le<std::uint32_t>();
    if (mesh.indices[i] >= nverts) {
      fail("fill mesh index out of range");
    }
  }
  return mesh;
}

struct EncodedEntity {
  std::uint8_t kind = kKindAdm0;
  std::string iso;
  std::string region_id;
  std::vector<std::uint8_t> bytes;
};

}  // namespace

const FillMesh& FillMeshIndex::triangles_for(const std::string& iso) const {
  const auto it = std::lower_bound(country_keys_.begin(), country_keys_.end(), iso);
  if (it == country_keys_.end() || *it != iso) {
    return empty_;
  }
  return country_meshes_[static_cast<std::size_t>(it - country_keys_.begin())];
}

const FillMesh& FillMeshIndex::triangles_for(
    const std::string& iso, const std::string& region_id) const {
  RegionKey key{iso, region_id};
  const auto it = std::lower_bound(
      region_keys_.begin(), region_keys_.end(), key,
      [](const RegionKey& a, const RegionKey& b) {
        if (a.iso != b.iso) {
          return a.iso < b.iso;
        }
        return a.region_id < b.region_id;
      });
  if (it == region_keys_.end() || it->iso != iso || it->region_id != region_id) {
    return empty_;
  }
  return region_meshes_[static_cast<std::size_t>(it - region_keys_.begin())];
}

void write_fill_meshes(const Dataset& dataset, int level,
                       const std::string& out_manifest_path) {
  if (level < 0 || level > 2) {
    fail("write_fill_meshes level must be 0, 1, or 2");
  }

  namespace fs = std::filesystem;
  const fs::path manifest_path(out_manifest_path);
  const fs::path dir = manifest_path.parent_path().empty()
                           ? fs::path(".")
                           : manifest_path.parent_path();
  const fs::path packs_dir = dir / "fill_packs";
  fs::create_directories(packs_dir);

  std::vector<EncodedEntity> entities;
  entities.reserve(dataset.countries.size() * 8);

  std::uint64_t adm0_tris = 0;
  std::uint64_t adm1_tris = 0;

  for (const Country& c : dataset.countries) {
    FillMesh mesh = triangulate_rings(c.rings);
    if (!mesh.empty()) {
      adm0_tris += mesh.triangle_count();
      EncodedEntity ent;
      ent.kind = kKindAdm0;
      ent.iso = c.iso;
      encode_mesh(ent.bytes, mesh);
      // Prepend header fields after building body — store body only; header
      // written at pack time.
      entities.push_back(std::move(ent));
      // Stash mesh bytes; also need to prepend kind/iso in pack encoder.
      // Re-encode with full record below via storing mesh temporarily differently.
    }
    for (const Region& region : c.regions) {
      FillMesh rmesh = triangulate_rings(region.rings);
      if (rmesh.empty()) {
        continue;
      }
      adm1_tris += rmesh.triangle_count();
      EncodedEntity ent;
      ent.kind = kKindAdm1;
      ent.iso = c.iso;
      ent.region_id = region.id;
      encode_mesh(ent.bytes, rmesh);
      entities.push_back(std::move(ent));
    }
  }

  // Rebuild entity records with headers for packing.
  // entities already have kind/iso/region_id + mesh payload in bytes.

  auto encode_record = [](const EncodedEntity& ent) {
    std::vector<std::uint8_t> rec;
    rec.push_back(ent.kind);
    rec.push_back(0);
    rec.push_back(0);
    rec.push_back(0);
    if (ent.iso.size() != 3) {
      fail("bad iso");
    }
    append_bytes(rec, ent.iso.data(), 3);
    rec.push_back(0);
    if (ent.kind == kKindAdm1) {
      if (ent.region_id.size() > 65535) {
        fail("region id too long");
      }
      append_u16(rec, static_cast<std::uint16_t>(ent.region_id.size()));
      rec.insert(rec.end(), ent.region_id.begin(), ent.region_id.end());
    }
    rec.insert(rec.end(), ent.bytes.begin(), ent.bytes.end());
    return rec;
  };

  std::vector<std::string> pack_rels;
  std::vector<std::uint8_t> batch;
  std::uint32_t batch_count = 0;
  auto flush = [&]() {
    if (batch_count == 0) {
      return;
    }
    std::vector<std::uint8_t> pack;
    pack.reserve(16 + batch.size());
    append_bytes(pack, kMagic, 4);
    append_u16(pack, kVersion);
    append_u16(pack, 0);
    append_u32(pack, batch_count);
    pack.insert(pack.end(), batch.begin(), batch.end());
    char name[64];
    std::snprintf(name, sizeof(name), "fill_%03zu.gsbf", pack_rels.size());
    write_file(packs_dir / name, pack);
    pack_rels.push_back(std::string("fill_packs/") + name);
    batch.clear();
    batch_count = 0;
  };

  for (const EncodedEntity& ent : entities) {
    auto rec = encode_record(ent);
    if (batch_count > 0 && batch.size() + rec.size() > kMaxPackBytes) {
      flush();
    }
    batch.insert(batch.end(), rec.begin(), rec.end());
    ++batch_count;
  }
  flush();

  std::ofstream man(manifest_path);
  if (!man) {
    fail(manifest_path.string() + ": could not write manifest");
  }
  man << "GSBFILLMANIFEST 1\n";
  man << "snapshot " << dataset.snapshot << '\n';
  man << "level " << level << '\n';
  man << "adm0_meshes " << std::count_if(entities.begin(), entities.end(),
                                         [](const EncodedEntity& e) {
                                           return e.kind == kKindAdm0;
                                         })
      << '\n';
  man << "adm1_meshes " << std::count_if(entities.begin(), entities.end(),
                                         [](const EncodedEntity& e) {
                                           return e.kind == kKindAdm1;
                                         })
      << '\n';
  man << "adm0_triangles " << adm0_tris << '\n';
  man << "adm1_triangles " << adm1_tris << '\n';
  man << "packs " << pack_rels.size() << '\n';
  for (const auto& rel : pack_rels) {
    man << "pack " << rel << '\n';
  }
}

FillMeshIndex FillMeshIndex::load(const std::string& manifest_path) {
  std::ifstream in(manifest_path);
  if (!in) {
    fail(manifest_path + ": could not open fill manifest");
  }
  std::string line;
  if (!std::getline(in, line) || line != "GSBFILLMANIFEST 1") {
    fail(manifest_path + ": bad fill manifest header");
  }

  FillMeshIndex idx;
  std::vector<std::string> packs;
  const std::string base = dirname_of(manifest_path);
  while (std::getline(in, line)) {
    if (line.empty()) {
      continue;
    }
    std::istringstream iss(line);
    std::string key;
    iss >> key;
    if (key == "snapshot") {
      iss >> idx.snapshot_;
    } else if (key == "level") {
      iss >> idx.level_;
    } else if (key == "adm0_meshes" || key == "adm1_meshes" ||
               key == "adm0_triangles" || key == "adm1_triangles") {
      std::uint64_t ignore = 0;
      iss >> ignore;
      (void)ignore;
    } else if (key == "packs") {
      std::uint32_t n = 0;
      iss >> n;
      packs.reserve(n);
    } else if (key == "pack") {
      std::string rel;
      iss >> rel;
      packs.push_back(join_path(base, rel));
    } else {
      fail(manifest_path + ": unknown key " + key);
    }
  }
  if (packs.empty()) {
    fail(manifest_path + ": no fill packs");
  }

  struct CountryEntry {
    std::string iso;
    FillMesh mesh;
  };
  struct RegionEntry {
    std::string iso;
    std::string region_id;
    FillMesh mesh;
  };
  std::vector<CountryEntry> countries;
  std::vector<RegionEntry> regions;

  for (const auto& pack_path : packs) {
    const auto bytes = read_file(pack_path);
    ByteReader r(bytes.data(), bytes.size(), pack_path);
    char magic[4];
    r.read_exact(magic, 4);
    if (std::memcmp(magic, kMagic, 4) != 0) {
      fail(pack_path + ": bad magic");
    }
    const auto version = r.read_le<std::uint16_t>();
    (void)r.read_le<std::uint16_t>();
    if (version != kVersion) {
      fail(pack_path + ": bad version");
    }
    const auto n = r.read_le<std::uint32_t>();
    for (std::uint32_t i = 0; i < n; ++i) {
      const auto kind = r.read_le<std::uint8_t>();
      std::uint8_t pad[3];
      r.read_exact(pad, 3);
      char iso[3];
      r.read_exact(iso, 3);
      std::uint8_t ipad = 0;
      r.read_exact(&ipad, 1);
      std::string iso_s(iso, 3);
      if (kind == kKindAdm0) {
        CountryEntry e;
        e.iso = iso_s;
        e.mesh = decode_mesh(r);
        countries.push_back(std::move(e));
      } else if (kind == kKindAdm1) {
        RegionEntry e;
        e.iso = iso_s;
        e.region_id = r.read_string_u16();
        e.mesh = decode_mesh(r);
        regions.push_back(std::move(e));
      } else {
        fail(pack_path + ": bad entity kind");
      }
    }
    if (r.tell() != r.size()) {
      fail(pack_path + ": trailing bytes");
    }
  }

  std::sort(countries.begin(), countries.end(),
            [](const CountryEntry& a, const CountryEntry& b) {
              return a.iso < b.iso;
            });
  std::sort(regions.begin(), regions.end(),
            [](const RegionEntry& a, const RegionEntry& b) {
              if (a.iso != b.iso) {
                return a.iso < b.iso;
              }
              return a.region_id < b.region_id;
            });

  idx.country_keys_.reserve(countries.size());
  idx.country_meshes_.reserve(countries.size());
  for (auto& e : countries) {
    idx.country_keys_.push_back(std::move(e.iso));
    idx.country_meshes_.push_back(std::move(e.mesh));
  }
  idx.region_keys_.reserve(regions.size());
  idx.region_meshes_.reserve(regions.size());
  for (auto& e : regions) {
    idx.region_keys_.push_back({std::move(e.iso), std::move(e.region_id)});
    idx.region_meshes_.push_back(std::move(e.mesh));
  }
  return idx;
}

FillMeshIndex FillMeshIndex::load_lod(const std::string& data_dir, int level) {
  return load(fill_manifest_for_lod(data_dir, level));
}

}  // namespace gsg::borders
