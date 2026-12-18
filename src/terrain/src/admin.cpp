#include "gsg/terrain/admin.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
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

  // Split each sector along the areas it covers.
  std::vector<Sector> out;
  out.reserve(theater.sectors.size() * 2);
  for (const Sector& sec : theater.sectors) {
    const Poly cell = to_poly(sec.ring);
    const double cell_area = std::abs(signed_area(cell));
    struct Piece {
      std::uint32_t area;
      Poly poly;
      double size;
    };
    std::vector<Piece> pieces;
    for (const Part& part : parts) {
      Poly p = clip_convex(part.poly, cell);
      if (p.size() < 3) {
        continue;
      }
      const double a = std::abs(signed_area(p));
      if (a < cell_area * 0.04) {
        continue;
      }
      // Two rings of one area in one sector (a coast and an island): keep
      // the bigger one as the sector, the rest still belong to it visually.
      bool merged = false;
      for (Piece& q : pieces) {
        if (q.area == part.area) {
          if (a > q.size) {
            q.poly = std::move(p);
            q.size = a;
          }
          merged = true;
          break;
        }
      }
      if (!merged) {
        pieces.push_back({part.area, std::move(p), a});
      }
    }
    if (pieces.empty()) {
      out.push_back(sec);  // open sea or no admin data
      continue;
    }
    std::sort(pieces.begin(), pieces.end(),
              [](const Piece& a, const Piece& b) { return a.size > b.size; });
    for (std::size_t i = 0; i < pieces.size(); ++i) {
      Sector piece;
      piece.name = sec.name;
      if (i > 0) {
        piece.name += static_cast<char>('a' + std::min<std::size_t>(i, 25));
      }
      piece.ring = to_ring(pieces[i].poly);
      const P c = label_point(pieces[i].poly);
      piece.label = {c.y, c.x};
      piece.subtitle = sec.subtitle;
      out.push_back(std::move(piece));
    }
  }
  theater.sectors = std::move(out);
}

}  // namespace gsg::terrain
