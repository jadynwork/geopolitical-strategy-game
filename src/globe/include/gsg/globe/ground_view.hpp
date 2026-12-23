#pragma once

#include "gsg/globe/camera.hpp"
#include "gsg/globe/map_view.hpp"
#include "gsg/globe/math.hpp"

#include <array>

namespace gsg::globe {

/// The map camera worked out once for many points: where places on the ground
/// land in the image, and which stretches of ground can be in view at all.
class GroundView {
public:
  /// may_show counts this many pixels around the image as in view, so that a
  /// thick or glowing line just outside it still reaches in.
  static constexpr float k_margin_px = 64.f;

  /// `height_fn` is the ground's displacement (see SurfaceHeightFn).
  GroundView(const OrbitCamera& camera, int width, int height, SurfaceHeightFn height_fn = {});

  [[nodiscard]] int width() const noexcept { return width_; }
  [[nodiscard]] int height() const noexcept { return height_; }
  /// The camera's height above the globe. See map_altitude.
  [[nodiscard]] float altitude() const noexcept { return altitude_; }

  /// Pixel position of a place on the ground, off the image as well. `unit` is
  /// its lat_lon_to_unit. False past the horizon or behind the camera.
  [[nodiscard]] bool project(Vec3 unit, double lat_deg, double lon_deg, float& px,
                             float& py) const;
  /// The same from latitude and longitude, false off the image too (px and py
  /// are still set there). See gsg::globe::project_lat_lon.
  [[nodiscard]] bool project_lat_lon(double lat_deg, double lon_deg, float& px, float& py) const;

  /// False when no ground within `radius` of `center` can be in view. `center`
  /// is a unit vector, the radius a straight line in globe radii.
  [[nodiscard]] bool may_show(Vec3 center, float radius) const noexcept;
  /// About how many pixels ground `size` globe radii across covers.
  [[nodiscard]] float pixels_across(Vec3 center, float size) const noexcept;
  /// No ground `size` across covers more than this, wherever it lies.
  [[nodiscard]] float most_pixels_across(float size) const noexcept;

private:
  /// Points with dot(normal, p) + offset >= 0 are on the inside.
  struct Side {
    Vec3 normal;
    float offset = 0.f;
  };

  int width_;
  int height_;
  SurfaceHeightFn height_fn_;
  Vec3 target_;
  float surface_radius_;
  Vec3 eye_; // from the globe's centre
  float eye_distance_;
  float altitude_;
  float exaggeration_;
  Mat4 view_projection_;
  std::array<Side, 4> sides_;
  Side ahead_;            // how far in front of the camera
  float highest_ = 0.f;   // the ground is never drawn further above the globe
  float px_per_unit_ = 0.f; // of something 1 unit in front of the camera
};

} // namespace gsg::globe
