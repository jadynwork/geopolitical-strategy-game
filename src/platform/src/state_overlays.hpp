#pragma once

// War damage and company-rest marks over the region view (P3f). No DX12
// here: it draws into the HUD image, like the state names.

#include "gsg/draw/image.hpp"
#include "gsg/globe/camera.hpp"
#include "gsg/globe/map_view.hpp"
#include "gsg/globe/region_shapes.hpp"

#include <string>
#include <vector>

namespace gsg::app {

/// What the region view marks on one state.
struct StateOverlay {
  std::string id;    ///< its outline's id, for the shading
  double lat = 0.0;  ///< the state's label point
  double lon = 0.0;
  double area_km2 = 0.0;
  double war_damage = 0.0;  ///< 0..1, falls as the state rebuilds
  int need_rest = 0;        ///< player companies here that need to rotate out
};

/// War damage below this is not marked.
inline constexpr double k_overlay_min_damage = 0.005;

/// Shades damaged states (stronger with more damage) and puts a small plate
/// under the state's name: the damage left with a bar that empties as the
/// state rebuilds, and how many companies need rest. Draw it before
/// draw_state_labels so names stay on top. Fades with the sector grid
/// (`sector_alpha`) like the names.
void draw_state_overlays(draw::Image& image, const globe::OrbitCamera& camera,
                         const std::vector<StateOverlay>& states, globe::RegionShapes& shapes,
                         float sector_alpha, const globe::SurfaceHeightFn& height = {});

}  // namespace gsg::app
