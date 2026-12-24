#include "gsg/globe/outline_index.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace gsg::globe {
namespace {

constexpr std::size_t k_stretch_edges = 64;
constexpr int k_rows = 180;
constexpr int k_columns = 360;
constexpr double k_km_per_deg = 111.2;

/// Km in a degree of longitude. Not zero at the poles, so it can divide.
[[nodiscard]] double km_per_lon(double lat) {
  return k_km_per_deg * std::max(0.05, std::cos(lat * 0.017453292519943295));
}

[[nodiscard]] int row_of(double lat) {
  return std::clamp(static_cast<int>(std::floor(lat + 90.0)), 0, k_rows - 1);
}
[[nodiscard]] int column_of(double lon) {
  return std::clamp(static_cast<int>(std::floor(lon + 180.0)), 0, k_columns - 1);
}

} // namespace

OutlineIndex::OutlineIndex(const Outlines& outlines) {
  std::size_t rings = 0;
  std::size_t stretches = 0;
  for (const auto& [id, outline] : outlines) {
    rings += outline.size();
    for (const auto& ring : outline) stretches += ring.points.size() / k_stretch_edges + 1;
  }
  ids_.reserve(outlines.size());
  sizes_.reserve(outlines.size());
  rings_.reserve(rings);
  stretches_.reserve(stretches);
  for (const auto& [id, outline] : outlines) {
    const std::size_t first = rings_.size();
    for (const auto& ring : outline) add(ring.points, static_cast<std::uint32_t>(ids_.size()));
    ids_.push_back(id);
    double size = 0.0;
    for (std::size_t r = first; r < rings_.size(); ++r) {
      const Ring& ring = rings_[r];
      size = std::max(size, std::sqrt((ring.north - ring.south) * k_km_per_deg *
                                      (ring.east - ring.west) *
                                      km_per_lon(0.5 * (ring.south + ring.north))));
    }
    sizes_.push_back(size);
  }
  build_cells();
}

void OutlineIndex::add(const std::vector<LatLon>& points, std::uint32_t place) {
  if (points.size() < 3) return;
  Ring ring;
  ring.points = &points;
  ring.place = place;
  ring.first_stretch = static_cast<std::uint32_t>(stretches_.size());
  ring.south = ring.north = points.front().latitude_deg;
  ring.west = ring.east = points.front().longitude_deg;
  double area = 0.0;
  const LatLon* from = &points.back();
  for (std::size_t first = 0; first < points.size(); first += k_stretch_edges) {
    // The edges that end at these points, so the one before belongs to them too.
    Stretch s{from->latitude_deg, from->latitude_deg};
    const std::size_t end = std::min(first + k_stretch_edges, points.size());
    for (std::size_t i = first; i < end; ++i) {
      const LatLon& to = points[i];
      s.south = std::min(s.south, to.latitude_deg);
      s.north = std::max(s.north, to.latitude_deg);
      ring.west = std::min(ring.west, to.longitude_deg);
      ring.east = std::max(ring.east, to.longitude_deg);
      area += static_cast<double>(from->longitude_deg) * to.latitude_deg -
              static_cast<double>(to.longitude_deg) * from->latitude_deg;
      from = &to;
    }
    ring.south = std::min(ring.south, s.south);
    ring.north = std::max(ring.north, s.north);
    stretches_.push_back(s);
  }
  ring.area = std::abs(0.5 * area);
  rings_.push_back(ring);
}

void OutlineIndex::build_cells() {
  const auto for_cells = [](const Ring& ring, auto&& visit) {
    const int x1 = column_of(ring.east);
    const int y1 = row_of(ring.north);
    for (int y = row_of(ring.south); y <= y1; ++y) {
      for (int x = column_of(ring.west); x <= x1; ++x) {
        visit(static_cast<std::size_t>(y) * k_columns + static_cast<std::size_t>(x));
      }
    }
  };
  cell_start_.assign(static_cast<std::size_t>(k_rows) * k_columns + 1, 0);
  for (const Ring& ring : rings_) {
    for_cells(ring, [&](std::size_t cell) { ++cell_start_[cell + 1]; });
  }
  for (std::size_t c = 1; c < cell_start_.size(); ++c) cell_start_[c] += cell_start_[c - 1];
  cell_rings_.resize(cell_start_.back());
  std::vector<std::uint32_t> next(cell_start_.begin(), cell_start_.end() - 1);
  for (std::size_t r = 0; r < rings_.size(); ++r) {
    for_cells(rings_[r],
              [&](std::size_t cell) { cell_rings_[next[cell]++] = static_cast<std::uint32_t>(r); });
  }
}

