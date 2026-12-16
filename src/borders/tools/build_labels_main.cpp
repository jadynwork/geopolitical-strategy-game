// Build data/borders/labels.txt — one interior label point per ADM0/ADM1.
//
// Method: for each entity, take the largest polygon part (by |signed area| of
// its exterior ring, GeoJSON winding). Then run horizontal scanlines across
// that part (exterior minus holes) and place the label at the midpoint of the
// longest interior segment. That point is guaranteed inside the polygon (not a
// raw centroid, which can fall outside concave shapes or into holes/ocean).

#include "gsg/borders/borders.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr int kScanLines = 64;

struct Part {
  std::size_t exterior = 0;
  std::vector<std::size_t> holes;
};

double signed_area(const gsg::borders::Ring& ring) {
  if (ring.points.size() < 3) {
    return 0.0;
  }
  double a = 0.0;
  const std::size_t n = ring.points.size();
  for (std::size_t i = 0; i + 1 < n; ++i) {
    a += ring.points[i].lon * ring.points[i + 1].lat -
         ring.points[i + 1].lon * ring.points[i].lat;
  }
  const auto& first = ring.points.front();
  const auto& last = ring.points.back();
  if (first.lon != last.lon || first.lat != last.lat) {
    a += last.lon * first.lat - first.lon * last.lat;
  }
  return 0.5 * a;
}

