#pragma once

#include "gsg/borders/borders.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace gsg::borders {

// Result of a lat/lon containment query. `found == false` means open ocean
// (or otherwise outside every ADM0 polygon in the dataset).
struct LookupResult {
  bool found = false;
  std::string iso;
  std::string country_name;
  bool has_region = false;
  std::string region_id;
  std::string region_name;
};

struct IndexStats {
  std::size_t adm0_parts = 0;
  std::size_t adm1_parts = 0;
  std::size_t grid_cells = 0;
  std::size_t grid_entries = 0;
  // Wall time to build the index from an already-loaded Dataset (seconds).
  double build_seconds = 0.0;
};

// Spatial index over a loaded Dataset. The Dataset must outlive this index.
// Builds per-polygon bounding boxes plus a lon/lat grid so lookups do not scan
// every vertex of every country.
class BorderIndex {
 public:
  explicit BorderIndex(const Dataset& dataset);

  LookupResult query(double lat, double lon) const;

  const IndexStats& stats() const { return stats_; }

 private:
  struct BBox {
    double min_lon = 0;
    double max_lon = 0;
    double min_lat = 0;
    double max_lat = 0;
    bool covers_all_longitudes = false;
  };

  struct Part {
    std::uint32_t country_index = 0;
    std::int32_t region_index = -1;  // -1 => ADM0 part
    std::uint32_t exterior_ring = 0;
    std::vector<std::uint32_t> hole_rings;
    BBox bbox{};
  };

  const Dataset* dataset_ = nullptr;
  std::vector<Part> parts_;
  // Flat ring table parallel to a synthetic list built at index time for
  // ADM0 then each country's ADM1 rings — actually we index into Country/Region.
  // Ring access goes through country_index / region_index / ring indices on Part.

  // Grid covering lon [-180,180), lat [-90,90).
  int grid_lon_cells_ = 180;  // 2° cells
  int grid_lat_cells_ = 90;
  double cell_lon_ = 2.0;
  double cell_lat_ = 2.0;
  std::vector<std::vector<std::uint32_t>> grid_;  // ADM0 part indices only
  // Per-country list of ADM1 part indices into parts_.
  std::vector<std::vector<std::uint32_t>> region_parts_by_country_;
  IndexStats stats_{};

  const Ring& part_exterior(const Part& part) const;
  const Ring& part_hole(const Part& part, std::size_t hole_i) const;

  void add_feature_parts(std::uint32_t country_index, std::int32_t region_index,
                         const std::vector<Ring>& rings);
  void insert_part_into_grid(std::uint32_t part_index);
  bool point_in_part(const Part& part, double lat, double lon) const;
};

}  // namespace gsg::borders
