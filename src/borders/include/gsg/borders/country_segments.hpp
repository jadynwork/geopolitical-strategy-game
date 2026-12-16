#pragma once

#include "gsg/borders/segments.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace gsg::borders {

// Per-country index of unique ADM0 border segments (land + coast).
// Segment indices refer to BorderSegmentIndex for the same LOD.
// Sidecar: country_segments.gsbci (see COUNTRY_SEGMENTS.md).
// Does not modify packs, segment geometry, or segment-sides files.
class CountrySegmentIndex {
 public:
  static CountrySegmentIndex load(const std::string& path);
  static CountrySegmentIndex load_lod(const std::string& data_dir, int level);

  int level() const { return level_; }
  const std::string& snapshot() const { return snapshot_; }
  std::size_t country_count() const { return isos_.size(); }

  // Sorted unique ISO list present in the index.
  const std::vector<std::string>& isos() const { return isos_; }

  // Unique ADM0 segment indices where this country is on either side
  // (shared land borders and coastlines). Empty if ISO unknown.
  // Indices are ascending and unique.
  const std::vector<std::uint32_t>& segments_for(const std::string& iso) const;

 private:
  int level_ = 0;
  std::string snapshot_;
  std::vector<std::string> isos_;
  std::vector<std::vector<std::uint32_t>> lists_;
  std::vector<std::uint32_t> empty_;
};

// Build country_segments.gsbci from an existing BorderSegmentIndex.
// Only CountryLand / CountryCoast entries are indexed.
void write_country_segments(const BorderSegmentIndex& segments, int level,
                            const std::string& out_path);

}  // namespace gsg::borders
