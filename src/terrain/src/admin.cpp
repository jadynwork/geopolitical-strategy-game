#include "gsg/terrain/admin.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <utility>

namespace gsg::terrain {

namespace {

// Planar polygons in (lon, lat) degrees. A sector frame spans well under a
// degree, so the planar approximation is fine for clipping and areas.
struct P {
  double x;
  double y;
};
using Poly = std::vector<P>;

constexpr int k_bucket_deg = 2;
constexpr int k_bucket_cols = 360 / k_bucket_deg;
constexpr int k_bucket_rows = 180 / k_bucket_deg;

int bucket_col(double lon) {
  return std::clamp(static_cast<int>(std::floor((lon + 180.0) / k_bucket_deg)), 0,
                    k_bucket_cols - 1);
}
int bucket_row(double lat) {
  return std::clamp(static_cast<int>(std::floor((lat + 90.0) / k_bucket_deg)), 0,
                    k_bucket_rows - 1);
}

double signed_area(const Poly& p) {
  double a = 0.0;
  for (std::size_t i = 0, n = p.size(); i < n; ++i) {
    const P& u = p[i];
    const P& v = p[(i + 1) % n];
    a += u.x * v.y - v.x * u.y;
  }
  return a * 0.5;
}

// Sutherland-Hodgman: clip any polygon by a convex counter-clockwise one.
// A subject that falls apart into several pieces comes back joined by
// zero-width bridges along the clip edges; those lie on sector borders,
// which are drawn anyway.
Poly clip_convex(const Poly& subject, const Poly& clip) {
  Poly out = subject;
  for (std::size_t e = 0, ne = clip.size(); e < ne && !out.empty(); ++e) {
    const P a = clip[e];
    const P b = clip[(e + 1) % ne];
    auto side = [&](const P& p) { return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x); };
    Poly in = std::move(out);
    out.clear();
    for (std::size_t i = 0, n = in.size(); i < n; ++i) {
      const P cur = in[i];
      const P prev = in[(i + n - 1) % n];
      const double sc = side(cur);
      const double sp = side(prev);
      if (sc >= 0.0) {
        if (sp < 0.0) {
          const double t = sp / (sp - sc);
          out.push_back({prev.x + (cur.x - prev.x) * t, prev.y + (cur.y - prev.y) * t});
        }
        out.push_back(cur);
      } else if (sp >= 0.0) {
        const double t = sp / (sp - sc);
        out.push_back({prev.x + (cur.x - prev.x) * t, prev.y + (cur.y - prev.y) * t});
      }
    }
  }
  return out;
}

bool inside(const Poly& p, double x, double y) {
  bool in = false;
  for (std::size_t i = 0, j = p.size() - 1; i < p.size(); j = i++) {
    if ((p[i].y > y) != (p[j].y > y) &&
        x < (p[j].x - p[i].x) * (y - p[i].y) / (p[j].y - p[i].y) + p[i].x) {
      in = !in;
    }
  }
  return in;
}

// A point inside the polygon, as central as cheaply possible: the centroid
// when it is inside, else the inside grid sample nearest to it.
P label_point(const Poly& p) {
  const double a = signed_area(p);
  double cx = 0.0;
  double cy = 0.0;
  if (std::abs(a) > 1e-12) {
    for (std::size_t i = 0, n = p.size(); i < n; ++i) {
      const P& u = p[i];
      const P& v = p[(i + 1) % n];
      const double k = u.x * v.y - v.x * u.y;
      cx += (u.x + v.x) * k;
      cy += (u.y + v.y) * k;
    }
    cx /= 6.0 * a;
    cy /= 6.0 * a;
  } else {
    for (const P& q : p) {
      cx += q.x;
      cy += q.y;
    }
    cx /= static_cast<double>(p.size());
    cy /= static_cast<double>(p.size());
  }
  if (inside(p, cx, cy)) {
    return {cx, cy};
  }
  double w = 1e9, s = 1e9, e = -1e9, n = -1e9;
  for (const P& q : p) {
    w = std::min(w, q.x);
    e = std::max(e, q.x);
    s = std::min(s, q.y);
    n = std::max(n, q.y);
  }
  P best{cx, cy};
  double best_d = std::numeric_limits<double>::max();
  const int k = 15;
  for (int j = 0; j < k; ++j) {
    for (int i = 0; i < k; ++i) {
      const double x = w + (e - w) * (i + 0.5) / k;
      const double y = s + (n - s) * (j + 0.5) / k;
      if (!inside(p, x, y)) {
        continue;
      }
      const double d = (x - cx) * (x - cx) + (y - cy) * (y - cy);
      if (d < best_d) {
        best_d = d;
        best = {x, y};
      }
    }
  }
  return best;
}

Poly to_poly(const std::vector<LatLon>& ring) {
  Poly p;
  p.reserve(ring.size());
  for (const LatLon& q : ring) {
    p.push_back({q.lon, q.lat});
  }
  if (p.size() > 2 && std::abs(p.front().x - p.back().x) < 1e-12 &&
      std::abs(p.front().y - p.back().y) < 1e-12) {
    p.pop_back();
  }
  if (signed_area(p) < 0.0) {
    std::reverse(p.begin(), p.end());
  }
  return p;
}

// A polygon with holes (a lake or lagoon cut out of a province).
struct Shape {
  Poly outer;
  std::vector<Poly> holes;
};

bool inside(const Shape& sh, double x, double y) {
  if (sh.outer.size() < 3 || !inside(sh.outer, x, y)) {
    return false;
  }
  for (const Poly& h : sh.holes) {
    if (h.size() >= 3 && inside(h, x, y)) {
      return false;
    }
  }
  return true;
}

double area(const Shape& sh) {
  double a = std::abs(signed_area(sh.outer));
  for (const Poly& h : sh.holes) {
    a -= std::abs(signed_area(h));
  }
  return std::max(a, 0.0);
}

Shape clip_convex(const Shape& sh, const Poly& clip) {
  Shape out;
  out.outer = clip_convex(sh.outer, clip);
  if (out.outer.size() < 3) {
    out.outer.clear();
    return out;
  }
  for (const Poly& h : sh.holes) {
    Poly c = clip_convex(h, clip);
    if (c.size() >= 3) {
      out.holes.push_back(std::move(c));
    }
  }
  return out;
}

P label_point(const Shape& sh) {
  const P c = label_point(sh.outer);
  if (sh.holes.empty() || inside(sh, c.x, c.y)) {
    return c;
  }
  double w = 1e9, s = 1e9, e = -1e9, n = -1e9;
  for (const P& q : sh.outer) {
    w = std::min(w, q.x);
    e = std::max(e, q.x);
    s = std::min(s, q.y);
    n = std::max(n, q.y);
  }
  P best = c;
  double best_d = std::numeric_limits<double>::max();
  const int k = 24;
  for (int j = 0; j < k; ++j) {
    for (int i = 0; i < k; ++i) {
      const double x = w + (e - w) * (i + 0.5) / k;
      const double y = s + (n - s) * (j + 0.5) / k;
      if (!inside(sh, x, y)) {
        continue;
      }
      const double d = (x - c.x) * (x - c.x) + (y - c.y) * (y - c.y);
      if (d < best_d) {
        best_d = d;
        best = {x, y};
      }
    }
  }
  return best;
}

}  // namespace

