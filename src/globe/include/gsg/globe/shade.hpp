#pragma once

#include "gsg/draw/image.hpp"
#include "gsg/globe/camera.hpp"
#include "gsg/globe/math.hpp"

namespace gsg::globe {

/// CPU shaded sphere fill (no textures / borders).
struct ShadeStyle {
  gsg::draw::Rgba background{18, 20, 24, 255};
  gsg::draw::Rgba albedo{46, 92, 140, 255};  ///< Base globe color
  /// Direction **toward** the light (world space). Prefer the sun direction
  /// from `solar_earth_light_direction()` when drawing the playable globe.
  Vec3 light_direction{0.25f, 0.90f, 0.35f};
  float ambient = 0.38f;
  /// Extra darkening toward the silhouette (0 = off, ~0.5 typical).
  float limb_strength = 0.45f;
  bool clear_background = true;
};

/// Rasterize the visible sphere with Lambert shading + darker limb.
/// Misses leave background (if cleared) or existing pixels untouched.
/// `sample_step` > 1 shades a coarse grid and fills blocks (faster drag frames).
void draw_shaded_globe(gsg::draw::Image& image, const OrbitCamera& camera,
                       const ShadeStyle& style = {}, float radius = 1.f,
                       int sample_step = 1) noexcept;

/// Shade a unit normal given style; used by tests.
[[nodiscard]] gsg::draw::Rgba shade_normal(Vec3 unit_normal, Vec3 view_dir,
                                           const ShadeStyle& style) noexcept;

}  // namespace gsg::globe
