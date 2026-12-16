#pragma once

#include <string>
#include <vector>

namespace gsg::data {

/// A sovereign country entry loaded from world data.
///
/// First playable slice will also need (not loaded yet as live systems):
/// population, economy strength, budget, and national approval.
struct Country {
  std::string id;              ///< Stable modder id, e.g. "usa"
  std::string name;            ///< Display name
  std::string iso2;            ///< ISO-3166-1 alpha-2 style code (identifier)
  std::string capital_region;  ///< Region id of the capital
};

/// A subnational region. Regions are the unit of unrest / regional mood.
///
/// First playable slice will also need regional mood (and later population /
/// local economy hooks). `unrest` is the placeholder seed for that mood axis.
struct Region {
  std::string id;       ///< Stable modder id, e.g. "usa_dc"
  std::string country;  ///< Owning country id
  std::string name;     ///< Display name
  double unrest = 0.0;  ///< Placeholder unrest in [0, 1]
};

/// Full world content snapshot produced by the loader.
struct WorldData {
  std::vector<Country> countries;
  std::vector<Region> regions;
};

}  // namespace gsg::data