void AdminSet::add(std::string name, std::string country,
                   const std::vector<std::vector<LatLon>>& rings, double min_step_deg) {
  AdminArea a;
  a.name = std::move(name);
  a.country = std::move(country);
  a.west = 1e9;
  a.south = 1e9;
  a.east = -1e9;
  a.north = -1e9;
  for (const auto& ring : rings) {
    std::vector<LatLon> thin;
    for (const LatLon& p : ring) {
      if (!thin.empty() && std::abs(p.lat - thin.back().lat) < min_step_deg &&
          std::abs(p.lon - thin.back().lon) < min_step_deg) {
        continue;
      }
      thin.push_back(p);
      a.west = std::min(a.west, p.lon);
      a.east = std::max(a.east, p.lon);
      a.south = std::min(a.south, p.lat);
      a.north = std::max(a.north, p.lat);
    }
    if (thin.size() >= 3) {
      thin.shrink_to_fit();
      a.rings.push_back(std::move(thin));
    }
  }
  if (!a.rings.empty()) {
    areas_.push_back(std::move(a));
  }
}

void AdminSet::finish() {
  buckets_.assign(static_cast<std::size_t>(k_bucket_cols) * k_bucket_rows, {});
  for (std::uint32_t i = 0; i < areas_.size(); ++i) {
    const AdminArea& a = areas_[i];
    // Areas spanning the dateline (box wider than half the world) go
    // everywhere along their rows; rare and cheap.
    const bool wraps = a.east - a.west > 180.0;
    const int c0 = wraps ? 0 : bucket_col(a.west);
    const int c1 = wraps ? k_bucket_cols - 1 : bucket_col(a.east);
    for (int r = bucket_row(a.south); r <= bucket_row(a.north); ++r) {
      for (int c = c0; c <= c1; ++c) {
        buckets_[static_cast<std::size_t>(r) * k_bucket_cols + c].push_back(i);
      }
    }
  }
}

