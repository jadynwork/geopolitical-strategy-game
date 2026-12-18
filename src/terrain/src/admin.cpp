#include "gsg/terrain/admin.hpp"

#include <algorithm>
#include <cmath>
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

std::vector<LatLon> to_ring(const Poly& p) {
  std::vector<LatLon> r;
  r.reserve(p.size());
  for (const P& q : p) {
    r.push_back({q.y, q.x});
  }
  return r;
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
    Poly poly;
    double size;
  };
  std::vector<Part> parts;
  std::vector<std::uint32_t> ids;
  admin.query(w, s, e, n, ids);
  for (std::uint32_t id : ids) {
    for (const auto& ring : admin.at(id).rings) {
      Poly p = clip_convex(to_poly(ring), frame);
      if (p.size() < 3) {
        continue;
      }
      const double a = std::abs(signed_area(p));
      if (a > frame_area * 1e-4) {
        parts.push_back({id, std::move(p), a});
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
  for (const Part& part : parts) {
    const Poly& p = part.poly;
    for (std::size_t i = 0; i < p.size(); ++i) {
      const P& a = p[i];
      const P& b = p[(i + 1) % p.size()];
      if (on_frame(a, b) || (std::abs(a.x - b.x) < 1e-12 && std::abs(a.y - b.y) < 1e-12)) {
        continue;
      }
      theater.admin_edges.push_back({LatLon{a.y, a.x}, LatLon{b.y, b.x}});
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
  };
  std::vector<Site> sites;
  for (const Sector& sec : theater.sectors) {
    sites.push_back({sx({sec.label.lon, sec.label.lat}), sec.name, sec.subtitle, -1});
  }
  const std::size_t n_orig = sites.size();
  std::vector<Poly> scaled_parts;
  for (const Part& part : parts) {
    Poly q;
    q.reserve(part.poly.size());
    for (const P& p : part.poly) {
      q.push_back(sx(p));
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
  auto any_land = [&](double x, double y) {
    for (const Poly& q : scaled_parts) {
      if (inside(q, x, y)) {
        return true;
      }
    }
    return false;
  };

  std::vector<Sector> out;
  out.reserve(sites.size());
  for (std::size_t si = 0; si < sites.size(); ++si) {
    const Site& st = sites[si];
    // Voronoi cell among the sites of the same part (sea sites: among all
    // sea sites).
    Poly cell = frame_s;
    for (std::size_t oi = 0; oi < sites.size() && cell.size() >= 3; ++oi) {
      if (oi != si && sites[oi].part == st.part) {
        cell = clip_half(cell, st.at, sites[oi].at);
      }
    }
    if (cell.size() < 3) {
      continue;
    }
    Sector sec;
    sec.name = st.name;
    sec.subtitle = st.subtitle;
    if (st.part >= 0) {
      const Poly& part = scaled_parts[static_cast<std::size_t>(st.part)];
      Poly piece = clip_convex(part, cell);
      if (piece.size() < 3 || std::abs(signed_area(piece)) < 1e-12) {
        continue;
      }
      // Clipping a ragged outline by a convex cell can leave zero-width
      // bridges along the cell edges where the area is absent; draw only
      // the edges that border the area.
      for (std::size_t i = 0; i < piece.size(); ++i) {
        const P a = piece[i];
        const P b = piece[(i + 1) % piece.size()];
        const double len = std::hypot(b.x - a.x, b.y - a.y);
        if (len < 1e-12) {
          continue;
        }
        const double mx = (a.x + b.x) * 0.5;
        const double my = (a.y + b.y) * 0.5;
        const double ox = -(b.y - a.y) / len * len * 1e-3 - (b.y - a.y) / len * 1e-6;
        const double oy = (b.x - a.x) / len * len * 1e-3 + (b.x - a.x) / len * 1e-6;
        // A real edge has the area on one side only.
        const bool l = inside(part, mx + ox, my + oy) && inside(cell, mx + ox, my + oy);
        const bool r = inside(part, mx - ox, my - oy) && inside(cell, mx - ox, my - oy);
        if (l != r) {
          sec.outline.push_back({unscale(a), unscale(b)});
        }
      }
      for (const P& p : piece) {
        sec.ring.push_back(unscale(p));
      }
      const P c = label_point(piece);
      sec.label = unscale(c);
    } else {
      // Open sea: the Voronoi cell among sea sites, drawn only over water.
      for (const P& p : cell) {
        sec.ring.push_back(unscale(p));
      }
      for (std::size_t i = 0; i < cell.size(); ++i) {
        const P a = cell[i];
        const P b = cell[(i + 1) % cell.size()];
        const int steps = 16;
        for (int t = 0; t < steps; ++t) {
          const P p0{a.x + (b.x - a.x) * t / steps, a.y + (b.y - a.y) * t / steps};
          const P p1{a.x + (b.x - a.x) * (t + 1) / steps, a.y + (b.y - a.y) * (t + 1) / steps};
          if (!any_land((p0.x + p1.x) * 0.5, (p0.y + p1.y) * 0.5)) {
            sec.outline.push_back({unscale(p0), unscale(p1)});
          }
        }
      }
      // Label on water: the site if it is at sea, else the nearest sea
      // sample of the cell.
      P c = st.at;
      if (any_land(c.x, c.y)) {
        double best_d = 1e18;
        double cw = 1e9, cs = 1e9, ce = -1e9, cn = -1e9;
        for (const P& q : cell) {
          cw = std::min(cw, q.x);
          ce = std::max(ce, q.x);
          cs = std::min(cs, q.y);
          cn = std::max(cn, q.y);
        }
        for (int jj = 0; jj < 12; ++jj) {
          for (int ii = 0; ii < 12; ++ii) {
            const double x = cw + (ce - cw) * (ii + 0.5) / 12;
            const double y = cs + (cn - cs) * (jj + 0.5) / 12;
            if (!inside(cell, x, y) || any_land(x, y)) {
              continue;
            }
            const double d = std::hypot(x - st.at.x, y - st.at.y);
            if (d < best_d) {
              best_d = d;
              c = {x, y};
            }
          }
        }
        if (best_d > 1e17) {
          continue;  // no open water left in this cell
        }
      }
      sec.label = unscale(c);
    }
    out.push_back(std::move(sec));
  }
  theater.sectors = std::move(out);
}

}  // namespace gsg::terrain
