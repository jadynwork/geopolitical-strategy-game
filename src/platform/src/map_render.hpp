#pragma once

// Glue between the terrain data (gsg::terrain), the map camera
// (gsg/globe/map_view.hpp) and the DX12 globe (gsg::render::GlobeGpu).
// Shared by the game window and the gsg_globe_snapshot tool.

#include "gsg/borders/borders.hpp"
#include "gsg/globe/border_overlay.hpp"
#include "gsg/globe/camera.hpp"
#include "gsg/render/globe_gpu.hpp"
#include "gsg/render/ground_loader.hpp"
#include "gsg/terrain/terrain.hpp"

#include "gsg/terrain/admin.hpp"
#include "gsg/terrain/features.hpp"
#include "gsg/terrain/synth.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <deque>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gsg::app {

/// Mip list of a loaded DDS, ready for GlobeGpu::set_texture.
[[nodiscard]] std::vector<render::GlobeGpuTextureMip> texture_mips(
    const terrain::Texture& tex);

[[nodiscard]] DXGI_FORMAT dxgi_format(terrain::TexFormat f) noexcept;

/// A border as the globe's lines draw it: within 200 m. They show from about
/// 1,600 km up, where a pixel is 600 m across on a 4K screen. Below that the
/// land patch has its own lines, in full.
[[nodiscard]] std::vector<globe::LatLonRing> outline_for_globe(
    std::span<const globe::LatLonRing> outline);

/// Points a highlighted outline may have. A click builds it on the window's
/// thread, and every point is 168 bytes for the graphics card: 42 MB at most.
inline constexpr std::size_t k_highlight_points = 250'000;

/// An outline as a highlight draws it, from any height: within 5 m. Fifteen
/// long coasts need more to stay under k_highlight_points, most of them up to
/// 40 m, Canada and Nunavut 160 m.
[[nodiscard]] std::vector<globe::LatLonRing> outline_for_highlight(
    std::span<const globe::LatLonRing> outline);

/// Unit-sphere edges as GlobeGpu thick-line ribbons (see VSThick).
void build_thick_lines(std::span<const std::array<globe::Vec3, 2>> edges,
                       std::vector<render::GlobeGpuColorVertex>& verts,
                       std::vector<std::uint32_t>& indices);

/// Every first-level region (states, provinces, oblasts) of the border data
/// as admin areas (coasts and state lines); countries with no regions count as one.
void build_admin_set(const borders::Dataset& dataset, terrain::AdminSet& out);

/// Seed for a theater's props, from its id (same props every run).
[[nodiscard]] std::uint32_t prop_seed(const std::string& theater_id) noexcept;

/// Scatter buildings and trees on every real imagery pack (synthesized
/// theaters get theirs on the stream's worker). Call once after loading.
void scatter_real_theater_props(terrain::TerrainSet& terrain,
                                const terrain::FeatureSet* features);

/// A theater's props as GPU instances, buildings first; `buildings` gets
/// how many of them are buildings.
[[nodiscard]] std::vector<render::GlobeGpuPropInstance> prop_instances(
    const terrain::Theater& theater, std::uint32_t& buildings);

/// Theater whose detail should be streamed for this camera, or nullptr.
/// Real imagery packs only (see TheaterStream for any region).
[[nodiscard]] const terrain::Theater* theater_for_camera(
    const terrain::TerrainSet& terrain, const globe::OrbitCamera& camera);

/// Sector map for wherever the camera is: the real imagery pack when the
/// camera is over one, otherwise a theater synthesized for the grid cell
/// under the camera (a few are kept). Built and put on the graphics card in
/// the background, so the window only swaps it in.
class TheaterStream {
public:
  TheaterStream(const terrain::TerrainSet& terrain, const terrain::FeatureSet* features,
                render::GroundLoader loader);
  ~TheaterStream();
  TheaterStream(const TheaterStream&) = delete;
  TheaterStream& operator=(const TheaterStream&) = delete;

  /// Starts the theater for this camera if it isn't there yet. Returns one
  /// that has just arrived on the graphics card, to be shown from now on.
  /// `wait` builds and loads it at once.
  [[nodiscard]] std::optional<render::GlobeGpuTheater> update(const globe::OrbitCamera& camera,
                                                              bool wait = false);
  /// Theater to show for the camera of the last update, or nullptr (zoomed
  /// out, over open sea, or still on its way).
  [[nodiscard]] const terrain::Theater* shown() const noexcept { return shown_; }
  /// A theater is being built or loaded in the background.
  [[nodiscard]] bool busy() const noexcept { return build_.valid() || load_.valid(); }
  /// Admin areas the sectors of new theaters are fitted to (may be null).
  void set_admin(const terrain::AdminSet* admin) noexcept { admin_ = admin; }

private:
  /// The real imagery or finished theater to show at a place, if any.
  [[nodiscard]] const terrain::Theater* find(double lat, double lon) const;
  void keep(std::unique_ptr<terrain::Theater> theater);

  const terrain::TerrainSet& terrain_;
  const terrain::FeatureSet* features_;
  const terrain::AdminSet* admin_ = nullptr;
  render::GroundLoader loader_;
  std::deque<std::unique_ptr<terrain::Theater>> cache_;
  std::future<std::unique_ptr<terrain::Theater>> build_;
  std::future<render::GlobeGpuTheater> load_;
  const terrain::Theater* loading_ = nullptr;  ///< What `load_` is about
  const terrain::Theater* loaded_ = nullptr;   ///< On the graphics card
  const terrain::Theater* shown_ = nullptr;
};

/// Land, sea and state lines from the border outlines around the camera (see
/// terrain::make_land_patch), kept while the camera stays in their box.
/// Coastlines and small islands then follow the borders at mid zoom, outside
/// any theater. A patch is built and put on the graphics card in the
/// background, so the window only swaps it in.
class LandPatchStream {
public:
  LandPatchStream(const terrain::TerrainSet& terrain, render::GroundLoader loader)
      : terrain_(terrain), loader_(std::move(loader)) {}
  ~LandPatchStream();
  LandPatchStream(const LandPatchStream&) = delete;
  LandPatchStream& operator=(const LandPatchStream&) = delete;

  void set_admin(const terrain::AdminSet* admin) noexcept { admin_ = admin; }
  /// Starts the patch for this camera if there is none yet. Returns one that
  /// has just arrived on the graphics card, to be shown from now on. `wait`
  /// loads it at once.
  [[nodiscard]] std::optional<render::GlobeGpuLandPatch> update(const globe::OrbitCamera& camera,
                                                                bool wait = false);
  /// A patch is being built in the background.
  [[nodiscard]] bool busy() const noexcept { return job_.valid(); }
  /// Fill the land fields of the GPU constants for this camera.
  void apply(render::GlobeGpuConstants& c, const globe::OrbitCamera& camera) const noexcept;

private:
  /// Where a patch lies, in degrees, with a name for the spot (none: no patch).
  struct Box {
    std::string key;
    double west = 0, south = 0, east = 0, north = 0;
  };
  [[nodiscard]] static std::optional<Box> box_around(const globe::OrbitCamera& camera);

  const terrain::TerrainSet& terrain_;
  const terrain::AdminSet* admin_ = nullptr;
  render::GroundLoader loader_;
  Box shown_;
  Box next_;
  std::future<render::GlobeGpuLandPatch> job_;
};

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
