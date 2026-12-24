#pragma once

#include "gsg/globe/border_overlay.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace gsg::globe {

/// Tells which countries or regions a point is in.
///
/// Outlines run to millions of points. Each ring is cut into short stretches
/// once, and a point is only checked against the few that pass its latitude,
/// so this can be asked on every frame.
///
/// `outlines` holds each place's rings by id and must outlive this. A ring
/// inside another is a hole, or an island in that hole. No ring runs across
/// the date line: the border data is cut there. Safe to use from several
/// threads at once.
class OutlineIndex {
public:
  using Outlines = std::unordered_map<std::string, std::vector<LatLonRing>>;

  explicit OutlineIndex(const Outlines& outlines);

  /// Ids of the places a point is in. Where places overlap, the one with the
  /// smallest ring around the point comes first.
  [[nodiscard]] std::vector<std::string_view> at(double latitude_deg, double longitude_deg) const;

  struct Near {
    std::string_view id;
    /// The middle of the ring that was near.
    double latitude_deg = 0.0;
    double longitude_deg = 0.0;
  };
  /// The nearest place within `reach_km` of a point, among those whose largest
  /// ring is at most `size_km` across. A place with a larger ring can be hit
  /// there, so its islets do not count. Goes by the rings' boxes. Empty when
  /// there is none.
  [[nodiscard]] std::optional<Near> small_near(double latitude_deg, double longitude_deg,
                                               double reach_km, double size_km) const;

private:
  struct Ring {
    const std::vector<LatLon>* points = nullptr;
    double area = 0.0; // in square degrees, to compare rings by
    float south = 0.f;
    float north = 0.f;
    float west = 0.f;
    float east = 0.f;
    std::uint32_t place = 0;         // index into ids_
    std::uint32_t first_stretch = 0; // index into stretches_
  };
  /// The latitudes that some edges in a row pass.
  struct Stretch {
    float south = 0.f;
    float north = 0.f;
  };

  void add(const std::vector<LatLon>& points, std::uint32_t place);
  void build_cells();
  [[nodiscard]] bool around(const Ring& ring, double lat, double lon) const;

  std::vector<std::string_view> ids_;
  std::vector<double> sizes_; // of each place's largest ring, in km across
  std::vector<Ring> rings_; // place by place
  std::vector<Stretch> stretches_;
  /// The rings whose box touches each 1 by 1 degree cell: those of cell c are
  /// cell_rings_[cell_start_[c]] up to cell_rings_[cell_start_[c + 1]].
  std::vector<std::uint32_t> cell_start_;
  std::vector<std::uint32_t> cell_rings_;
};

} // namespace gsg::globe
