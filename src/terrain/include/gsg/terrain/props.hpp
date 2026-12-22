#pragma once

// Buildings and trees that stand up from the sector map (fix log item 21).
// The imagery is a top-down photo (or a synthesized one) at 10-15 m a pixel,
// so towns and woods read flat. scatter_props finds built-up ground and tree
// crowns in that imagery and places a low box or a tree on each, which the
// region view draws as real 3D geometry with ground shadows.

#include <cstdint>
#include <vector>

namespace gsg::terrain {

struct Theater;
class FeatureSet;

enum class PropKind : std::uint8_t {
  Building = 0,
  Tree = 1,
};

struct Prop {
  double lat = 0.0;
  double lon = 0.0;
  float width_m = 0.f;   ///< Along the yaw direction
  float depth_m = 0.f;   ///< Across it
  float height_m = 0.f;  ///< Roof or crown top above the ground
  float yaw = 0.f;       ///< Radians, east = 0, counter-clockwise
  std::uint8_t rgb[3] = {0, 0, 0};
  PropKind kind = PropKind::Building;
};

/// Most props of each kind one theater keeps; denser ground is thinned.
inline constexpr std::size_t k_max_buildings = 60000;
inline constexpr std::size_t k_max_trees = 50000;

/// Props for a theater's colour texture (BC1 or RGBA8, mip 0). Buildings come
/// first, then trees. Buildings only go inside Natural Earth towns and urban
/// areas (`features`; none without it), since at 10 m a pixel rocky desert and
/// a mud-brick town look alike. Deterministic for a given theater and seed.
[[nodiscard]] std::vector<Prop> scatter_props(const Theater& theater, const FeatureSet* features,
                                              std::uint32_t seed);

/// Same, from decoded RGB8 imagery (w*h*3) covering the given bounds.
/// `settled` is an optional mask (mask_w * mask_w, 0..1) of where towns are.
[[nodiscard]] std::vector<Prop> scatter_props_rgb(const std::uint8_t* rgb, int w, int h,
                                                  double west, double south, double east,
                                                  double north, const std::vector<float>& settled,
                                                  int mask_w, std::uint32_t seed);

/// Where towns are across the bounds: 1 inside Natural Earth urban outlines
/// and town disks, falling to 0 over a few hundred metres. mask_w * mask_w.
[[nodiscard]] std::vector<float> settlement_mask(const FeatureSet& features, double west,
                                                 double south, double east, double north,
                                                 int mask_w);

}  // namespace gsg::terrain