/// Whether a line from the point due east meets the ring an odd number of times.
bool OutlineIndex::around(const Ring& ring, double lat, double lon) const {
  if (lat < ring.south || lat >= ring.north || lon < ring.west || lon >= ring.east) return false;
  const auto& points = *ring.points;
  bool in = false;
  std::size_t stretch = ring.first_stretch;
  for (std::size_t first = 0; first < points.size(); first += k_stretch_edges, ++stretch) {
    if (lat < stretches_[stretch].south || lat >= stretches_[stretch].north) continue;
    const std::size_t end = std::min(first + k_stretch_edges, points.size());
    const LatLon* from = first > 0 ? &points[first - 1] : &points.back();
    for (std::size_t i = first; i < end; ++i) {
      const LatLon& to = points[i];
      const double y0 = from->latitude_deg;
      const double y1 = to.latitude_deg;
      if ((y0 > lat) != (y1 > lat)) {
        const double x0 = from->longitude_deg;
        const double x1 = to.longitude_deg;
        if (lon < x0 + (x1 - x0) * (lat - y0) / (y1 - y0)) in = !in;
      }
      from = &to;
    }
  }
  return in;
}

std::vector<std::string_view> OutlineIndex::at(double latitude_deg, double longitude_deg) const {
  if (!std::isfinite(latitude_deg) || !std::isfinite(longitude_deg)) return {};
  const double lat = latitude_deg;
  const double lon = longitude_deg - 360.0 * std::floor((longitude_deg + 180.0) / 360.0);
  struct Found {
    double area;
    std::string_view id;
    bool operator<(const Found& o) const { return area != o.area ? area < o.area : id < o.id; }
  };
  std::vector<Found> found;
  const std::size_t cell = static_cast<std::size_t>(row_of(lat)) * k_columns +
                           static_cast<std::size_t>(column_of(lon));
  // A place's rings are next to each other.
  for (std::size_t i = cell_start_[cell]; i < cell_start_[cell + 1];) {
    const std::uint32_t place = rings_[cell_rings_[i]].place;
    bool in = false;
    double smallest = std::numeric_limits<double>::infinity();
    for (; i < cell_start_[cell + 1] && rings_[cell_rings_[i]].place == place; ++i) {
      const Ring& ring = rings_[cell_rings_[i]];
      if (!around(ring, lat, lon)) continue;
      in = !in;
      smallest = std::min(smallest, ring.area);
    }
    if (in) found.push_back({smallest, ids_[place]});
  }
  std::sort(found.begin(), found.end());
  std::vector<std::string_view> ids;
  ids.reserve(found.size());
  for (const Found& f : found) ids.push_back(f.id);
  return ids;
}

std::optional<OutlineIndex::Near> OutlineIndex::small_near(double latitude_deg, double longitude_deg,
                                                           double reach_km, double size_km) const {
  if (!std::isfinite(latitude_deg) || !std::isfinite(longitude_deg) || !(reach_km > 0.0)) return {};
  constexpr double k_max_reach_km = 300.0;
  const double reach = std::min(reach_km, k_max_reach_km);
  const double lat = latitude_deg;
  const double lon = longitude_deg - 360.0 * std::floor((longitude_deg + 180.0) / 360.0);
  const double lon_km = km_per_lon(lat);
  const double reach_lon = std::min(179.0, reach / lon_km);
  const auto lon_apart = [&](double other) {
    const double d = std::abs(other - lon);
    return std::min(d, 360.0 - d);
  };

  const Ring* best = nullptr;
  std::pair<double, double> nearest{reach, std::numeric_limits<double>::infinity()};
  const int columns = std::min(k_columns, static_cast<int>(std::ceil(2.0 * reach_lon)) + 1);
  const int first_column = static_cast<int>(std::floor(lon + 180.0 - reach_lon));
  const int last_row = row_of(lat + reach / k_km_per_deg);
  for (int y = row_of(lat - reach / k_km_per_deg); y <= last_row; ++y) {
    for (int i = 0; i <= columns; ++i) {
      const int x = ((first_column + i) % k_columns + k_columns) % k_columns;
      const std::size_t cell = static_cast<std::size_t>(y) * k_columns + static_cast<std::size_t>(x);
      for (std::size_t k = cell_start_[cell]; k < cell_start_[cell + 1]; ++k) {
        const Ring& ring = rings_[cell_rings_[k]];
        if (sizes_[ring.place] > size_km) continue;
        const double high = (ring.north - ring.south) * k_km_per_deg;
        const double wide = (ring.east - ring.west) * lon_km;
        const double mid_lat = 0.5 * (ring.south + ring.north);
        const double mid_lon = 0.5 * (ring.west + ring.east);
        const double dy = std::abs(mid_lat - lat) * k_km_per_deg;
        const double dx = lon_apart(mid_lon) * lon_km;
        // To the box first. In several boxes at once, the nearest middle counts.
        const std::pair<double, double> away{
            std::hypot(std::max(0.0, dx - 0.5 * wide), std::max(0.0, dy - 0.5 * high)),
            std::hypot(dx, dy)};
        if (away < nearest) {
          nearest = away;
          best = &ring;
        }
      }
    }
  }
  if (!best) return {};
  return Near{ids_[best->place], 0.5 * (best->south + best->north), 0.5 * (best->west + best->east)};
}

} // namespace gsg::globe