void AdminSet::query(double west, double south, double east, double north,
                     std::vector<std::uint32_t>& out) const {
  out.clear();
  if (buckets_.empty()) {
    return;
  }
  for (int r = bucket_row(south); r <= bucket_row(north); ++r) {
    for (int c = bucket_col(west); c <= bucket_col(east); ++c) {
      for (std::uint32_t i : buckets_[static_cast<std::size_t>(r) * k_bucket_cols + c]) {
        const AdminArea& a = areas_[i];
        if (a.east >= west && a.west <= east && a.north >= south && a.south <= north) {
          out.push_back(i);
        }
      }
    }
  }
  std::sort(out.begin(), out.end());
  out.erase(std::unique(out.begin(), out.end()), out.end());
}

void fit_sectors_to_admin(Theater& theater, const AdminSet& admin) {
  theater.admin_edges.clear();
  theater.areas.clear();
  if (theater.sectors.empty() || admin.empty()) {
    return;
  }
  // The sector frame: the box around every sector ring.
  double w = 1e9, s = 1e9, e = -1e9, n = -1e9;
  for (const Sector& sec : theater.sectors) {
    for (const LatLon& p : sec.ring) {
      w = std::min(w, p.lon);
      e = std::max(e, p.lon);
      s = std::min(s, p.lat);
      n = std::max(n, p.lat);
    }
  }
  const Poly frame = {{w, s}, {e, s}, {e, n}, {w, n}};
  const double frame_area = (e - w) * (n - s);

  // Each area's part of the frame.
  struct Part {
    std::uint32_t area;
    Shape poly;
    double size;
  };
  std::vector<Part> parts;
  std::vector<std::uint32_t> ids;
  admin.query(w, s, e, n, ids);
  for (std::uint32_t id : ids) {
    // A ring nested in an odd number of the area's other rings is a hole
    // (a lake or lagoon), and belongs to the ring around it.
    std::vector<Poly> rings;
    for (const auto& ring : admin.at(id).rings) {
      rings.push_back(to_poly(ring));
    }
    std::vector<int> depth(rings.size(), 0);
    for (std::size_t i = 0; i < rings.size(); ++i) {
      for (std::size_t j = 0; j < rings.size() && rings[i].size() >= 3; ++j) {
        if (i != j && rings[j].size() >= 3 && inside(rings[j], rings[i][0].x, rings[i][0].y)) {
          depth[i] += 1;
        }
      }
    }
    for (std::size_t i = 0; i < rings.size(); ++i) {
      if (depth[i] % 2 != 0 || rings[i].size() < 3) {
        continue;
      }
      Shape sh;
      sh.outer = rings[i];
      for (std::size_t j = 0; j < rings.size(); ++j) {
        if (depth[j] == depth[i] + 1 && rings[j].size() >= 3 &&
            inside(rings[i], rings[j][0].x, rings[j][0].y)) {
          sh.holes.push_back(rings[j]);
        }
      }
      Shape c = clip_convex(sh, frame);
      if (c.outer.size() < 3) {
        continue;
      }
      const double a = area(c);
      if (a > frame_area * 1e-4) {
        parts.push_back({id, std::move(c), a});
      }
    }
  }
  if (parts.empty()) {
    return;
  }

  // Border edges: area outlines inside the frame (not along its sides).
  const double eps = (e - w) * 1e-6;
  auto on_frame = [&](const P& a, const P& b) {
    return (std::abs(a.x - w) < eps && std::abs(b.x - w) < eps) ||
           (std::abs(a.x - e) < eps && std::abs(b.x - e) < eps) ||
           (std::abs(a.y - s) < eps && std::abs(b.y - s) < eps) ||
           (std::abs(a.y - n) < eps && std::abs(b.y - n) < eps);
  };
  auto add_edges = [&](const Poly& p) {
    for (std::size_t i = 0; i < p.size(); ++i) {
      const P& a = p[i];
      const P& b = p[(i + 1) % p.size()];
      if (on_frame(a, b) || (std::abs(a.x - b.x) < 1e-12 && std::abs(a.y - b.y) < 1e-12)) {
        continue;
      }
      theater.admin_edges.push_back({LatLon{a.y, a.x}, LatLon{b.y, b.x}});
    }
  };
  for (const Part& part : parts) {
    add_edges(part.poly.outer);
    for (const Poly& h : part.poly.holes) {
      add_edges(h);
    }
  }

  // Area names, at the biggest part of each area that fills enough of the
  // frame to carry a label.
  {
    std::vector<std::pair<double, std::size_t>> best(admin.size(), {0.0, 0});
    std::vector<double> total(admin.size(), 0.0);
    for (std::size_t i = 0; i < parts.size(); ++i) {
      total[parts[i].area] += parts[i].size;
      if (parts[i].size > best[parts[i].area].first) {
        best[parts[i].area] = {parts[i].size, i};
      }
    }
    for (std::uint32_t id : ids) {
      if (total[id] < frame_area * 0.05 || best[id].first <= 0.0) {
        continue;
      }
      const P c = label_point(parts[best[id].second].poly);
      theater.areas.push_back({admin.at(id).name, LatLon{c.y, c.x}});
    }
  }

  // Sectors per area: each area is split among the sector sites that fall
  // inside it (Voronoi within the area), so pieces follow the area's shape
  // and there are no slivers. An area part with no site gets one of its own.
  // Distances use x = lon * cos(lat) so cells are not stretched.
  const double k = std::cos((s + n) * 0.5 * 3.14159265358979323846 / 180.0);
  auto sx = [&](const P& p) { return P{p.x * k, p.y}; };
  struct Site {
    P at;  // scaled
    std::string name;
    std::string subtitle;
    int part = -1;
    int comp = -1;  // body of water, for sea sites
  };
  std::vector<Site> sites;
  for (const Sector& sec : theater.sectors) {
    sites.push_back({sx({sec.label.lon, sec.label.lat}), sec.name, sec.subtitle, -1});
  }
  const std::size_t n_orig = sites.size();
  auto scale_poly = [&](const Poly& p) {
    Poly q;
    q.reserve(p.size());
    for (const P& v : p) {
      q.push_back(sx(v));
    }
    return q;
  };
  std::vector<Shape> scaled_parts;
  for (const Part& part : parts) {
    Shape q;
    q.outer = scale_poly(part.poly.outer);
    for (const Poly& h : part.poly.holes) {
      q.holes.push_back(scale_poly(h));
    }
    scaled_parts.push_back(std::move(q));
  }
  for (std::size_t si = 0; si < n_orig; ++si) {
    for (std::size_t pi = 0; pi < parts.size(); ++pi) {
      if (inside(scaled_parts[pi], sites[si].at.x, sites[si].at.y)) {
        sites[si].part = static_cast<int>(pi);
        break;
      }
    }
  }
  std::map<std::string, int> extra;
  for (std::size_t pi = 0; pi < parts.size(); ++pi) {
    bool has = false;
    for (const Site& st : sites) {
      has = has || st.part == static_cast<int>(pi);
    }
    if (has || parts[pi].size < frame_area * 0.004) {
      continue;
    }
    // Name it after the nearest original sector: "C-3b".
    const P c = label_point(scaled_parts[pi]);
    std::size_t near = 0;
    double best_d = 1e18;
    for (std::size_t si = 0; si < n_orig; ++si) {
      const double d = std::hypot(sites[si].at.x - c.x, sites[si].at.y - c.y);
      if (d < best_d) {
        best_d = d;
        near = si;
      }
    }
    const int nth = ++extra[sites[near].name];
    sites.push_back({c, sites[near].name + static_cast<char>('a' + std::min(nth, 25)),
                     sites[near].subtitle, static_cast<int>(pi)});
  }

  // Keep the side of the bisector nearer `a` (scaled coordinates).
  auto clip_half = [](const Poly& poly, const P& a, const P& b) {
    const double nx = b.x - a.x;
    const double ny = b.y - a.y;
    const double c = (b.x * b.x + b.y * b.y - a.x * a.x - a.y * a.y) * 0.5;
    Poly out;
    for (std::size_t i = 0, m = poly.size(); i < m; ++i) {
      const P cur = poly[i];
      const P prev = poly[(i + m - 1) % m];
      const double dc = c - (nx * cur.x + ny * cur.y);
      const double dp = c - (nx * prev.x + ny * prev.y);
      if (dc >= 0.0) {
        if (dp < 0.0) {
          const double t = dp / (dp - dc);
          out.push_back({prev.x + (cur.x - prev.x) * t, prev.y + (cur.y - prev.y) * t});
        }
        out.push_back(cur);
      } else if (dp >= 0.0) {
        const double t = dp / (dp - dc);
        out.push_back({prev.x + (cur.x - prev.x) * t, prev.y + (cur.y - prev.y) * t});
      }
    }
    return out;
  };
  const Poly frame_s = {sx({w, s}), sx({e, s}), sx({e, n}), sx({w, n})};
  auto unscale = [&](const P& p) { return LatLon{p.y, p.x / k}; };

  // Water raster over the frame (scaled coordinates). Each separate body of
  // water (open sea, a lagoon, a lake) gets its own sectors, and sea sector
  // lines stop at the coast.
  constexpr int k_grid = 400;
  const double gx0 = w * k;
  const double gy0 = s;
  const double gdx = (e - w) * k / k_grid;
  const double gdy = (n - s) / k_grid;
  std::vector<std::uint8_t> land(static_cast<std::size_t>(k_grid) * k_grid, 0);
  {
    std::vector<double> xs;
    for (int j = 0; j < k_grid; ++j) {
      const double y = gy0 + (j + 0.5) * gdy;
      for (const Shape& sh : scaled_parts) {
        xs.clear();
        auto cross = [&](const Poly& q) {
          for (std::size_t i = 0, m = q.size(); i < m; ++i) {
            const P& a = q[i];
            const P& b = q[(i + 1) % m];
            if ((a.y > y) != (b.y > y)) {
              xs.push_back(a.x + (y - a.y) / (b.y - a.y) * (b.x - a.x));
            }
          }
        };
        cross(sh.outer);
        for (const Poly& h : sh.holes) {
          cross(h);
        }
        std::sort(xs.begin(), xs.end());
        for (std::size_t i = 0; i + 1 < xs.size(); i += 2) {
          const int i0 = std::max(0, static_cast<int>(std::ceil((xs[i] - gx0) / gdx - 0.5)));
          const int i1 =
              std::min(k_grid - 1, static_cast<int>(std::floor((xs[i + 1] - gx0) / gdx - 0.5)));
          for (int ii = i0; ii <= i1; ++ii) {
            land[static_cast<std::size_t>(j) * k_grid + ii] = 1;
          }
        }
      }
    }
  }
  const int n_cells = k_grid * k_grid;
  // Bodies of water are told apart on the water well away from land, so a
  // lagoon joined to the sea by a narrow canal still counts as its own.
  std::vector<std::uint8_t> core(static_cast<std::size_t>(n_cells), 0);
  {
    constexpr int k_far = 4;  // cells from land
    std::vector<int> dist(static_cast<std::size_t>(n_cells), 0);
    for (int c = 0; c < n_cells; ++c) {
      dist[c] = land[c] != 0 ? 0 : 1 << 20;
    }
    for (int j = 0; j < k_grid; ++j) {
      for (int i = 0; i < k_grid; ++i) {
        int& d = dist[j * k_grid + i];
        if (i > 0) {
          d = std::min(d, dist[j * k_grid + i - 1] + 1);
        }
        if (j > 0) {
          d = std::min(d, dist[(j - 1) * k_grid + i] + 1);
        }
      }
    }
    for (int j = k_grid - 1; j >= 0; --j) {
      for (int i = k_grid - 1; i >= 0; --i) {
        int& d = dist[j * k_grid + i];
        if (i + 1 < k_grid) {
          d = std::min(d, dist[j * k_grid + i + 1] + 1);
        }
        if (j + 1 < k_grid) {
          d = std::min(d, dist[(j + 1) * k_grid + i] + 1);
        }
      }
    }
    for (int c = 0; c < n_cells; ++c) {
      core[c] = dist[c] > k_far ? 1 : 0;
    }
  }
  std::vector<int> comp(static_cast<std::size_t>(n_cells), -1);
  std::vector<int> comp_size;
  std::vector<P> comp_mean;
  {
    std::vector<int> stack;
    for (int c0 = 0; c0 < n_cells; ++c0) {
      if (core[c0] == 0 || comp[c0] >= 0) {
        continue;
      }
      const int id = static_cast<int>(comp_size.size());
      comp_size.push_back(0);
      comp_mean.push_back({0.0, 0.0});
      comp[c0] = id;
      stack.push_back(c0);
      while (!stack.empty()) {
        const int c = stack.back();
        stack.pop_back();
        const int ci = c % k_grid;
        const int cj = c / k_grid;
        comp_size[id] += 1;
        comp_mean[id].x += ci;
        comp_mean[id].y += cj;
        auto push = [&](int ii, int jj) {
          if (ii < 0 || jj < 0 || ii >= k_grid || jj >= k_grid) {
            return;
          }
          const int d = jj * k_grid + ii;
          if (core[d] != 0 && comp[d] < 0) {
            comp[d] = id;
            stack.push_back(d);
          }
        };
        push(ci - 1, cj);
        push(ci + 1, cj);
        push(ci, cj - 1);
        push(ci, cj + 1);
      }
      comp_mean[id].x /= comp_size[id];
      comp_mean[id].y /= comp_size[id];
    }
    // The water near the shore joins the nearest body (grown outwards).
    std::vector<int> front;
    for (int c = 0; c < n_cells; ++c) {
      if (comp[c] >= 0) {
        front.push_back(c);
      }
    }
    std::vector<int> next;
    while (!front.empty()) {
      next.clear();
      for (int c : front) {
        const int ci = c % k_grid;
        const int cj = c / k_grid;
        const int nb[4][2] = {{ci - 1, cj}, {ci + 1, cj}, {ci, cj - 1}, {ci, cj + 1}};
        for (const auto& q : nb) {
          if (q[0] < 0 || q[1] < 0 || q[0] >= k_grid || q[1] >= k_grid) {
            continue;
          }
          const int d = q[1] * k_grid + q[0];
          if (land[d] == 0 && comp[d] < 0) {
            comp[d] = comp[c];
            comp_size[static_cast<std::size_t>(comp[c])] += 1;
            next.push_back(d);
          }
        }
      }
      front.swap(next);
    }
  }
  auto cell_index = [&](const P& p) {
    const int ii = std::clamp(static_cast<int>(std::floor((p.x - gx0) / gdx)), 0, k_grid - 1);
    const int jj = std::clamp(static_cast<int>(std::floor((p.y - gy0) / gdy)), 0, k_grid - 1);
    return jj * k_grid + ii;
  };
  auto cell_center = [&](int c) {
    return P{gx0 + (c % k_grid + 0.5) * gdx, gy0 + (c / k_grid + 0.5) * gdy};
  };
  // Nearest cell of `id` (any water when id < 0) to a scaled point.
  auto nearest_water = [&](const P& p, int id) {
    int best = -1;
    double best_d = 1e18;
    for (int c = 0; c < n_cells; ++c) {
      if (comp[c] < 0 || (id >= 0 && comp[c] != id)) {
        continue;
      }
      const P q = cell_center(c);
      const double d = (q.x - p.x) * (q.x - p.x) + (q.y - p.y) * (q.y - p.y);
      if (d < best_d) {
        best_d = d;
        best = c;
      }
    }
    return best;
  };
  for (Site& st : sites) {
    if (st.part != -1) {
      continue;
    }
    int c = cell_index(st.at);
    if (comp[c] < 0) {
      c = nearest_water(st.at, -1);
    }
    st.comp = c < 0 ? -1 : comp[c];
  }
  // A body of water big enough for a sector but without a site gets one.
  for (int id = 0; id < static_cast<int>(comp_size.size()); ++id) {
    bool has = false;
    for (const Site& st : sites) {
      has = has || (st.part == -1 && st.comp == id);
    }
    if (has || comp_size[id] < n_cells * 0.004) {
      continue;
    }
    const P mean = cell_center(static_cast<int>(std::lround(comp_mean[id].y)) * k_grid +
                               static_cast<int>(std::lround(comp_mean[id].x)));
    const int c = nearest_water(mean, id);
    if (c < 0) {
      continue;
    }
    const P at = cell_center(c);
    std::size_t near = 0;
    double best_d = 1e18;
    for (std::size_t si = 0; si < n_orig; ++si) {
      const double d = std::hypot(sites[si].at.x - at.x, sites[si].at.y - at.y);
      if (d < best_d) {
        best_d = d;
        near = si;
      }
    }
    const int nth = ++extra[sites[near].name];
    Site st{at, sites[near].name + static_cast<char>('a' + std::min(nth, 25)),
            sites[near].subtitle, -1};
    st.comp = id;
    sites.push_back(std::move(st));
  }

  // Voronoi cell among the sites of the same land part or body of water.
  constexpr int k_dropped = -2;
  auto cell_of = [&](std::size_t si) {
    Poly cell = frame_s;
    for (std::size_t oi = 0; oi < sites.size() && cell.size() >= 3; ++oi) {
      if (oi != si && sites[oi].part == sites[si].part && sites[oi].comp == sites[si].comp) {
        cell = clip_half(cell, sites[si].at, sites[oi].at);
      }
    }
    return cell;
  };
  // Which sea site owns each water cell (the same Voronoi, rasterized).
  std::vector<int> owner;
  std::vector<int> owned;
  auto sea_owner = [&]() {
    owner.assign(static_cast<std::size_t>(n_cells), -1);
    owned.assign(sites.size(), 0);
    std::vector<std::vector<std::size_t>> by_comp(comp_size.size());
    for (std::size_t si = 0; si < sites.size(); ++si) {
      if (sites[si].part == -1 && sites[si].comp >= 0) {
        by_comp[static_cast<std::size_t>(sites[si].comp)].push_back(si);
      }
    }
    for (int c = 0; c < n_cells; ++c) {
      if (comp[c] < 0) {
        continue;
      }
      const auto& list = by_comp[static_cast<std::size_t>(comp[c])];
      const P p = cell_center(c);
      double best_d = 1e18;
      for (std::size_t si : list) {
        const double d = (sites[si].at.x - p.x) * (sites[si].at.x - p.x) +
                         (sites[si].at.y - p.y) * (sites[si].at.y - p.y);
        if (d < best_d) {
          best_d = d;
          owner[c] = static_cast<int>(si);
        }
      }
      if (owner[c] >= 0) {
        owned[static_cast<std::size_t>(owner[c])] += 1;
      }
    }
  };
  // A site whose share of its area or water is only a corner (much smaller
  // than a normal sector) is dropped so its neighbours there take the
  // ground; this avoids crowded labels and slivers along borders.
  {
    const double typical = frame_area * k / static_cast<double>(std::max<std::size_t>(n_orig, 1));
    for (int guard = 0; guard < 64; ++guard) {
      std::map<std::pair<int, int>, int> count;
      for (const Site& st : sites) {
        count[{st.part, st.comp}] += 1;
      }
      sea_owner();
      double worst = typical * 0.3;
      std::size_t drop = sites.size();
      for (std::size_t si = 0; si < sites.size(); ++si) {
        const Site& st = sites[si];
        if (st.part == k_dropped || count[{st.part, st.comp}] < 2) {
          continue;
        }
        double a = 0.0;
        if (st.part >= 0) {
          const Poly cell = cell_of(si);
          a = cell.size() < 3
                  ? 0.0
                  : area(clip_convex(scaled_parts[static_cast<std::size_t>(st.part)], cell));
        } else {
          a = owned[si] * gdx * gdy;
        }
        if (a < worst) {
          worst = a;
          drop = si;
        }
      }
      if (drop == sites.size()) {
        break;
      }
      sites[drop].part = k_dropped;
    }
    sea_owner();
  }

  std::vector<Sector> out;
  out.reserve(sites.size());
  for (std::size_t si = 0; si < sites.size(); ++si) {
    const Site& st = sites[si];
    if (st.part == k_dropped || (st.part < 0 && (st.comp < 0 || owned[si] == 0))) {
      continue;
    }
    const Poly cell = cell_of(si);
    if (cell.size() < 3) {
      continue;
    }
    Sector sec;
    sec.name = st.name;
    sec.subtitle = st.subtitle;
    sec.fitted = true;
    sec.sea = st.part < 0;
    if (st.part >= 0) {
      const Shape& part = scaled_parts[static_cast<std::size_t>(st.part)];
      const Shape piece = clip_convex(part, cell);
      if (piece.outer.size() < 3 || area(piece) < 1e-12) {
        continue;
      }
      // Clipping a ragged outline by a convex cell joins its pieces with
      // bridges along the cell edges, sometimes in line with a real edge.
      // An edge is drawn where the area lies on exactly one side of it,
      // checked along its length.
      const double seg = std::min(gdx, gdy) * 2.0;
      auto add_outline = [&](const Poly& ring) {
        for (std::size_t i = 0; i < ring.size(); ++i) {
          const P a = ring[i];
          const P b = ring[(i + 1) % ring.size()];
          const double len = std::hypot(b.x - a.x, b.y - a.y);
          if (len < 1e-12) {
            continue;
          }
          const double ox = -(b.y - a.y) / len * std::min(len * 1e-3, seg * 0.05);
          const double oy = (b.x - a.x) / len * std::min(len * 1e-3, seg * 0.05);
          const int steps = std::max(1, static_cast<int>(std::ceil(len / seg)));
          auto at = [&](int t) {
            return P{a.x + (b.x - a.x) * t / steps, a.y + (b.y - a.y) * t / steps};
          };
          int run = -1;
          for (int t = 0; t <= steps; ++t) {
            bool keep = false;
            if (t < steps) {
              const P p0 = at(t);
              const P p1 = at(t + 1);
              const double mx = (p0.x + p1.x) * 0.5;
              const double my = (p0.y + p1.y) * 0.5;
              const bool l = inside(part, mx + ox, my + oy) && inside(cell, mx + ox, my + oy);
              const bool r = inside(part, mx - ox, my - oy) && inside(cell, mx - ox, my - oy);
              keep = l != r;
            }
            if (keep && run < 0) {
              run = t;
            } else if (!keep && run >= 0) {
              sec.outline.push_back({unscale(at(run)), unscale(at(t))});
              run = -1;
            }
          }
        }
      };
      add_outline(piece.outer);
      for (const Poly& h : piece.holes) {
        add_outline(h);
      }
      for (const P& p : piece.outer) {
        sec.ring.push_back(unscale(p));
      }
      const P c = label_point(piece);
      sec.label = unscale(c);
    } else {
      // Water: the Voronoi cell within its body of water. Cell edges are
      // drawn where the water just inside the cell is that same body, so
      // lines stop at the coast and never cross a lagoon or another lake.
      for (const P& p : cell) {
        sec.ring.push_back(unscale(p));
      }
      const double step = std::min(gdx, gdy);
      for (std::size_t i = 0; i < cell.size(); ++i) {
        const P a = cell[i];
        const P b = cell[(i + 1) % cell.size()];
        const double len = std::hypot(b.x - a.x, b.y - a.y);
        if (len < 1e-12) {
          continue;
        }
        // Inward normal of a counter-clockwise ring.
        const double nx = -(b.y - a.y) / len * step * 0.75;
        const double ny = (b.x - a.x) / len * step * 0.75;
        const int steps = std::max(1, static_cast<int>(std::ceil(len / step)));
        int run = -1;
        auto at = [&](int t) {
          return P{a.x + (b.x - a.x) * t / steps, a.y + (b.y - a.y) * t / steps};
        };
        for (int t = 0; t <= steps; ++t) {
          bool keep = false;
          if (t < steps) {
            const P p0 = at(t);
            const P p1 = at(t + 1);
            const P in{(p0.x + p1.x) * 0.5 + nx, (p0.y + p1.y) * 0.5 + ny};
            keep = comp[cell_index(in)] == st.comp;
          }
          if (keep && run < 0) {
            run = t;
          } else if (!keep && run >= 0) {
            sec.outline.push_back({unscale(at(run)), unscale(at(t))});
            run = -1;
          }
        }
      }
      // Label: the site when it owns its own spot, else the owned cell
      // nearest the middle of the sector's water.
      P c = st.at;
      if (owner[cell_index(c)] != static_cast<int>(si)) {
        P mean{0.0, 0.0};
        for (int q = 0; q < n_cells; ++q) {
          if (owner[q] == static_cast<int>(si)) {
            const P p = cell_center(q);
            mean.x += p.x;
            mean.y += p.y;
          }
        }
        mean.x /= owned[si];
        mean.y /= owned[si];
        double best_d = 1e18;
        for (int q = 0; q < n_cells; ++q) {
          if (owner[q] != static_cast<int>(si)) {
            continue;
          }
          const P p = cell_center(q);
          const double d = std::hypot(p.x - mean.x, p.y - mean.y);
          if (d < best_d) {
            best_d = d;
            c = p;
          }
        }
      }
      sec.label = unscale(c);
    }
    out.push_back(std::move(sec));
  }
  theater.sectors = std::move(out);
}

}  // namespace gsg::terrain
