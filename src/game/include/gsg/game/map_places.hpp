#pragma once

#include "gsg/borders/borders.hpp"
#include "gsg/borders/lookup.hpp"
#include "gsg/globe/border_overlay.hpp"
#include "gsg/globe/outline_index.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace gsg::game {

/// The countries and regions on the map: their outlines, and which of them a
/// point is in.
///
/// The game keeps the borders here and nowhere else. With 83 million points, a
/// second copy would take another 640 MB. Safe to use from several threads at
/// once.
class MapPlaces {
public:
  using Outlines = std::unordered_map<std::string, std::vector<globe::LatLonRing>>;

  /// Takes the outlines out of `dataset` ring by ring, so that both are never
  /// in memory whole. `members_csv` (region_members.csv) says which of the
  /// simulation's regions each region of the border data belongs to.
  MapPlaces(borders::Dataset dataset, const std::filesystem::path& members_csv);
  MapPlaces(const MapPlaces&) = delete;
  MapPlaces& operator=(const MapPlaces&) = delete;

  /// By ISO 3166 alpha-3 code.
  [[nodiscard]] const Outlines& countries() const { return countries_; }
  /// By the simulation's region id, or the border data's own id where the
  /// simulation has no such region.
  [[nodiscard]] const Outlines& regions() const { return regions_; }

  /// The country a point is in, and its region with an id as in `regions`.
  [[nodiscard]] borders::LookupResult at(double latitude_deg, double longitude_deg) const;

  struct Pick {
    borders::LookupResult place;
    double latitude_deg = 0.0;
    double longitude_deg = 0.0;
  };
  /// What a click at a point means when a pixel is `pixel_km` wide: the place
  /// there, or where that is water, one a few pixels away that is all too small
  /// to hit, with the spot moved onto it.
  [[nodiscard]] Pick pick(double latitude_deg, double longitude_deg, double pixel_km) const;

private:
  struct Region {
    std::string name;
    std::string country; // ISO code
  };

  Outlines countries_;
  Outlines regions_;
  std::unordered_map<std::string, std::string> country_names_;
  std::unordered_map<std::string, Region> region_names_;
  std::optional<globe::OutlineIndex> country_index_;
  std::optional<globe::OutlineIndex> region_index_;
};

} // namespace gsg::game
