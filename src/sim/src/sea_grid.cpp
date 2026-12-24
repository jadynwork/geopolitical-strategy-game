#include "gsg/sim/sea_grid.hpp"

#include "gsg/sim/forces.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <functional>
#include <limits>
#include <queue>
#include <stdexcept>
#include <string>

namespace gsg {
namespace {

constexpr double k_rad = 0.017453292519943295;
constexpr double k_km_per_degree = 111.19492664455873;
/// Longest straight piece of a course, degrees: a longer one would leave the
/// short way round the globe.
constexpr double k_max_leg = 8.0;

[[nodiscard]] std::vector<std::string_view> split(std::string_view s, char sep) {
  std::vector<std::string_view> out;
  std::size_t at = 0;
  while (true) {
    const auto end = s.find(sep, at);
    out.push_back(s.substr(at, end == std::string_view::npos ? end : end - at));
    if (end == std::string_view::npos) return out;
    at = end + 1;
  }
}

template <class T>
[[nodiscard]] T number(std::string_view s) {
  T v{};
  const auto r = std::from_chars(s.data(), s.data() + s.size(), v);
  if (r.ec != std::errc{} || r.ptr != s.data() + s.size()) {
    throw std::runtime_error("sea_grid: bad number '" + std::string(s) + "'");
  }
  return v;
}

/// Degrees east from `a` to `b`, the short way.
[[nodiscard]] double east(double a, double b) noexcept {
  double d = std::fmod(b - a, 360.0);
  if (d > 180.0) d -= 360.0;
  if (d < -180.0) d += 360.0;
  return d;
}

[[nodiscard]] double wrapped(double lon) noexcept {
  return lon > 180.0 ? lon - 360.0 : (lon < -180.0 ? lon + 360.0 : lon);
}

[[nodiscard]] double leg_km(const SeaSpot& a, const SeaSpot& b) noexcept {
  return distance_km(a.lat, a.lon, b.lat, b.lon);
}

} // namespace

const SeaSpot* SeaGrid::port(std::uint32_t region) const noexcept {
  return region < has_port_.size() && has_port_[region] ? &ports_[region] : nullptr;
}

std::size_t SeaGrid::port_count() const noexcept {
  return static_cast<std::size_t>(std::count(has_port_.begin(), has_port_.end(), std::uint8_t{1}));
}

int SeaGrid::row_of(double lat) const noexcept {
  return std::clamp(static_cast<int>(std::floor((90.0 - lat) / cell_)), 0, rows_ - 1);
}

int SeaGrid::col_of(double lon) const noexcept {
  const int c = static_cast<int>(std::floor((lon + 180.0) / cell_)) % cols_;
  return c < 0 ? c + cols_ : c;
}

SeaSpot SeaGrid::center(int cell) const noexcept {
  return {90.0 - (cell / cols_ + 0.5) * cell_, (cell % cols_ + 0.5) * cell_ - 180.0};
}

bool SeaGrid::water(double lat, double lon) const noexcept {
  return !water_.empty() &&
         water_[static_cast<std::size_t>(row_of(lat)) * static_cast<std::size_t>(cols_) +
                static_cast<std::size_t>(col_of(lon))] != 0;
}

int SeaGrid::nearest_water(SeaSpot at) const noexcept {
  const int r0 = row_of(at.lat);
  const int c0 = col_of(at.lon);
  int best = -1;
  double best_km = std::numeric_limits<double>::infinity();
  for (int ring = 0; ring <= 10; ++ring) {
    for (int dr = -ring; dr <= ring; ++dr) {
      const int r = r0 + dr;
      if (r < 0 || r >= rows_) continue;
      const int step = std::abs(dr) == ring ? 1 : std::max(1, 2 * ring);
      for (int dc = -ring; dc <= ring; dc += step) {
        const int cell = r * cols_ + ((c0 + dc) % cols_ + cols_) % cols_;
        if (!water_[static_cast<std::size_t>(cell)]) continue;
        const double km = leg_km(at, center(cell));
        if (km < best_km) {
          best_km = km;
          best = cell;
        }
      }
    }
    if (best >= 0) return best;
  }
  return -1;
}

bool SeaGrid::clear_line(SeaSpot a, SeaSpot b, const std::vector<std::uint8_t>& zone) const {
  const double dlat = b.lat - a.lat;
  const double dlon = east(a.lon, b.lon);
  const int steps =
      std::max(1, static_cast<int>(std::ceil(std::max(std::abs(dlat), std::abs(dlon)) / cell_ * 4.0)));
  for (int i = 0; i <= steps; ++i) {
    const double t = static_cast<double>(i) / steps;
    const auto cell = static_cast<std::size_t>(row_of(a.lat + dlat * t)) * static_cast<std::size_t>(cols_) +
                      static_cast<std::size_t>(col_of(a.lon + dlon * t));
    if (!water_[cell] || (!zone.empty() && zone[cell])) return false;
  }
  return true;
}

SeaRoute SeaGrid::route(SeaSpot from, SeaSpot to, std::span<const SeaSpot> shut) const {
  SeaRoute out;
  if (water_.empty()) return out;
  const int start = nearest_water(from);
  const int goal = nearest_water(to);
  if (start < 0 || goal < 0) return out;
  const auto size = water_.size();

  // The water around shut straits.
  std::vector<std::uint8_t> zone;
  if (!shut.empty()) {
    zone.assign(size, 0);
    const int reach = static_cast<int>(std::ceil(k_strait_radius_km / k_km_per_degree / cell_));
    for (const auto& s : shut) {
      const int r0 = row_of(s.lat);
      const int c0 = col_of(s.lon);
      const int wide = std::min(cols_ / 2, static_cast<int>(std::ceil(
                                               reach / std::max(0.05, std::cos(s.lat * k_rad)))) + 1);
      for (int r = std::max(0, r0 - reach - 1); r <= std::min(rows_ - 1, r0 + reach + 1); ++r) {
        for (int dc = -wide; dc <= wide; ++dc) {
          const int cell = r * cols_ + ((c0 + dc) % cols_ + cols_) % cols_;
          if (leg_km(s, center(cell)) <= k_strait_radius_km) zone[static_cast<std::size_t>(cell)] = 1;
        }
      }
    }
  }
  const auto in_zone = [&](int cell) {
    return !zone.empty() && zone[static_cast<std::size_t>(cell)] != 0;
  };
  const bool may_cross = in_zone(start) || in_zone(goal);
  // A port inside a shut strait can still be reached, by as little of that
  // water as possible.
  constexpr double k_zone_cost = 1000.0;

  std::vector<double> sin_lat(static_cast<std::size_t>(rows_));
  std::vector<double> cos_lat(static_cast<std::size_t>(rows_));
  for (int r = 0; r < rows_; ++r) {
    const double lat = (90.0 - (r + 0.5) * cell_) * k_rad;
    sin_lat[static_cast<std::size_t>(r)] = std::sin(lat);
    cos_lat[static_cast<std::size_t>(r)] = std::cos(lat);
  }
  std::vector<double> cos_lon(static_cast<std::size_t>(cols_));
  for (int c = 0; c < cols_; ++c) cos_lon[static_cast<std::size_t>(c)] = std::cos(c * cell_ * k_rad);
  const int goal_row = goal / cols_;
  const int goal_col = goal % cols_;
  const auto left = [&](int cell) {
    const auto r = static_cast<std::size_t>(cell / cols_);
    const auto dc = static_cast<std::size_t>(std::abs(cell % cols_ - goal_col));
    const double c = sin_lat[r] * sin_lat[static_cast<std::size_t>(goal_row)] +
                     cos_lat[r] * cos_lat[static_cast<std::size_t>(goal_row)] * cos_lon[dc];
    // Slightly under the true distance, so rounding can't make it an overestimate.
    return 0.995 * 6371.0 * std::acos(std::clamp(c, -1.0, 1.0));
  };

  constexpr float k_far = std::numeric_limits<float>::infinity();
  std::vector<float> km(size, k_far);
  std::vector<std::int8_t> came(size, -1);
  static constexpr int k_dr[8] = {-1, 1, 0, 0, -1, -1, 1, 1};
  static constexpr int k_dc[8] = {0, 0, -1, 1, -1, 1, -1, 1};
  const double down = cell_ * k_km_per_degree;
  using Item = std::pair<float, int>;
  std::priority_queue<Item, std::vector<Item>, std::greater<>> open;
  km[static_cast<std::size_t>(start)] = 0.0f;
  open.emplace(static_cast<float>(left(start)), start);
  std::vector<std::uint8_t> done(size, 0);
  while (!open.empty()) {
    const int at = open.top().second;
    open.pop();
    if (done[static_cast<std::size_t>(at)]) continue;
    done[static_cast<std::size_t>(at)] = 1;
    if (at == goal) break;
    const int r = at / cols_;
    const int c = at % cols_;
    const double across = down * cos_lat[static_cast<std::size_t>(r)];
    for (int d = 0; d < 8; ++d) {
      const int nr = r + k_dr[d];
      if (nr < 0 || nr >= rows_) continue;
      const int nc = (c + k_dc[d] + cols_) % cols_;
      const int next = nr * cols_ + nc;
      if (!water_[static_cast<std::size_t>(next)] || done[static_cast<std::size_t>(next)]) continue;
      // No slipping between two corners of land.
      if (d >= 4 && (!water_[static_cast<std::size_t>(r * cols_ + nc)] ||
                     !water_[static_cast<std::size_t>(nr * cols_ + c)])) {
        continue;
      }
      double step = d < 2 ? down : (d < 4 ? across : std::sqrt(down * down + across * across));
      if (in_zone(next)) {
        if (!may_cross) continue;
        step *= k_zone_cost;
      }
      const float total = km[static_cast<std::size_t>(at)] + static_cast<float>(step);
      if (total < km[static_cast<std::size_t>(next)]) {
        km[static_cast<std::size_t>(next)] = total;
        came[static_cast<std::size_t>(next)] = static_cast<std::int8_t>(d);
        open.emplace(total + static_cast<float>(left(next)), next);
      }
    }
  }
  if (!done[static_cast<std::size_t>(goal)]) return out;

  std::vector<SeaSpot> cells;
  for (int at = goal;;) {
    cells.push_back(center(at));
    const int d = came[static_cast<std::size_t>(at)];
    if (at == start || d < 0) break;
    at = (at / cols_ - k_dr[d]) * cols_ + (at % cols_ - k_dc[d] + cols_) % cols_;
  }
  std::reverse(cells.begin(), cells.end());

  // Straighten it: from each spot, the farthest one in plain sight that isn't
  // a longer way.
  out.points.push_back(from);
  std::size_t i = 0;
  if (!(from == cells.front())) out.points.push_back(cells.front());
  while (i + 1 < cells.size()) {
    std::size_t best = i + 1;
    double sailed = leg_km(cells[i], cells[i + 1]);
    for (std::size_t j = i + 2; j < cells.size(); ++j) {
      sailed += leg_km(cells[j - 1], cells[j]);
      const double dlat = std::abs(cells[j].lat - cells[i].lat);
      const double dlon = std::abs(east(cells[i].lon, cells[j].lon));
      if (std::max(dlat, dlon) > k_max_leg) break;
      if (leg_km(cells[i], cells[j]) <= sailed && clear_line(cells[i], cells[j], zone)) best = j;
    }
    i = best;
    out.points.push_back(cells[i]);
  }
  if (!(to == out.points.back())) out.points.push_back(to);
  if (out.points.size() == 1) out.points.push_back(to);
  out.km = course_length_km(out.points);
  return out;
}

std::shared_ptr<const SeaGrid> parse_sea_grid(std::string_view text, const RegionMap& map) {
  auto grid = std::make_shared<SeaGrid>();
  grid->ports_.resize(map.regions.size());
  grid->has_port_.assign(map.regions.size(), 0);
  for (auto line : split(text, '\n')) {
    if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
    if (line.empty() || line.front() == '#') continue;
    const auto f = split(line, ',');
    if (f[0] == "grid" && f.size() == 3 && grid->rows_ == 0) {
      grid->rows_ = number<int>(f[1]);
      grid->cols_ = number<int>(f[2]);
      if (grid->rows_ < 2 || grid->rows_ > 3600 || grid->cols_ != 2 * grid->rows_) {
        throw std::runtime_error("sea_grid: bad size");
      }
      grid->cell_ = 180.0 / grid->rows_;
      grid->water_.assign(static_cast<std::size_t>(grid->rows_) * static_cast<std::size_t>(grid->cols_), 0);
    } else if (f[0] == "row" && f.size() == 3 && grid->rows_ > 0) {
      const int row = number<int>(f[1]);
      if (row < 0 || row >= grid->rows_) throw std::runtime_error("sea_grid: no such row");
      int at = 0;
      bool wet = false;
      for (const auto run : split(f[2], ';')) {
        const int n = number<int>(run);
        if (n < 0 || n > grid->cols_ - at) throw std::runtime_error("sea_grid: row too long");
        if (wet) {
          std::fill_n(grid->water_.begin() + static_cast<std::ptrdiff_t>(row) * grid->cols_ + at, n,
                      std::uint8_t{1});
        }
        at += n;
        wet = !wet;
      }
      if (at != grid->cols_) throw std::runtime_error("sea_grid: row too short");
    } else if (f[0] == "port" && f.size() == 4) {
      const auto i = map.index(f[1]);
      if (i == k_no_region) continue;
      grid->ports_[i] = {number<double>(f[2]), number<double>(f[3])};
      grid->has_port_[i] = 1;
    } else {
      throw std::runtime_error("sea_grid: bad row '" + std::string(line.substr(0, 40)) + "'");
    }
  }
  return grid;
}

double course_length_km(std::span<const SeaSpot> course) noexcept {
  double km = 0.0;
  for (std::size_t i = 1; i < course.size(); ++i) km += leg_km(course[i - 1], course[i]);
  return km;
}

SeaSpot course_at(std::span<const SeaSpot> course, double km) noexcept {
  if (course.empty()) return {};
  if (!(km > 0.0)) return course.front();
  for (std::size_t i = 1; i < course.size(); ++i) {
    const double leg = leg_km(course[i - 1], course[i]);
    if (km < leg) {
      const double t = km / leg;
      const auto& a = course[i - 1];
      return {a.lat + (course[i].lat - a.lat) * t,
              wrapped(a.lon + east(a.lon, course[i].lon) * t)};
    }
    km -= leg;
  }
  return course.back();
}

} // namespace gsg
