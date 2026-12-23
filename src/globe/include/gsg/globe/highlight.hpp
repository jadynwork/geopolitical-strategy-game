#pragma once

#include "gsg/draw/image.hpp"
#include "gsg/globe/border_overlay.hpp"
#include "gsg/globe/camera.hpp"
#include "gsg/globe/math.hpp"

#include <cstdint>
#include <span>
#include <array>
#include <vector>

namespace gsg::globe {

/// PSLine (ADM0 / ADM1 borders) keeps samples on the unit sphere. These are
/// multipliers on `globe_radius^2`, matching the HLSL `clip` tests in
/// `PSLine`. The old selection shells (country 1.003, region 1.004) fail the
/// upper test, so every highlight fragment was discarded while the status
/// panel still updated.
inline constexpr float k_border_line_min_r2 = 0.990f;
inline constexpr float k_border_line_max_r2 = 1.0002f;

/// Selection fill and outline live in a thin shell just outside the unit
/// globe and are drawn by `PSHighlight`, not `PSLine`. Multipliers on
/// `globe_radius^2`. Vertices of `build_selection_highlight` stay inside this
/// band; `PSLine`'s 1.0002 cap is unchanged so limb-border clipping stays put.
inline constexpr float k_highlight_min_r2 = 1.0004f;
inline constexpr float k_highlight_max_r2 = 1.04f;

/// Just outside the unit sphere so the shell wins a less-equal depth test
/// against the Earth mesh, and inside `k_highlight_max_r2`.
inline constexpr float k_country_fill_radius = 1.004f;
inline constexpr float k_region_fill_radius = 1.006f;
inline constexpr float k_country_outline_radius = 1.010f;
inline constexpr float k_region_outline_radius = 1.012f;

/// World-space half-width of the outline ribbon (radians-ish on the unit
/// sphere). At the default camera this is a few pixels — wider than the
/// 1px GPU border lines.
inline constexpr float k_country_outline_half_width = 0.0075f;
inline constexpr float k_region_outline_half_width = 0.0045f;

/// Longest fill/outline edge on the unit sphere before the mesh is split.
/// Keeps chords outside the unit sphere so the shell does not dip into PSLine
/// range or spill across a neighbor.
inline constexpr float k_highlight_max_edge = 0.07f;

/// Warm interior tint (reference: orange fill inside the selected country).
inline constexpr gsg::draw::Rgba k_country_fill_tint{255, 148, 40, 140};
/// Same amber as the earlier selected-country stroke.
inline constexpr gsg::draw::Rgba k_country_outline_color{255, 196, 64, 255};
/// Cyan interior so a selected region still reads on top of the country tint.
inline constexpr gsg::draw::Rgba k_region_fill_tint{64, 210, 230, 110};
inline constexpr gsg::draw::Rgba k_region_outline_color{64, 210, 230, 255};

/// Triangle list centered on the globe origin (the orbit target stays at 0).
struct HighlightMesh {
  std::vector<Vec3> positions;
  std::vector<std::uint32_t> indices;
};

struct SelectionHighlight {
  HighlightMesh fill;
  HighlightMesh outline;
  /// Every ring edge on the unit sphere (a, b), for screen-width outlines.
  std::vector<std::array<Vec3, 2>> edges;
};

struct HighlightStyle {
  float fill_radius = k_country_fill_radius;
  float outline_radius = k_country_outline_radius;
  float outline_half_width = k_country_outline_half_width;
  float max_edge = k_highlight_max_edge;
  /// Corners the tint of one ring may have. The tint follows the outline to
  /// about a pixel with the whole country in view, and to two or three where
  /// that would take more corners than this.
  int max_fill_vertices = 1'000;
  /// Build the outline ribbon. The graphics card draws `edges` instead.
  bool ribbon = true;
};

[[nodiscard]] inline HighlightStyle country_highlight_style() noexcept {
  return HighlightStyle{};
}

[[nodiscard]] inline HighlightStyle region_highlight_style() noexcept {
  HighlightStyle style;
  style.fill_radius = k_region_fill_radius;
  style.outline_radius = k_region_outline_radius;
  style.outline_half_width = k_region_outline_half_width;
  return style;
}

/// True when a sample would survive `PSLine`'s radius clips (unit-sphere
/// borders). Highlight shells must NOT pass this.
[[nodiscard]] bool border_line_radius_accepts(float len_sq,
                                              float globe_radius = 1.f) noexcept;

/// True when a sample would survive `PSHighlight`: inside the outer shell and
/// on the front hemisphere of the unit globe. `center` is the globe origin.
[[nodiscard]] bool highlight_shell_visible(Vec3 world, Vec3 eye, Vec3 center,
                                          float globe_radius = 1.f) noexcept;

/// Exterior rings (positive lon/lat area, same convention as border lookup)
/// become a filled spherical mesh. Every ring, including holes, becomes an
/// outline ribbon. Empty input yields empty meshes.
[[nodiscard]] SelectionHighlight build_selection_highlight(
    std::span<const LatLonRing> rings, const HighlightStyle& style = {});

/// Ray from the globe origin along `unit_dir` hits `mesh`.
[[nodiscard]] bool highlight_mesh_covers_direction(const HighlightMesh& mesh,
                                                  Vec3 unit_dir) noexcept;

/// Blend `color` over globe pixels whose hit direction lands in `mesh`.
/// Back-facing shell triangles are skipped, so a country rotated to the far
/// side does not tint the near face. No-op when `mesh` is empty.
void paint_highlight_mesh(gsg::draw::Image& image, const OrbitCamera& camera,
                          const HighlightMesh& mesh,
                          gsg::draw::Rgba color) noexcept;

}  // namespace gsg::globe
