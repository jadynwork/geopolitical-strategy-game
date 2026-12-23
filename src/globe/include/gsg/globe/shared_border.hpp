#pragma once

#include "gsg/globe/border_overlay.hpp"

#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace gsg::globe {

/// How far apart two outlines may run and still count as one border, in
/// degrees of latitude (about 11 km). Countries' outlines come from separate
/// surveys, so a border both share is rarely the same line twice.
inline constexpr float k_shared_border_gap_deg = 0.1f;

/// Seen from higher than this (globe radii), the coarse lines are enough.
inline constexpr float k_coarse_border_altitude = 0.15f;

/// The stretches of `a`'s outline that run along `b`'s, as open lines. Empty
/// when the two do not touch. Points closer than `spacing_deg` to the one
/// before are left out (0 keeps them all).
[[nodiscard]] std::vector<LatLonRing> shared_border(std::span<const LatLonRing> a,
                                                    std::span<const LatLonRing> b,
                                                    float spacing_deg = 0.f,
                                                    float gap_deg = k_shared_border_gap_deg);

/// The same lines as plain (latitude, longitude) pairs.
[[nodiscard]] std::vector<std::vector<std::pair<double, double>>> to_lat_lon_pairs(
    std::span<const LatLonRing> lines);

/// Borders between regions, worked out once per pair. `outlines` holds each
/// region's rings by id and must outlive this.
class SharedBorders {
public:
  using Outlines = std::unordered_map<std::string, std::vector<LatLonRing>>;

  explicit SharedBorders(const Outlines& outlines) : outlines_(&outlines) {}

  /// `coarse` drops detail that cannot be seen on the whole globe.
  [[nodiscard]] const std::vector<LatLonRing>& between(const std::string& a, const std::string& b,
                                                       bool coarse);

private:
  const Outlines* outlines_;
  std::unordered_map<std::string, std::vector<LatLonRing>> cache_[2];
};

} // namespace gsg::globe
