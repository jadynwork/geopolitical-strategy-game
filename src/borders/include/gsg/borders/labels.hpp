#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace gsg::borders {

struct LabelPoint {
  double lat = 0.0;
  double lon = 0.0;
};

struct RegionLabel {
  std::string iso;
  std::string region_id;
  LabelPoint point;
};

// Label anchors loaded from data/borders/labels.txt (GSGBLABELS).
// Each point is computed to lie inside the entity's largest polygon.
class LabelIndex {
 public:
  static LabelIndex load(const std::string& path);

  // Returns nullptr if the ISO is unknown.
  const LabelPoint* country_label(const std::string& iso) const;

  // Returns nullptr if the region key is unknown.
  const LabelPoint* region_label(const std::string& iso,
                                 const std::string& region_id) const;

  std::size_t country_count() const { return country_isos_.size(); }
  std::size_t region_count() const { return region_labels_.size(); }
  const std::string& method() const { return method_; }

 private:
  std::string method_;
  std::vector<std::string> country_isos_;
  std::vector<LabelPoint> country_points_;
  std::vector<RegionLabel> region_labels_;
};

}  // namespace gsg::borders
