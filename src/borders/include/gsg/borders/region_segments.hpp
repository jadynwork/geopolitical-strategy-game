#pragma once

#include "gsg/borders/borders.hpp"
#include "gsg/borders/segments.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace gsg::borders {

// Per-region index of unique ADM1 border segments (shared + coast-like).
// Segment indices refer to BorderSegmentIndex for the same LOD.
// Identity is (parent ISO, region id) — same as SegmentSideIndex.
// Sidecar: region_segments.gsbri (see REGION_SEGMENTS.md).
// Does not modify packs, segment geometry, sides, or country index.
class RegionSegmentIndex {
 public:
  static RegionSegmentIndex load(const std::string& path);
  static RegionSegmentIndex load_lod(const std::string& data_dir, int level);

  int level() const { return level_; }
  const std::string& snapshot() const { return snapshot_; }
  std::size_t region_count() const { return keys_.size(); }

  struct Key {
    std::string iso;
    std::string region_id;
  };
  const std::vector<Key>& keys() const { return keys_; }

  // Unique ADM1 (RegionInternal) segment indices where this region is on
  // either side. Empty if unknown. Indices ascending and unique.
  const std::vector<std::uint32_t>& segments_for(
      const std::string& iso, const std::string& region_id) const;

 private:
  int level_ = 0;
  std::string snapshot_;
  std::vector<Key> keys_;
  std::vector<std::vector<std::uint32_t>> lists_;
  std::vector<std::uint32_t> empty_;
};

// Build region_segments.gsbri from BorderSegmentIndex + Dataset
// (region → parent ISO). Only RegionInternal entries are indexed.
void write_region_segments(const BorderSegmentIndex& segments,
                           const Dataset& dataset, int level,
                           const std::string& out_path);

}  // namespace gsg::borders
