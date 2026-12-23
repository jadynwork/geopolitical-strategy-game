#include "gsg/globe/ground_view.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace gsg::globe {
namespace {

/// Higher than any mountain, in globe radii (9 km).
constexpr float k_highest_ground = 9.f / 6371.f;

} // namespace

GroundView::GroundView(const OrbitCamera& camera, int width, int height, SurfaceHeightFn height_fn)
    : width_(std::max(width, 0)), height_(std::max(height, 0)), height_fn_(std::move(height_fn)),
      target_(camera.target), surface_radius_(camera.surface_radius),
      eye_(camera.eye_position() - camera.target), eye_distance_(length(eye_)),
      altitude_(map_altitude(camera)), exaggeration_(map_exaggeration(camera)) {
  if (width_ == 0 || height_ == 0) return;
  const float w = static_cast<float>(width_);
  const float h = static_cast<float>(height_);
  view_projection_ = camera.view_projection_matrix(w / h);
  if (height_fn_) highest_ = k_highest_ground * exaggeration_;

  // A point is left of the image when x + w < 0 in clip space, and so on for
  // the other sides: planes, here moved out by the margin.
  const auto& m = view_projection_.m;
  const Side x{{m[0], m[4], m[8]}, m[12]};
  const Side y{{m[1], m[5], m[9]}, m[13]};
  ahead_ = {{m[3], m[7], m[11]}, m[15]};
  const auto side = [&](const Side& axis, float sign, float size) {
    const float reach = 1.f + 2.f * k_margin_px / size;
    Side s{axis.normal * sign + ahead_.normal * reach, axis.offset * sign + ahead_.offset * reach};
    const float inv = 1.f / std::max(length(s.normal), 1e-12f);
    s.normal = s.normal * inv;
    // Measured from the globe's centre from here on.
    s.offset = s.offset * inv + dot(s.normal, target_);
    return s;
  };
  sides_ = {side(x, 1.f, w), side(x, -1.f, w), side(y, 1.f, h), side(y, -1.f, h)};
  ahead_.offset += dot(ahead_.normal, target_);
  px_per_unit_ = 0.5f * h / std::tan(camera.fovy_radians * 0.5f);
}

bool GroundView::project(Vec3 unit, double lat_deg, double lon_deg, float& px, float& py) const {
  if (width_ == 0 || height_ == 0) return false;
  // Past the horizon of the (unit) globe.
  if (dot(unit, eye_) <= surface_radius_) return false;
  float r = surface_radius_;
  if (height_fn_) r += height_fn_(lat_deg, lon_deg, exaggeration_);
  return project_to_pixel(view_projection_, target_ + unit * r, width_, height_, px, py);
}

bool GroundView::project_lat_lon(double lat_deg, double lon_deg, float& px, float& py) const {
  return project(lat_lon_to_unit(lat_deg, lon_deg), lat_deg, lon_deg, px, py) && px >= 0.f &&
         py >= 0.f && px < static_cast<float>(width_) && py < static_cast<float>(height_);
}

bool GroundView::may_show(Vec3 center, float radius) const noexcept {
  if (width_ == 0 || height_ == 0) return false;
  if (dot(center, eye_) + radius * eye_distance_ <= surface_radius_) return false;
  const Vec3 at = center * surface_radius_;
  const float reach = radius * surface_radius_ + highest_;
  return std::all_of(sides_.begin(), sides_.end(), [&](const Side& s) {
    return dot(s.normal, at) + s.offset >= -reach;
  });
}

float GroundView::pixels_across(Vec3 center, float size) const noexcept {
  const float distance = dot(ahead_.normal, center * surface_radius_) + ahead_.offset;
  return size * surface_radius_ * px_per_unit_ / std::max(distance - highest_, 1e-6f);
}

float GroundView::most_pixels_across(float size) const noexcept {
  // Nothing is nearer than straight down. Towards the corners of the image,
  // depth is a little less than distance.
  const float nearest = 0.7f * (eye_distance_ - surface_radius_ - highest_);
  return size * surface_radius_ * px_per_unit_ / std::max(nearest, 1e-6f);
}

} // namespace gsg::globe
