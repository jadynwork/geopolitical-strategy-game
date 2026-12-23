#include "gsg/borders/lookup.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>

namespace gsg::borders {
namespace {

double signed_area(const Ring& ring) {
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

double normalize_lon(double lon) {
  while (lon < -180.0) {
    lon += 360.0;
  }
  while (lon >= 180.0) {
    lon -= 360.0;
  }
  return lon;
}

bool point_in_unwrapped_ring(const Ring& ring, const std::vector<double>& ulon,
                             double qlon, double qlat) {
  const std::size_t n = ring.points.size();
  if (n < 3 || ulon.size() != n) {
    return false;
  }
  bool inside = false;
  for (std::size_t i = 0, j = n - 1; i < n; j = i++) {
    const double yi = ring.points[i].lat;
    const double yj = ring.points[j].lat;
    const double xi = ulon[i];
    const double xj = ulon[j];
    if ((yi > qlat) == (yj > qlat)) {
      continue;
    }
    const double denom = (yj - yi);
    if (denom == 0.0) {
      continue;
    }
    const double x_int = (xj - xi) * (qlat - yi) / denom + xi;
    if (qlon < x_int) {
      inside = !inside;
    }
  }
  return inside;
}

double choose_query_lon(double lon, double ulon_min, double ulon_max) {
  for (double cand : {lon, lon + 360.0, lon - 360.0, lon + 720.0, lon - 720.0}) {
    if (cand >= ulon_min - 1e-9 && cand <= ulon_max + 1e-9) {
      return cand;
    }
  }
  const double mid = 0.5 * (ulon_min + ulon_max);
  double best = lon;
  double best_dist = std::abs(lon - mid);
  for (double cand : {lon + 360.0, lon - 360.0, lon + 720.0, lon - 720.0}) {
    const double dist = std::abs(cand - mid);
    if (dist < best_dist) {
      best_dist = dist;
      best = cand;
    }
  }
  return best;
}

bool lon_in_span(double lon, double ulon_min, double ulon_max) {
  for (double cand : {lon, lon + 360.0, lon - 360.0, lon + 720.0, lon - 720.0}) {
    if (cand >= ulon_min - 1e-9 && cand <= ulon_max + 1e-9) {
      return true;
    }
  }
  return false;
}

}  // namespace

BorderIndex::BorderIndex(const Dataset& dataset) : dataset_(&dataset) {
  const auto t0 = std::chrono::steady_clock::now();

  grid_.assign(static_cast<std::size_t>(grid_lon_cells_ * grid_lat_cells_), {});
  region_parts_by_country_.assign(dataset.countries.size(), {});

  for (std::uint32_t ci = 0; ci < dataset.countries.size(); ++ci) {
    const auto& country = dataset.countries[ci];
    add_feature_parts(ci, -1, country.rings);
    for (std::int32_t ri = 0;
         ri < static_cast<std::int32_t>(country.regions.size()); ++ri) {
      add_feature_parts(ci, ri, country.regions[static_cast<std::size_t>(ri)].rings);
    }
  }

  for (std::uint32_t pi = 0; pi < parts_.size(); ++pi) {
    if (parts_[pi].region_index < 0) {
      insert_part_into_grid(pi);
      ++stats_.adm0_parts;
    } else {
      region_parts_by_country_[parts_[pi].country_index].push_back(pi);
      ++stats_.adm1_parts;
    }
  }

  stats_.grid_cells = grid_.size();
  for (const auto& cell : grid_) {
    stats_.grid_entries += cell.size();
  }

  const auto t1 = std::chrono::steady_clock::now();
  stats_.build_seconds = std::chrono::duration<double>(t1 - t0).count();
}

void BorderIndex::add_feature_parts(std::uint32_t country_index,
                                    std::int32_t region_index,
                                    const std::vector<Ring>& rings) {
  Part current;
  bool have = false;

  auto flush = [&]() {
    if (!have) {
      return;
    }
    const Ring& ext =
        (region_index < 0)
            ? dataset_->countries[country_index].rings[current.exterior_ring]
            : dataset_->countries[country_index]
                  .regions[static_cast<std::size_t>(region_index)]
                  .rings[current.exterior_ring];
    const auto exterior_ulon = unwrap_lons(ext);

    double min_lat = std::numeric_limits<double>::infinity();
    double max_lat = -std::numeric_limits<double>::infinity();
    for (const auto& p : ext.points) {
      min_lat = std::min(min_lat, p.lat);
      max_lat = std::max(max_lat, p.lat);
    }
    double ulon_min = std::numeric_limits<double>::infinity();
    double ulon_max = -std::numeric_limits<double>::infinity();
    for (double u : exterior_ulon) {
      ulon_min = std::min(ulon_min, u);
      ulon_max = std::max(ulon_max, u);
    }
    current.bbox.min_lat = min_lat;
    current.bbox.max_lat = max_lat;
    current.bbox.covers_all_longitudes = (ulon_max - ulon_min) >= 360.0 - 1e-6;
    current.bbox.min_lon = ulon_min;
    current.bbox.max_lon = ulon_max;
    current.country_index = country_index;
    current.region_index = region_index;
    parts_.push_back(std::move(current));
    current = Part{};
    have = false;
  };

  for (std::uint32_t ri = 0; ri < rings.size(); ++ri) {
    const double area = signed_area(rings[ri]);
    if (area >= 0.0) {
      flush();
      current.exterior_ring = ri;
      have = true;
    } else if (!have) {
      current.exterior_ring = ri;
      have = true;
    } else {
      current.hole_rings.push_back(ri);
    }
  }
  flush();
}

const Ring& BorderIndex::part_exterior(const Part& part) const {
  const auto& country = dataset_->countries[part.country_index];
  if (part.region_index < 0) {
    return country.rings[part.exterior_ring];
  }
  return country.regions[static_cast<std::size_t>(part.region_index)]
      .rings[part.exterior_ring];
}

const Ring& BorderIndex::part_hole(const Part& part, std::size_t hole_i) const {
  const auto& country = dataset_->countries[part.country_index];
  const auto ring_i = part.hole_rings[hole_i];
  if (part.region_index < 0) {
    return country.rings[ring_i];
  }
  return country.regions[static_cast<std::size_t>(part.region_index)].rings[ring_i];
}

void BorderIndex::insert_part_into_grid(std::uint32_t part_index) {
  const Part& part = parts_[part_index];
  const int lat0 = std::max(
      0, static_cast<int>(std::floor((part.bbox.min_lat + 90.0) / cell_lat_)));
  const int lat1 = std::min(
      grid_lat_cells_ - 1,
      static_cast<int>(std::floor((part.bbox.max_lat + 90.0) / cell_lat_)));

  auto push_cell = [&](int lon_i, int lat_i) {
    if (lon_i < 0 || lon_i >= grid_lon_cells_ || lat_i < 0 ||
        lat_i >= grid_lat_cells_) {
      return;
    }
    auto& cell =
        grid_[static_cast<std::size_t>(lat_i * grid_lon_cells_ + lon_i)];
    if (cell.empty() || cell.back() != part_index) {
      cell.push_back(part_index);
    }
  };

  if (part.bbox.covers_all_longitudes) {
    for (int lat_i = lat0; lat_i <= lat1; ++lat_i) {
      for (int lon_i = 0; lon_i < grid_lon_cells_; ++lon_i) {
        push_cell(lon_i, lat_i);
      }
    }
    return;
  }

  // The box may run past the date line; its cells then go on from the other side.
  const int lon0 =
      static_cast<int>(std::floor((part.bbox.min_lon + 180.0) / cell_lon_));
  const int lon1 =
      static_cast<int>(std::floor((part.bbox.max_lon + 180.0) / cell_lon_));
  for (int i = lon0; i <= lon1; ++i) {
    const int lon_i = (i % grid_lon_cells_ + grid_lon_cells_) % grid_lon_cells_;
    for (int lat_i = lat0; lat_i <= lat1; ++lat_i) {
      push_cell(lon_i, lat_i);
    }
  }
}

bool BorderIndex::point_in_part(const Part& part, double lat, double lon) const {
  if (lat < part.bbox.min_lat - 1e-12 || lat > part.bbox.max_lat + 1e-12) {
    return false;
  }
  if (!part.bbox.covers_all_longitudes &&
      !lon_in_span(lon, part.bbox.min_lon, part.bbox.max_lon)) {
    return false;
  }

  const double use_lon =
      choose_query_lon(lon, part.bbox.min_lon, part.bbox.max_lon);
  const Ring& ext = part_exterior(part);
  const auto exterior_ulon = unwrap_lons(ext);
  if (!point_in_unwrapped_ring(ext, exterior_ulon, use_lon, lat)) {
    return false;
  }
  for (std::size_t hi = 0; hi < part.hole_rings.size(); ++hi) {
    const Ring& hole = part_hole(part, hi);
    const auto hulon = unwrap_lons(hole);
    double hmin = std::numeric_limits<double>::infinity();
    double hmax = -std::numeric_limits<double>::infinity();
    for (double u : hulon) {
      hmin = std::min(hmin, u);
      hmax = std::max(hmax, u);
    }
    const double hlon = choose_query_lon(lon, hmin, hmax);
    if (point_in_unwrapped_ring(hole, hulon, hlon, lat)) {
      return false;
    }
  }
  return true;
}

LookupResult BorderIndex::query(double lat, double lon) const {
  LookupResult out;
  if (!dataset_ || !std::isfinite(lat) || !std::isfinite(lon)) {
    return out;
  }
  if (lat < -90.0 || lat > 90.0) {
    return out;
  }
  lon = normalize_lon(lon);

  int lon_i = static_cast<int>(std::floor((lon + 180.0) / cell_lon_));
  int lat_i = static_cast<int>(std::floor((lat + 90.0) / cell_lat_));
  lon_i = std::clamp(lon_i, 0, grid_lon_cells_ - 1);
  lat_i = std::clamp(lat_i, 0, grid_lat_cells_ - 1);

  const auto& cell =
      grid_[static_cast<std::size_t>(lat_i * grid_lon_cells_ + lon_i)];

  std::vector<std::uint32_t> candidates;
  candidates.reserve(cell.size());
  for (std::uint32_t pi : cell) {
    if (std::find(candidates.begin(), candidates.end(), pi) == candidates.end()) {
      candidates.push_back(pi);
    }
  }

  double best_area = std::numeric_limits<double>::infinity();
  std::int32_t best_country = -1;

  for (std::uint32_t pi : candidates) {
    const Part& part = parts_[pi];
    if (!point_in_part(part, lat, lon)) {
      continue;
    }
    const double area = std::abs(signed_area(part_exterior(part)));
    if (area < best_area) {
      best_area = area;
      best_country = static_cast<std::int32_t>(part.country_index);
    }
  }

  if (best_country < 0) {
    return out;
  }

  const auto& country =
      dataset_->countries[static_cast<std::size_t>(best_country)];
  out.found = true;
  out.iso = country.iso;
  out.country_name = country.name;

  double best_region_area = std::numeric_limits<double>::infinity();
  std::int32_t best_region = -1;
  for (std::uint32_t pi :
       region_parts_by_country_[static_cast<std::size_t>(best_country)]) {
    const Part& part = parts_[pi];
    if (!point_in_part(part, lat, lon)) {
      continue;
    }
    const double area = std::abs(signed_area(part_exterior(part)));
    if (area < best_region_area) {
      best_region_area = area;
      best_region = part.region_index;
    }
  }

  if (best_region >= 0) {
    const auto& region =
        country.regions[static_cast<std::size_t>(best_region)];
    out.has_region = true;
    out.region_id = region.id;
    out.region_name = region.name;
  }

  return out;
}

}  // namespace gsg::borders
