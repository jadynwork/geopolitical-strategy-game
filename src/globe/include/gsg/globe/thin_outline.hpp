#pragma once

#include "gsg/globe/border_overlay.hpp"

#include <cstddef>
#include <span>
#include <vector>

namespace gsg::globe {

/// The outline with every point left out that a straight line passes within
/// about `tolerance_m` metres of. The points that stay are not moved. Islets
/// smaller than the tolerance go, unless there is nothing else.
///
/// No line gets longer than `longest_line_m`. Lines that are drawn on the hills
/// need points to follow them, however straight the border is.
///
/// Border data has a point every few metres of coast: 19.5 million for the
/// countries, of which one in eighteen is enough for lines within 200 m.
[[nodiscard]] std::vector<LatLonRing> thin_outline(std::span<const LatLonRing> rings,
                                                   float tolerance_m, float longest_line_m);

/// The outline with no more than `most_points` points, thinned by as little as
/// that takes and by at least 5 m, which is less than a pixel at any zoom. No
/// line gets longer than 200 times that, 1 km at the least.
[[nodiscard]] std::vector<LatLonRing> thin_outline_to(std::span<const LatLonRing> rings,
                                                      std::size_t most_points);

[[nodiscard]] std::size_t count_points(std::span<const LatLonRing> rings) noexcept;

} // namespace gsg::globe
