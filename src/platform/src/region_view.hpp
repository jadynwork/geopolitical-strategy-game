#pragma once

// Region view: the main play view. A separate map state, not the globe
// zoomed in. The camera hangs bird's-eye over one region (a theater pack:
// real imagery or a synthesized cell, see gsg/terrain/synth.hpp), shows its
// sector map, and stays inside it. The globe is the strategic overview; the
// tactical battle screen is a third state owned by gsg::tactical.
//
//   Globe  --(zoom all the way in, double-click, or enter())-->  Region
//   Region --(Esc, zoom all the way out, or leave())-->          Globe
//
// Other features (companies, engagements) draw over the region view with
// globe::project_lat_lon and the theater from theater(); they call enter()
// to open a region, e.g. when a company marker is clicked.

#include "gsg/globe/camera.hpp"
#include "gsg/globe/controls.hpp"
#include "gsg/terrain/terrain.hpp"

#include <string>

namespace gsg::draw {
class Image;
}

namespace gsg::app {

enum class MapMode { Globe, Region };

/// Altitudes (globe units above radius 1) for the two map states.
inline constexpr float k_globe_min_altitude = 0.03f;    ///< ~190 km: globe zoom stops
inline constexpr float k_region_max_altitude = 0.0075f; ///< ~48 km: whole region
inline constexpr float k_region_start_altitude = 0.0045f;

class RegionView {
public:
  [[nodiscard]] MapMode mode() const noexcept { return mode_; }
  [[nodiscard]] bool active() const noexcept { return mode_ == MapMode::Region; }

  /// Open the region around (lat, lon): remembers the globe camera, snaps to
  /// the region (real pack or grid cell) and looks down on it.
  void enter(globe::OrbitCamera& camera, double lat, double lon,
             const terrain::TerrainSet& terrain);
  /// Back to the globe camera saved by enter().
  void leave(globe::OrbitCamera& camera);

  /// Wheel and drag limits for the current state.
  [[nodiscard]] globe::OrbitControlConfig control_config() const noexcept;

  /// Mouse wheel for this frame. Returns true when it switched state
  /// (zooming in at the globe's limit enters, zooming out of a region leaves).
  bool on_wheel(globe::OrbitCamera& camera, float wheel,
                const terrain::TerrainSet& terrain);

  /// Keep the camera over the region (call after panning).
  void constrain(globe::OrbitCamera& camera) const noexcept;

  /// Theater on screen this frame (set by the frame loop; may be null while
  /// a synthesized region is still building).
  void set_theater(const terrain::Theater* t) noexcept { theater_ = t; }
  [[nodiscard]] const terrain::Theater* theater() const noexcept {
    return active() ? theater_ : nullptr;
  }
  /// Centre and name of the open region.
  [[nodiscard]] double center_lat() const noexcept { return lat_; }
  [[nodiscard]] double center_lon() const noexcept { return lon_; }

  /// Title bar and hints over the region map (and "Loading region" while the
  /// theater builds).
  void draw_overlay(draw::Image& image) const;

private:
  MapMode mode_ = MapMode::Globe;
  globe::OrbitCamera saved_;
  double lat_ = 0, lon_ = 0;
  // Plate (sector frame) bounds the camera focus stays inside.
  double west_ = 0, south_ = 0, east_ = 0, north_ = 0;
  const terrain::Theater* theater_ = nullptr;
};

/// Point the camera straight at (lat, lon) without changing its altitude.
void focus_camera(globe::OrbitCamera& camera, double lat, double lon) noexcept;

/// Latitude/longitude under the camera focus.
void camera_focus(const globe::OrbitCamera& camera, double& lat, double& lon) noexcept;

}  // namespace gsg::app
