#pragma once

#include "gsg/data/load_error.hpp"
#include "gsg/data/types.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace gsg::data {

struct LoadResult {
  std::optional<WorldData> world;
  std::vector<LoadError> errors;

  bool ok() const { return world.has_value() && errors.empty(); }
};

/// Load countries and regions from `.gsd` text files.
///
/// @param countries_path Path to a countries.gsd (or equivalent) file
/// @param regions_path   Path to a regions.gsd (or equivalent) file
LoadResult load_world(std::string_view countries_path,
                      std::string_view regions_path);

}  // namespace gsg::data
