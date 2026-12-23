#pragma once

// The ground a unit can walk to, as overlay geometry: a filled area and a
// smooth edge that bends around walls the way the unit would.

#include "gsg/tactical/battle.hpp"
#include "raster.hpp"

namespace gsg::tactical::gfx {

struct ReachOutline {
  Mesh fill;
  Mesh edge;
  Mesh glow;
};

/// Everywhere in `field` within `limit` of walking. Empty when `limit` is 0.
[[nodiscard]] ReachOutline build_reach_outline(const Ground& ground, const MoveField& field,
                                               float limit);

}  // namespace gsg::tactical::gfx
