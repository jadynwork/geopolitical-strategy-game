#include "gsg/globe/shared_border.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <unordered_set>
#include <utility>

namespace gsg::globe {
namespace {

/// Marks the cells of a latitude / longitude grid that an outline passes
/// through. Longitude is scaled so that cells are about square at `lat0`.
class NearGrid {
public:
  NearGrid(float cell_deg, float lat0)
      : cell_(cell_deg),
        lon_scale_(std::max(0.05f, std::cos(lat0 * std::numbers::pi_v<float> / 180.f))) {}

  void add_edge(const LatLon& p, const LatLon& q) {
    const float dlon = q.longitude_deg - p.longitude_deg;
    if (std::fabs(dlon) > 180.f) return; // an edge along the date line
    const float dlat = q.latitude_deg - p.latitude_deg;
    const float len = std::hypot(dlat, dlon * lon_scale_);
    const int steps = std::max(1, static_cast<int>(std::ceil(len / (0.5f * cell_))));
    for (int i = 0; i <= steps; ++i) {
      const float t = static_cast<float>(i) / static_cast<float>(steps);
      const auto [y, x] =
          cell_of({p.latitude_deg + dlat * t, p.longitude_deg + dlon * t});
      cells_.insert(key(y, x));
    }
  }

  /// Within one to two cells of the outline.
  [[nodiscard]] bool near(const LatLon& p) const {
    const auto [y, x] = cell_of(p);
    for (int dy = -1; dy <= 1; ++dy) {
      for (int dx = -1; dx <= 1; ++dx) {
        if (cells_.contains(key(y + dy, x + dx))) return true;
      }
    }
    return false;
  }

private:
  [[nodiscard]] std::pair<int, int> cell_of(const LatLon& p) const {
    return {static_cast<int>(std::floor(p.latitude_deg / cell_)),
            static_cast<int>(std::floor(p.longitude_deg * lon_scale_ / cell_))};
  }
  [[nodiscard]] static std::int64_t key(int y, int x) {
    return static_cast<std::int64_t>(y) * 1'000'003 + x;
  }

  float cell_;
  float lon_scale_;
  std::unordered_set<std::int64_t> cells_;
};

/// The closed ring with long straight edges split, so that a border running
/// along the middle of one is found.
[[nodiscard]] LatLonRing dense(const LatLonRing& ring, float step_deg) {
  LatLonRing out;
  const std::size_t n = ring.points.size();
  out.points.reserve(n);
  for (std::size_t i = 0; i < n; ++i) {
    const LatLon& p = ring.points[i];
    const LatLon& q = ring.points[(i + 1) % n];
    const float dlat = q.latitude_deg - p.latitude_deg;
    const float dlon = q.longitude_deg - p.longitude_deg;
    out.points.push_back(p);
    if (std::fabs(dlon) > 180.f) continue;
    const int steps = static_cast<int>(std::ceil(std::hypot(dlat, dlon) / step_deg));
    for (int s = 1; s < steps; ++s) {
      const float t = static_cast<float>(s) / static_cast<float>(steps);
      out.points.push_back({p.latitude_deg + dlat * t, p.longitude_deg + dlon * t});
    }
  }
  return out;
}

} // namespace

std::vector<LatLonRing> shared_border(std::span<const LatLonRing> a, std::span<const LatLonRing> b,
                                      float spacing_deg, float gap_deg) {
  std::vector<LatLonRing> out;
  float lat_sum = 0.f;
  std::size_t count = 0;
  for (const auto& ring : b) {
    for (const auto& p : ring.points) lat_sum += p.latitude_deg;
    count += ring.points.size();
  }
  if (count == 0) return out;

  // One to two cells reach out to about the gap.
  NearGrid grid(gap_deg / 1.5f, lat_sum / static_cast<float>(count));
  for (const auto& ring : b) {
    const std::size_t n = ring.points.size();
    for (std::size_t i = 0; i < n; ++i) grid.add_edge(ring.points[i], ring.points[(i + 1) % n]);
  }

  for (const auto& full : a) {
    if (full.points.size() < 2) continue;
    const LatLonRing ring = dense(full, 0.5f * gap_deg);
    const std::size_t n = ring.points.size();
    std::vector<bool> near(n);
    std::size_t start = n; // a point off the border, so no stretch is cut in two
    for (std::size_t i = 0; i < n; ++i) {
      near[i] = grid.near(ring.points[i]);
      if (!near[i] && start == n) start = i;
    }
    const bool all = start == n;
    if (all) start = 0;
    LatLonRing line;
    const LatLon* last = nullptr;
    auto finish = [&] {
      if (last && (line.points.back().latitude_deg != last->latitude_deg ||
                   line.points.back().longitude_deg != last->longitude_deg)) {
        line.points.push_back(*last);
      }
      if (line.points.size() >= 2) out.push_back(std::move(line));
      line = {};
      last = nullptr;
    };
    for (std::size_t k = 0; k <= n; ++k) {
      const std::size_t i = (start + k) % n;
      if (!near[i] || (k == n && !all)) {
        finish();
        continue;
      }
      const LatLon& p = ring.points[i];
      if (line.points.empty() ||
          std::hypot(p.latitude_deg - line.points.back().latitude_deg,
                     p.longitude_deg - line.points.back().longitude_deg) >= spacing_deg) {
        line.points.push_back(p);
      }
      last = &p;
    }
    finish();
  }
  return out;
}

std::vector<std::vector<std::pair<double, double>>> to_lat_lon_pairs(
    std::span<const LatLonRing> lines) {
  std::vector<std::vector<std::pair<double, double>>> out;
  out.reserve(lines.size());
  for (const auto& line : lines) {
    auto& points = out.emplace_back();
    points.reserve(line.points.size());
    for (const auto& p : line.points) points.emplace_back(p.latitude_deg, p.longitude_deg);
  }
  return out;
}

const std::vector<LatLonRing>& SharedBorders::between(const std::string& a, const std::string& b,
                                                      bool coarse) {
  auto& cache = cache_[coarse ? 1 : 0];
  const std::string key = a + '|' + b;
  if (const auto it = cache.find(key); it != cache.end()) return it->second;
  std::vector<LatLonRing> lines;
  const auto ra = outlines_->find(a);
  const auto rb = outlines_->find(b);
  if (ra != outlines_->end() && rb != outlines_->end()) {
    lines = shared_border(ra->second, rb->second, coarse ? 0.1f : 0.f);
  }
  return cache.emplace(key, std::move(lines)).first->second;
}

} // namespace gsg::globe
