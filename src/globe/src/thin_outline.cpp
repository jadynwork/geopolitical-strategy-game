#include "gsg/globe/thin_outline.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace gsg::globe {
namespace {

constexpr float k_metres_per_degree = 111'195.f;
constexpr float k_degrees_per_radian = 180.f / std::numbers::pi_v<float>;

/// From one point to another in degrees of latitude, east and north.
struct Step {
  float x = 0.f;
  float y = 0.f;
};

[[nodiscard]] float cross(Step a, Step b) noexcept { return a.x * b.y - a.y * b.x; }

/// How much shorter a degree of longitude is than one of latitude.
[[nodiscard]] float narrowing_at(LatLon at) noexcept {
  return std::max(0.02f, std::cos(at.latitude_deg / k_degrees_per_radian));
}

/// A straight line on a globe bends away from the one on a map: from one point
/// of a parallel to another it runs nearer to the pole. This long, in degrees,
/// it does so by a quarter of the tolerance.
[[nodiscard]] float longest_straight(float narrowing, float tolerance) noexcept {
  const float bend = std::sqrt(1.f - narrowing * narrowing) / narrowing + 0.05f;
  return std::min(3.f, std::sqrt(2.f * k_degrees_per_radian * tolerance / bend));
}

[[nodiscard]] Step step(LatLon from, LatLon to, float narrowing) noexcept {
  return {(to.longitude_deg - from.longitude_deg) * narrowing,
          to.latitude_deg - from.latitude_deg};
}

[[nodiscard]] float length(Step s) noexcept { return std::sqrt(s.x * s.x + s.y * s.y); }

/// The last point that a straight line from `from` can go to and still pass
/// within `tolerance` of every point on the way.
[[nodiscard]] std::size_t farthest_reach(std::span<const LatLon> points, std::size_t from,
                                         float tolerance, float longest_line) {
  const LatLon start = points[from];
  const float narrowing = narrowing_at(start);
  const float longest = std::min(longest_line, longest_straight(narrowing, tolerance));
  // The directions between these two pass every point so far closely enough.
  Step right;
  Step left;
  bool aimed = false;
  float farthest = 0.f;
  std::size_t next = from + 1;
  for (; next < points.size(); ++next) {
    const Step to = step(start, points[next], narrowing);
    const float distance = length(to);
    // Also stop where the outline has turned back, or the line would cut off
    // the headland behind it.
    if (distance > longest || distance + tolerance * 0.5f < farthest) {
      break;
    }
    if (aimed && (cross(right, to) < 0.f || cross(left, to) > 0.f)) {
      break;
    }
    farthest = std::max(farthest, distance);
    if (distance <= tolerance) {
      continue;
    }
    const float sine = tolerance / distance;
    const float cosine = std::sqrt(1.f - sine * sine);
    const Step to_right{to.x * cosine + to.y * sine, to.y * cosine - to.x * sine};
    const Step to_left{to.x * cosine - to.y * sine, to.y * cosine + to.x * sine};
    if (!aimed || cross(right, to_right) > 0.f) {
      right = to_right;
    }
    if (!aimed || cross(left, to_left) < 0.f) {
      left = to_left;
    }
    aimed = true;
  }
  return std::max(from + 1, next - 1);
}

} // namespace

std::size_t count_points(std::span<const LatLonRing> rings) noexcept {
  std::size_t n = 0;
  for (const auto& ring : rings) {
    n += ring.points.size();
  }
  return n;
}

std::vector<LatLonRing> thin_outline(std::span<const LatLonRing> rings, float tolerance_m,
                                     float longest_line_m) {
  const float tolerance = tolerance_m / k_metres_per_degree;
  const float longest_line = longest_line_m / k_metres_per_degree;
  std::vector<LatLonRing> out;
  out.reserve(rings.size());
  const LatLonRing* longest = nullptr;
  std::vector<LatLon> kept;
  for (const auto& ring : rings) {
    const std::span<const LatLon> points = ring.points;
    if (points.empty()) {
      continue;
    }
    if (!longest || points.size() > longest->points.size()) {
      longest = &ring;
    }
    kept.assign(1, points.front());
    const float narrowing = narrowing_at(points.front());
    bool islet = true;
    for (std::size_t at = 0; at + 1 < points.size();) {
      at = farthest_reach(points, at, tolerance, longest_line);
      kept.push_back(points[at]);
      islet = islet && length(step(points.front(), points[at], narrowing)) <= tolerance;
    }
    if (!islet) {
      out.emplace_back().points.assign(kept.begin(), kept.end());
    }
  }
  if (out.empty() && longest) {
    const auto& points = longest->points;
    out.push_back({{points.front(), points[points.size() / 3], points[points.size() * 2 / 3],
                    points.back()}});
  }
  return out;
}

std::vector<LatLonRing> thin_outline_to(std::span<const LatLonRing> rings,
                                        std::size_t most_points) {
  constexpr float k_line_per_tolerance = 200.f;
  float tolerance_m = 5.f;
  auto out = thin_outline(rings, tolerance_m, tolerance_m * k_line_per_tolerance);
  for (auto n = count_points(out); n > most_points && tolerance_m < 10'000.f; n = count_points(out)) {
    // The points fall no faster than the tolerance rises, so go straight to the
    // first one that could be enough.
    tolerance_m *= std::max(1.25f, static_cast<float>(n) / static_cast<float>(most_points));
    out = thin_outline(rings, tolerance_m, tolerance_m * k_line_per_tolerance);
  }
  return out;
}

} // namespace gsg::globe
