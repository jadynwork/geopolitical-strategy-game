#pragma once

#include "gsg/borders/borders.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace gsg::borders {

// Distinguishes country outlines (draw strong) from internal ADM1 borders.
enum class SegmentKind : std::uint8_t {
  CountryLand = 0,     // shared by two ADM0 polygons (e.g. USA–Canada)
  CountryCoast = 1,    // ADM0 edge belonging to one polygon only
  RegionInternal = 2,  // ADM1 edge not coincident with any ADM0 edge
};

struct SegmentPoint {
  double lon = 0.0;
  double lat = 0.0;
};

// One deduplicated polyline (merged collinear-degree-2 chains of unique edges).
struct BorderSegment {
  SegmentKind kind = SegmentKind::CountryCoast;
  std::string a_iso;           // primary / left owner (always set for country)
  std::string b_iso;           // second ADM0 owner when CountryLand; else empty
  std::string a_region_id;     // set for RegionInternal
  std::string b_region_id;     // second ADM1 owner when shared; else empty
  std::vector<SegmentPoint> points;
};

struct SegmentStats {
  std::uint64_t adm0_raw_edges = 0;
  std::uint64_t adm0_unique_edges = 0;
  std::uint64_t adm1_raw_edges = 0;
  std::uint64_t adm1_unique_edges = 0;
  std::uint64_t country_segments = 0;
  std::uint64_t region_segments = 0;
};

// Sidecar of unique border segments for one LOD (see SEGMENTS.md).
// File: border_segments.gsbs next to that level's manifest.
class BorderSegmentIndex {
 public:
  static BorderSegmentIndex load(const std::string& path);
  static BorderSegmentIndex load_lod(const std::string& data_dir, int level);

  int level() const { return level_; }
  const std::string& snapshot() const { return snapshot_; }
  const SegmentStats& stats() const { return stats_; }

  std::size_t size() const { return segments_.size(); }
  const BorderSegment& at(std::size_t i) const { return segments_.at(i); }
  const std::vector<BorderSegment>& segments() const { return segments_; }

  // Country outlines only (land + coast).
  std::vector<std::size_t> country_indices() const;
  // Internal ADM1 borders only.
  std::vector<std::size_t> region_internal_indices() const;

 private:
  int level_ = 0;
  std::string snapshot_;
  SegmentStats stats_{};
  std::vector<BorderSegment> segments_;
};

// Build and write border_segments.gsbsm (+ segment_packs/) for a dataset.
SegmentStats write_border_segments(const Dataset& dataset, int level,
                                   const std::string& out_manifest_path);

}  // namespace gsg::borders
