#pragma once
// Drawing the globe for the game window: GPU uploads for borders, highlights
// and the space backdrop, the CPU fallback frame, and camera helpers.
// Split out of blank_main.cpp (fix log item 27).

#include "gsg/borders/borders.hpp"
#include "gsg/draw/image.hpp"
#include "gsg/game/hud.hpp"
#include "gsg/globe/border_overlay.hpp"
#include "gsg/globe/camera.hpp"
#include "gsg/globe/highlight.hpp"
#include "gsg/globe/mesh.hpp"
#include "gsg/render/globe_gpu.hpp"
#include "gsg/render/renderer.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/ui/sim_time.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace gsg::app {

/// Unit-sphere GPU borders. Do not sink below 1.0 (blanked ADM0) and do not
/// push outward (projects past the limb as detached white strokes).
/// Selection highlight is not a line shell: the line shader drops anything
/// past radius^2 * 1.0002, which discarded the old 1.003/1.004 outlines.
/// Highlights are triangle meshes from build_selection_highlight.
constexpr float k_gpu_border_radius = 1.0f;

void reset_default_camera(gsg::globe::OrbitCamera& camera) noexcept;
void draw_marker(gsg::draw::Image& image, int cx, int cy, gsg::draw::Rgba color);
void border_geometry_to_gpu_lines(const gsg::globe::BorderGeometry& geom,
                                  std::vector<gsg::render::GlobeGpuVertex>& out_verts,
                                  std::vector<std::uint32_t>& out_indices,
                                  float radius_scale = 1.0f);
void upload_selection_highlight(gsg::render::Renderer& renderer,
                                const gsg::globe::SelectionHighlight& hl, bool country);
void mesh_to_gpu_sphere(const gsg::globe::Mesh& mesh,
                        std::vector<gsg::render::GlobeGpuVertex>& out_verts,
                        std::vector<std::uint32_t>& out_indices);
[[nodiscard]] gsg::render::GlobeGpuConstants make_globe_constants(
    const gsg::globe::OrbitCamera& camera, float aspect);
void upload_space_backdrop_gpu(gsg::render::Renderer& renderer, std::int32_t year, int doy);

void sync_sim_time_from_sim(gsg::ui::SimTimeController& sim_time, const gsg::Simulation& sim);
void sync_sim_from_sim_time(gsg::Simulation& sim, const gsg::ui::SimTimeController& sim_time);
void apply_player_country_highlight(const gsg::borders::Dataset& dataset,
                                    const std::string& player_id,
                                    gsg::globe::SelectionHighlight& player_hl_mesh,
                                    bool use_gpu, gsg::render::Renderer& renderer);
/// Unit direction from the globe centre to the middle of a country's outline.
[[nodiscard]] std::optional<gsg::globe::Vec3> country_center_direction(
    const gsg::borders::Dataset& dataset, const std::string& iso);
void point_camera_at(gsg::globe::OrbitCamera& camera, const gsg::globe::Vec3& dir);
[[nodiscard]] std::optional<gsg::game::PlaceSelection> player_selection(
    const gsg::globe::Vec3& dir, const std::string& iso, const gsg::WorldState& world);
/// The whole globe on the CPU, for when the GPU path is unavailable.
void redraw_scene(gsg::draw::Image& image, const gsg::globe::OrbitCamera& camera,
                  const gsg::draw::Image& space_backdrop,
                  const gsg::globe::BorderGeometry& adm0,
                  const gsg::globe::BorderGeometry& adm0_lod,
                  gsg::globe::BorderOverlayCache& adm0_cache,
                  const gsg::globe::BorderGeometry& adm1,
                  const gsg::globe::BorderGeometry& adm1_lod,
                  gsg::globe::BorderOverlayCache& adm1_cache,
                  const gsg::globe::BorderGeometry* country_hl,
                  gsg::globe::BorderOverlayCache& country_hl_cache,
                  const gsg::globe::SelectionHighlight* country_hl_mesh,
                  const gsg::globe::SelectionHighlight* player_hl_mesh,
                  const gsg::globe::BorderGeometry* region_hl,
                  gsg::globe::BorderOverlayCache& region_hl_cache,
                  const gsg::globe::SelectionHighlight* region_hl_mesh, bool show_adm1,
                  bool update_borders, bool interactive, double* out_border_ms,
                  const std::optional<gsg::game::PlaceSelection>& selection);

}  // namespace gsg::app