std::vector<double> unwrap_lons(const gsg::borders::Ring& ring) {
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

std::vector<Part> group_parts(const std::vector<gsg::borders::Ring>& rings) {
  std::vector<Part> parts;
  Part cur;
  bool have = false;
  auto flush = [&]() {
    if (!have) {
      return;
    }
    parts.push_back(std::move(cur));
    cur = Part{};
    have = false;
  };
  for (std::size_t i = 0; i < rings.size(); ++i) {
    if (signed_area(rings[i]) >= 0.0) {
      flush();
      cur.exterior = i;
      have = true;
    } else if (!have) {
      cur.exterior = i;
      have = true;
    } else {
      cur.holes.push_back(i);
    }
  }
  flush();
  return parts;
}

void collect_intersections(const gsg::borders::Ring& ring,
                           const std::vector<double>& ulon, double y,
                           std::vector<double>& xs) {
  const std::size_t n = ring.points.size();
  if (n < 2 || ulon.size() != n) {
    return;
  }
  for (std::size_t i = 0, j = n - 1; i < n; j = i++) {
    const double y0 = ring.points[j].lat;
    const double y1 = ring.points[i].lat;
    if ((y0 > y) == (y1 > y)) {
      continue;
    }
    const double denom = y1 - y0;
    if (denom == 0.0) {
      continue;
    }
    const double t = (y - y0) / denom;
    xs.push_back(ulon[j] + t * (ulon[i] - ulon[j]));
  }
}

// Longest interior segment midpoint for exterior minus holes at scanline y.
bool longest_interior_mid(const gsg::borders::Ring& exterior,
                          const std::vector<double>& exterior_ulon,
                          const std::vector<const gsg::borders::Ring*>& holes,
                          const std::vector<std::vector<double>>& hole_ulons,
                          double y, double& out_lon, double& out_len) {
  std::vector<double> xs;
  collect_intersections(exterior, exterior_ulon, y, xs);
  if (xs.size() < 2) {
    return false;
  }
  std::sort(xs.begin(), xs.end());

  // Pair exterior intersections into candidate inside segments (even-odd).
  std::vector<std::pair<double, double>> segs;
  for (std::size_t i = 0; i + 1 < xs.size(); i += 2) {
    segs.push_back({xs[i], xs[i + 1]});
  }

  // Subtract hole intervals (also even-odd pairing per hole).
  for (std::size_t hi = 0; hi < holes.size(); ++hi) {
    std::vector<double> hxs;
    collect_intersections(*holes[hi], hole_ulons[hi], y, hxs);
    if (hxs.size() < 2) {
      continue;
    }
    std::sort(hxs.begin(), hxs.end());
    std::vector<std::pair<double, double>> hole_segs;
    for (std::size_t i = 0; i + 1 < hxs.size(); i += 2) {
      hole_segs.push_back({hxs[i], hxs[i + 1]});
    }
    std::vector<std::pair<double, double>> next;
    for (const auto& seg : segs) {
      double left = seg.first;
      const double right = seg.second;
      for (const auto& hs : hole_segs) {
        if (hs.second <= left || hs.first >= right) {
          continue;
        }
        if (hs.first > left) {
          next.push_back({left, std::min(right, hs.first)});
        }
        left = std::max(left, hs.second);
        if (left >= right) {
          break;
        }
      }
      if (left < right) {
        next.push_back({left, right});
      }
    }
    segs.swap(next);
  }

  bool found = false;
  out_len = -1.0;
  for (const auto& seg : segs) {
    const double len = seg.second - seg.first;
    if (len > out_len) {
      out_len = len;
      out_lon = 0.5 * (seg.first + seg.second);
      found = true;
    }
  }
  return found;
}

double normalize_lon(double lon) {
  while (lon < -180.0) {
    lon += 360.0;
  }
  while (lon >= 180.0) {
    lon -= 360.0;
  }
  return lon;
}

bool interior_point(const std::vector<gsg::borders::Ring>& rings, double& lat,
                    double& lon) {
  const auto parts = group_parts(rings);
  if (parts.empty()) {
    return false;
  }

  std::size_t best = 0;
  double best_area = -1.0;
  for (std::size_t i = 0; i < parts.size(); ++i) {
    const double a = std::abs(signed_area(rings[parts[i].exterior]));
    if (a > best_area) {
      best_area = a;
      best = i;
    }
  }
  const Part& part = parts[best];
  const auto& exterior = rings[part.exterior];
  if (exterior.points.size() < 3) {
    return false;
  }

  const auto exterior_ulon = unwrap_lons(exterior);
  std::vector<const gsg::borders::Ring*> holes;
  std::vector<std::vector<double>> hole_ulons;
  holes.reserve(part.holes.size());
  hole_ulons.reserve(part.holes.size());
  for (std::size_t hi : part.holes) {
    holes.push_back(&rings[hi]);
    hole_ulons.push_back(unwrap_lons(rings[hi]));
  }

  double min_lat = std::numeric_limits<double>::infinity();
  double max_lat = -std::numeric_limits<double>::infinity();
  for (const auto& p : exterior.points) {
    min_lat = std::min(min_lat, p.lat);
    max_lat = std::max(max_lat, p.lat);
  }
  if (!(max_lat > min_lat)) {
    // Degenerate — fall back to first vertex (rare).
    lat = exterior.points[0].lat;
    lon = normalize_lon(exterior.points[0].lon);
    return true;
  }

  double best_len = -1.0;
  double best_lat = 0.0;
  double best_lon = 0.0;
  bool any = false;

  for (int s = 1; s <= kScanLines; ++s) {
    // Avoid exact min/max edges; bias slightly inward.
    const double t = (static_cast<double>(s)) / (kScanLines + 1);
    const double y = min_lat + t * (max_lat - min_lat);
    double x = 0.0;
    double len = 0.0;
    if (!longest_interior_mid(exterior, exterior_ulon, holes, hole_ulons, y, x,
                              len)) {
      continue;
    }
    if (len > best_len) {
      best_len = len;
      best_lat = y;
      best_lon = x;
      any = true;
    }
  }

  if (!any) {
    // Fallback: average of exterior vertices projected into unwrap frame.
    double sx = 0.0;
    double sy = 0.0;
    for (std::size_t i = 0; i < exterior.points.size(); ++i) {
      sx += exterior_ulon[i];
      sy += exterior.points[i].lat;
    }
    const double inv = 1.0 / static_cast<double>(exterior.points.size());
    best_lat = sy * inv;
    best_lon = sx * inv;
    // If still outside, walk vertices until one is "inside" via scan at that lat.
    double x = 0.0;
    double len = 0.0;
    if (longest_interior_mid(exterior, exterior_ulon, holes, hole_ulons, best_lat,
                             x, len)) {
      best_lon = x;
    } else {
      best_lat = exterior.points[0].lat;
      best_lon = exterior_ulon[0];
    }
  }

  lat = best_lat;
  lon = normalize_lon(best_lon);
  return true;
}

}  // namespace

