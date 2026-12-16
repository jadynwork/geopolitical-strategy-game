#pragma once

#include "gsg/borders/segments.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace gsg::borders {

// One side of a unique border segment.
struct SegmentSide {
  bool is_ocean = false;     // true ⇒ no land entity (coast / unmatched)
  std::string iso;           // ADM0 ISO when land; empty when ocean
  std::string region_id;     // ADM1 id when known; empty otherwise
};

// Left/right entities for one segment (same order as BorderSegmentIndex).
struct SegmentSidePair {
  SegmentSide left{};
  SegmentSide right{};
};

// Sidecar of per-segment sides (see SIDES.md).
// File: segment_sides.gsbd next to border_segments.gsbsm.
// Does not modify segment geometry packs.
class SegmentSideIndex {
 public:
  static SegmentSideIndex load(const std::string& path);
  static SegmentSideIndex load_lod(const std::string& data_dir, int level);

  int level() const { return level_; }
  const std::string& snapshot() const { return snapshot_; }
  std::size_t size() const { return sides_.size(); }
  const SegmentSidePair& at(std::size_t i) const { return sides_.at(i); }
  const std::vector<SegmentSidePair>& sides() const { return sides_; }

 private:
  int level_ = 0;
  std::string snapshot_;
  std::vector<SegmentSidePair> sides_;
};

// Build segment_sides.gsbd from an existing BorderSegmentIndex + Dataset
// (region → country map). Does not rewrite segment geometry.
void write_segment_sides(const BorderSegmentIndex& segments,
                         const Dataset& dataset, int level,
                         const std::string& out_path);

}  // namespace gsg::borders
