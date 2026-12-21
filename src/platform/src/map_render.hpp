#pragma once

// Glue between the terrain data (gsg::terrain), the map camera
// (gsg/globe/map_view.hpp) and the DX12 globe (gsg::render::GlobeGpu).
// Shared by the game window and the gsg_globe_snapshot tool.

#include "gsg/borders/borders.hpp"
#include "gsg/globe/camera.hpp"
#include "gsg/render/globe_gpu.hpp"
#include "gsg/terrain/terrain.hpp"

#include "gsg/terrain/admin.hpp"
#include "gsg/terrain/features.hpp"
#include "gsg/terrain/synth.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <deque>
#include <future>
#include <memory>
#include <string>
#include <string_view>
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

/// Unit-sphere edges as GlobeGpu thick-line ribbons (see VSThick).
void build_thick_lines(std::span<const std::array<globe::Vec3, 2>> edges,
                       std::vector<render::GlobeGpuColorVertex>& verts,
                       std::vector<std::uint32_t>& indices);

/// Every first-level region (states, provinces, oblasts) of the border data
/// as admin areas for sector maps; countries with no regions count as one.
void build_admin_set(const borders::Dataset& dataset, terrain::AdminSet& out);

/// State / province borders of a theater (fit_sectors_to_admin) as thick
/// lines.
void build_admin_lines(const terrain::Theater& theater,
                       std::vector<render::GlobeGpuColorVertex>& verts,
                       std::vector<std::uint32_t>& indices);

/// Theater whose detail should be streamed for this camera, or nullptr.
/// Real imagery packs only (see TheaterStream for any region).
[[nodiscard]] const terrain::Theater* theater_for_camera(
    const terrain::TerrainSet& terrain, const globe::OrbitCamera& camera);

/// Sector map for wherever the camera is: the real imagery pack when the
/// camera is over one, otherwise a theater synthesized for the grid cell
/// under the camera (built on a worker thread, a few cached).
class TheaterStream {
public:
  TheaterStream(const terrain::TerrainSet& terrain,
                const terrain::FeatureSet* features);
  ~TheaterStream();
  TheaterStream(const TheaterStream&) = delete;
  TheaterStream& operator=(const TheaterStream&) = delete;

  /// Theater to show for this camera, or nullptr (zoomed out, over open
  /// sea, or the first build still running). `wait` builds synchronously.
  [[nodiscard]] const terrain::Theater* update(const globe::OrbitCamera& camera,
                                               bool wait = false);
  /// A theater is being built in the background.
  [[nodiscard]] bool busy() const noexcept { return job_.valid(); }
  /// Admin areas the sectors of new theaters are fitted to (may be null).
  void set_admin(const terrain::AdminSet* admin) noexcept { admin_ = admin; }

private:
  const terrain::Theater* cached(const std::string& id) const;
  void collect();

  const terrain::TerrainSet& terrain_;
  const terrain::FeatureSet* features_;
  const terrain::AdminSet* admin_ = nullptr;
  std::deque<std::unique_ptr<terrain::Theater>> cache_;
  std::future<std::unique_ptr<terrain::Theater>> job_;
  std::string job_id_;
  const terrain::Theater* last_ = nullptr;
};

/// Land/sea patch from the border outlines around the camera (see
/// terrain::make_land_patch), built in the background and kept while the
/// camera stays in its box. Coastlines and small islands then follow the
/// borders at mid zoom, outside any theater.
class LandPatchStream {
public:
  explicit LandPatchStream(const terrain::TerrainSet& terrain) : terrain_(terrain) {}
  ~LandPatchStream();
  LandPatchStream(const LandPatchStream&) = delete;
  LandPatchStream& operator=(const LandPatchStream&) = delete;

  void set_admin(const terrain::AdminSet* admin) noexcept { admin_ = admin; }
  /// Start or collect the patch for this camera. Returns a patch that has
  /// just become current (upload it), else nullptr. `wait` builds at once.
  const terrain::LandPatch* update(const globe::OrbitCamera& camera, bool wait = false);
  /// A patch is being built in the background.
  [[nodiscard]] bool busy() const noexcept { return job_.valid(); }
  /// Fill the land fields of the GPU constants for this camera.
  void apply(render::GlobeGpuConstants& c, const globe::OrbitCamera& camera) const noexcept;

private:
  const terrain::TerrainSet& terrain_;
  const terrain::AdminSet* admin_ = nullptr;
  std::unique_ptr<terrain::LandPatch> current_;
  std::string current_key_;
  std::future<std::unique_ptr<terrain::LandPatch>> job_;
  std::string job_key_;
};

/// State / province lines of a land patch as thick-line ribbons.
void build_state_lines(const terrain::LandPatch& patch,
                       std::vector<render::GlobeGpuColorVertex>& verts,
                       std::vector<std::uint32_t>& indices);

/// Mip list for a land patch (one RGBA8 level).
[[nodiscard]] std::vector<render::GlobeGpuTextureMip> land_patch_mips(const terrain::LandPatch& p);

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

/// Sector names ("Sector A-1" and a subtitle) over the theater, in the HUD
/// image. Labels fade with `alpha` (use GlobeGpuConstants::sector_alpha).
/// `region_style`: the region view's large "SECTOR A-1" labels without the
/// edge tags of the plate view.
void draw_sector_labels(draw::Image& image, const globe::OrbitCamera& camera,
                        const terrain::TerrainSet& terrain,
                        const terrain::Theater& theater, float alpha,
                        bool region_style = false);

/// Upper case for map labels, UTF-8 aware for Latin-1 and Latin Extended-A
/// letters (so "Skåne län" becomes "SKÅNE LÄN", not "SKåNE LäN").
[[nodiscard]] std::string upper_utf8(std::string_view text);

/// A state or province (a sim region) as the region view names it.
struct StateLabel {
  std::string id;
  std::string name;
  double lat = 0.0;  ///< label point (the forces map centroid)
  double lon = 0.0;
  double area_km2 = 0.0;
};

/// State and province names over the region view, sized by how big the
/// state is on screen and kept from overlapping (bigger states first). The
/// state under `focus_id` (hovered or selected) is drawn brighter. Fades out
/// as the sector grid fades in (`sector_alpha`).
void draw_state_labels(draw::Image& image, const globe::OrbitCamera& camera,
                       const terrain::TerrainSet& terrain,
                       const std::vector<StateLabel>& states,
                       std::string_view focus_id, float sector_alpha);

}  // namespace gsg::app
