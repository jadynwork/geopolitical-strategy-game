#pragma once

// Glue between the terrain data (gsg::terrain), the map camera
// (gsg/globe/map_view.hpp) and the DX12 globe (gsg::render::GlobeGpu).
// Shared by the game window and the gsg_globe_snapshot tool.

#include "gsg/globe/camera.hpp"
#include "gsg/render/globe_gpu.hpp"
#include "gsg/terrain/terrain.hpp"

#include <cstdint>
#include <vector>

namespace gsg::app {

/// Mip list of a loaded DDS, ready for GlobeGpu::set_texture.
[[nodiscard]] std::vector<render::GlobeGpuTextureMip> texture_mips(
    const terrain::Texture& tex);

[[nodiscard]] DXGI_FORMAT dxgi_format(terrain::TexFormat f) noexcept;

/// Sector borders of a theater as GlobeGpu thick-line ribbons (shared edges
/// drawn once).
void build_sector_lines(const terrain::Theater& theater,
                        std::vector<render::GlobeGpuColorVertex>& verts,
                        std::vector<std::uint32_t>& indices);

/// Theater whose detail should be streamed for this camera, or nullptr.
[[nodiscard]] const terrain::Theater* theater_for_camera(
    const terrain::TerrainSet& terrain, const globe::OrbitCamera& camera);

/// Set the camera tilt and clip planes for its zoom (and keep it above the
/// ground). Call before building the view matrix for the frame.
void prepare_map_camera(globe::OrbitCamera& camera,
                        const terrain::TerrainSet* terrain);

/// Fill the terrain part of the GPU constants. `active` is the theater whose
/// textures are uploaded (may be null).
void apply_map_constants(render::GlobeGpuConstants& c,
                         const globe::OrbitCamera& camera,
                         const terrain::TerrainSet* terrain,
                         const terrain::Theater* active);

/// Sphere mesh density for the textured globe (lat x lon segments).
inline constexpr int k_terrain_sphere_lat = 256;
inline constexpr int k_terrain_sphere_lon = 512;
/// Close-zoom patch grid (cells per side).
inline constexpr int k_terrain_patch_cells = 192;

}  // namespace gsg::app

namespace gsg::draw {
class Image;
}

namespace gsg::app {

/// Sector names ("Sector A-1") over the theater, in the HUD image. Labels
/// fade with `alpha` (use GlobeGpuConstants::sector_alpha).
void draw_sector_labels(draw::Image& image, const globe::OrbitCamera& camera,
                        const terrain::TerrainSet& terrain,
                        const terrain::Theater& theater, float alpha);

}  // namespace gsg::app
