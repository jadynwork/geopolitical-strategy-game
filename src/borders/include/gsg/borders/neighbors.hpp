#pragma once

#include <string>
#include <vector>

namespace gsg::borders {

struct RegionRef {
  std::string iso;
  std::string region_id;
};

// Land-neighbor graph loaded from data/borders/neighbors.txt (GSGBNEIGHBORS).
class NeighborGraph {
 public:
  // Throws std::runtime_error with a clear message on file/format errors.
  static NeighborGraph load(const std::string& path);

  // Sorted ISO-3166-1 alpha-3 neighbors sharing a land border. Empty for
  // islands / entities with no detected land neighbors.
  std::vector<std::string> country_neighbors(const std::string& iso) const;

  // Sorted ADM1 neighbors (may include regions in other countries).
  std::vector<RegionRef> region_neighbors(const std::string& iso,
                                          const std::string& region_id) const;

  std::size_t country_count() const { return country_count_; }
  std::size_t region_count() const { return region_count_; }
  std::size_t country_edge_count() const { return country_edges_; }
  std::size_t region_edge_count() const { return region_edges_; }
  double cell_degrees() const { return cell_degrees_; }
  int min_shared_cells() const { return min_shared_cells_; }

 private:
  double cell_degrees_ = 0.001;
  int min_shared_cells_ = 2;
  std::size_t country_count_ = 0;
  std::size_t region_count_ = 0;
  std::size_t country_edges_ = 0;
  std::size_t region_edges_ = 0;

  // Parallel arrays keyed by sorted unique ids.
  std::vector<std::string> country_isos_;
  std::vector<std::vector<std::string>> country_neighbors_;

  std::vector<RegionRef> region_keys_;
  std::vector<std::vector<RegionRef>> region_neighbors_;

  static std::size_t find_country(const std::vector<std::string>& isos,
                                  const std::string& iso);
  static std::size_t find_region(const std::vector<RegionRef>& keys,
                                 const std::string& iso,
                                 const std::string& region_id);
};

}  // namespace gsg::borders
