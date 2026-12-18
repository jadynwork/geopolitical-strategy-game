#pragma once

// Natural Earth map features (rivers, roads, lakes, urban areas, airports,
// towns) packed by data/terrain/tools/build_features.py. Used to draw the
// synthesized sector map of any region and to name sectors.

#include <cstdint>
#include <string>
#include <vector>

namespace gsg::terrain {

enum class FeatureKind : std::uint8_t {
  River = 1,
  Road = 2,
  Lake = 3,
  Urban = 4,
  Airport = 5,
  Town = 6,
  Railway = 7,
};

struct Feature {
  FeatureKind kind = FeatureKind::River;
  /// River: scalerank (0 biggest). Road: 0 major, 1 secondary, 2 other.
  /// Airport: 0 major, 1 mid, 2 small, 3 military. Town: scalerank.
  std::uint8_t klass = 0;
  std::string name;
  /// Points as (lon, lat) degrees. Lines are open; lake and urban rings are
  /// closed implicitly. Airports and towns have one point.
  std::vector<double> lon;
  std::vector<double> lat;
  double west = 0, south = 0, east = 0, north = 0;  ///< Bounding box
};

class FeatureSet {
public:
  /// Load features.bin. Returns false and fills `error` on failure.
  [[nodiscard]] bool load(const std::string& path, std::string& error);
  [[nodiscard]] bool loaded() const noexcept { return !features_.empty(); }

  /// Indices of features whose bounding box meets the box (degrees).
  void query(double west, double south, double east, double north,
             std::vector<std::uint32_t>& out) const;

  [[nodiscard]] const Feature& at(std::uint32_t i) const { return features_[i]; }
  [[nodiscard]] std::size_t size() const noexcept { return features_.size(); }

  /// Add a feature directly (tests). Call `index()` after adding.
  void add(Feature f);
  void index();

private:
  std::vector<Feature> features_;
  // 1 x 1 degree buckets (360 x 180) of feature indices.
  std::vector<std::vector<std::uint32_t>> buckets_;
};

}  // namespace gsg::terrain
