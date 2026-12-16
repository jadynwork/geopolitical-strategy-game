#pragma once

#include "gsg/borders/borders.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace gsg::borders {

struct FillVertex {
  double lon = 0.0;  // degrees; may be outside [-180,180] for antimeridian continuity
  double lat = 0.0;
};

// Indexed triangle mesh in lon/lat (CCW winding in the unwrapped plane).
struct FillMesh {
  std::vector<FillVertex> vertices;
  std::vector<std::uint32_t> indices;  // triples
  std::size_t triangle_count() const { return indices.size() / 3; }
  bool empty() const { return indices.empty(); }
};

// Sidecar fill meshes for ADM0 countries and ADM1 regions (see FILL.md).
// File: fill_meshes.gsbfm + fill_packs/*.gsbf. Does not modify packs/segments/etc.
class FillMeshIndex {
 public:
  static FillMeshIndex load(const std::string& manifest_path);
  static FillMeshIndex load_lod(const std::string& data_dir, int level);

  int level() const { return level_; }
  const std::string& snapshot() const { return snapshot_; }

  // ADM0 country fill; empty mesh if ISO unknown / no triangles.
  const FillMesh& triangles_for(const std::string& iso) const;
  // ADM1 region fill; empty if unknown.
  const FillMesh& triangles_for(const std::string& iso,
                                const std::string& region_id) const;

  std::size_t country_mesh_count() const { return country_keys_.size(); }
  std::size_t region_mesh_count() const { return region_keys_.size(); }

 private:
  int level_ = 0;
  std::string snapshot_;
  FillMesh empty_;
  std::vector<std::string> country_keys_;  // sorted ISO
  std::vector<FillMesh> country_meshes_;
  struct RegionKey {
    std::string iso;
    std::string region_id;
  };
  std::vector<RegionKey> region_keys_;  // sorted
  std::vector<FillMesh> region_meshes_;
};

// Triangulate one LOD and write fill_meshes.gsbfm (+ fill_packs/).
void write_fill_meshes(const Dataset& dataset, int level,
                       const std::string& out_manifest_path);

}  // namespace gsg::borders
