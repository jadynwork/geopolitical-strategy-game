#pragma once

// Administrative areas (first-level regions: states, provinces, oblasts) and
// fitting a theater's sectors to them, so the sector map keeps real borders:
// no sector crosses a state or country line, and each area is split into its
// own sections.

#include "gsg/terrain/terrain.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace gsg::terrain {

struct AdminArea {
  std::string name;     ///< e.g. "Kharkiv Oblast"
  std::string country;  ///< ISO alpha-3
  std::vector<std::vector<LatLon>> rings;
  double west = 0.0;
  double south = 0.0;
  double east = 0.0;
  double north = 0.0;
};

/// Every admin area, simplified for sector maps, with a coarse bucket index.
class AdminSet {
public:
  /// Adds an area. Rings are thinned to about `min_step_deg` between points.
  void add(std::string name, std::string country,
           const std::vector<std::vector<LatLon>>& rings,
           double min_step_deg = 0.0025);
  /// Builds the lookup index; call once after the last add.
  void finish();
  /// Areas whose box overlaps the given one.
  void query(double west, double south, double east, double north,
             std::vector<std::uint32_t>& out) const;
  [[nodiscard]] const AdminArea& at(std::uint32_t i) const { return areas_[i]; }
  [[nodiscard]] std::size_t size() const noexcept { return areas_.size(); }
  [[nodiscard]] bool empty() const noexcept { return areas_.empty(); }

private:
  std::vector<AdminArea> areas_;
  std::vector<std::vector<std::uint32_t>> buckets_;  // 2 deg x 2 deg
};

/// Splits the theater's sectors along admin borders: each sector becomes one
/// piece per area it covers (tiny slivers dropped), labels move to each
/// piece, and the theater gets admin border edges and area name labels.
/// Sectors over no area (open sea) stay as they are.
void fit_sectors_to_admin(Theater& theater, const AdminSet& admin);

}  // namespace gsg::terrain
