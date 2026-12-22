#pragma once

// Region view: the main play view. The camera hangs over a country or a few
// states, sees every state or province as a region (named and outlined), and
// is free to pan, turn, tilt and zoom toward the cursor. Close up, the
// detailed theater imagery (real Sentinel-2 or synthesized, see
// gsg/terrain/synth.hpp) streams in under the camera and the sector grid of
// that spot appears. The globe is the strategic overview; the tactical
// battle screen is a third state owned by gsg::tactical.
//
// There is no hard switch: the region view is simply the globe camera below
// k_region_enter_altitude. Zooming in at the cursor gets there from
// anywhere; zooming out past k_region_leave_altitude is the globe again.
//
// Other features (companies, engagements) draw over the region view with
// globe::project_lat_lon. A state is a sim region: its label point is the
// forces map lat/lon, its ring the grouped ADM1 outline. theater() is
// non-null only up close, where the sector grid shows.

#include "gsg/globe/camera.hpp"
#include "gsg/globe/controls.hpp"
#include "gsg/terrain/terrain.hpp"

#include <string>

namespace gsg::draw {
class Image;
}
namespace gsg::platform {
struct HeldKeys;
}

namespace gsg::app {

enum class MapMode { Globe, Region };

/// Altitudes (globe units above radius 1; 1 unit = 6371 km).
inline constexpr float k_region_enter_altitude = 0.25f;  ///< ~1,600 km: states as regions
inline constexpr float k_region_leave_altitude = 0.29f;
inline constexpr float k_region_open_altitude = 0.045f;  ///< enter(): a state fills the view
inline constexpr float k_globe_return_altitude = 0.45f;  ///< leave()

class RegionView {
public:
  [[nodiscard]] MapMode mode() const noexcept { return mode_; }
  [[nodiscard]] bool active() const noexcept { return mode_ == MapMode::Region; }

  /// Pick the state from the camera altitude and note the point under the
  /// camera. Call once per frame after moving the camera.
  void update(const globe::OrbitCamera& camera) noexcept;

  /// Fly to (lat, lon) at state scale (never zooms out).
  void enter(globe::OrbitCamera& camera, double lat, double lon,
             const terrain::TerrainSet& terrain);
  /// Back out to the globe, north up.
  void leave(globe::OrbitCamera& camera);

  /// Wheel and drag limits (the full map range).
  [[nodiscard]] globe::OrbitControlConfig control_config() const noexcept;

  /// Mouse wheel: zoom toward the cursor at (px, py). Returns true when the
  /// view switched between globe and region.
  bool on_wheel(globe::OrbitCamera& camera, float wheel, int px, int py, int width,
                int height, const terrain::TerrainSet& terrain);
  /// Right/middle drag: turn (dx) and tilt (dy). Only in the region view.
  bool on_turn(globe::OrbitCamera& camera, float dx, float dy) noexcept;
  /// Drag across the screen without a ground point under the cursor (near
  /// the horizon): pan by the screen delta.
  void pan_pixels(globe::OrbitCamera& camera, float dx, float dy, int height) noexcept;
  /// Held camera keys for `dt` seconds. Returns true if the camera moved.
  bool on_keys(globe::OrbitCamera& camera, const platform::HeldKeys& keys, float dt,
               int height) noexcept;
  /// North up, default lean.
  static void reset_view(globe::OrbitCamera& camera) noexcept;

  /// Kept for callers of the old framed view; the camera is free now.
  void constrain(globe::OrbitCamera&) const noexcept {}

  /// Theater on screen this frame (set by the frame loop; null until the
  /// camera is close and the detailed imagery for the spot is ready).
  void set_theater(const terrain::Theater* t) noexcept { theater_ = t; }
  [[nodiscard]] const terrain::Theater* theater() const noexcept {
    return active() ? theater_ : nullptr;
  }
  /// Point under the camera (updated by update()).
  [[nodiscard]] double center_lat() const noexcept { return lat_; }
  [[nodiscard]] double center_lon() const noexcept { return lon_; }
  /// Name of the place under the camera for the title bar ("Texas, United
  /// States"); set by the frame loop.
  void set_place(std::string name) { place_ = std::move(name); }

  /// Title bar and control hints.
  void draw_overlay(draw::Image& image) const;

private:
  MapMode mode_ = MapMode::Globe;
  double lat_ = 0, lon_ = 0;
  std::string place_;
  const terrain::Theater* theater_ = nullptr;
};

/// Point the camera straight at (lat, lon) without changing its altitude.
void focus_camera(globe::OrbitCamera& camera, double lat, double lon) noexcept;

/// Latitude/longitude under the camera focus.
void camera_focus(const globe::OrbitCamera& camera, double& lat, double& lon) noexcept;

}  // namespace gsg::app