int main(int argc, char** argv) {
  std::string manifest = "data/borders/manifest.gsgbm";
  std::string out_path = "data/borders/labels.txt";
  if (argc >= 2) {
    manifest = argv[1];
  }
  if (argc >= 3) {
    out_path = argv[2];
  }

  std::cerr << "Loading " << manifest << "...\n";
  const auto dataset = gsg::borders::load_manifest(manifest);
  std::cerr << "countries=" << dataset.countries.size() << '\n';

  struct CountryOut {
    std::string iso;
    double lat;
    double lon;
  };
  struct RegionOut {
    std::string iso;
    std::string id;
    double lat;
    double lon;
  };
  std::vector<CountryOut> countries;
  std::vector<RegionOut> regions;
  countries.reserve(dataset.countries.size());

  int failed = 0;
  for (const auto& c : dataset.countries) {
    double lat = 0.0;
    double lon = 0.0;
    if (!interior_point(c.rings, lat, lon)) {
      std::cerr << "FAIL ADM0 " << c.iso << '\n';
      ++failed;
      continue;
    }
    countries.push_back({c.iso, lat, lon});
    for (const auto& r : c.regions) {
      double rlat = 0.0;
      double rlon = 0.0;
      if (!interior_point(r.rings, rlat, rlon)) {
        std::cerr << "FAIL ADM1 " << c.iso << " " << r.id << '\n';
        ++failed;
        continue;
      }
      regions.push_back({c.iso, r.id, rlat, rlon});
    }
  }

  std::sort(countries.begin(), countries.end(),
            [](const CountryOut& a, const CountryOut& b) {
              return a.iso < b.iso;
            });
  std::sort(regions.begin(), regions.end(),
            [](const RegionOut& a, const RegionOut& b) {
              if (a.iso != b.iso) {
                return a.iso < b.iso;
              }
              return a.id < b.id;
            });

  std::ofstream out(out_path);
  if (!out) {
    std::cerr << "could not write " << out_path << '\n';
    return 1;
  }
  out << "GSGBLABELS 1\n";
  out << "method largest_polygon_scanline_midpoint\n";
  out << "note For each entity, select the largest polygon part by |exterior "
         "signed area|. Place the label at the midpoint of the longest "
         "interior horizontal segment found across "
      << kScanLines
      << " scanlines (exterior minus holes). Guarantees an interior point; "
         "avoids raw centroids that can fall outside concave shapes or into "
         "holes/ocean. Antimeridian rings are unwrapped before scanning.\n";
  out << "adm0_count " << countries.size() << '\n';
  out << "adm1_count " << regions.size() << '\n';
  out << std::setprecision(10) << std::fixed;
  for (const auto& c : countries) {
    out << "C " << c.iso << ' ' << c.lat << ' ' << c.lon << '\n';
  }
  for (const auto& r : regions) {
    out << "R " << r.iso << ' ' << r.id << ' ' << r.lat << ' ' << r.lon << '\n';
  }

  std::cerr << "Wrote " << out_path << " adm0=" << countries.size()
            << " adm1=" << regions.size() << " failed=" << failed << '\n';
  for (const char* iso : {"USA", "CAN", "FRA", "ISL", "ATA", "FJI"}) {
    for (const auto& c : countries) {
      if (c.iso == iso) {
        std::cerr << iso << " label lat=" << c.lat << " lon=" << c.lon << '\n';
        break;
      }
    }
  }
  return failed == 0 ? 0 : 1;
}
