#include "region_view.hpp"

#include "gsg/draw/image.hpp"
#include "gsg/globe/map_view.hpp"
#include "gsg/globe/pick.hpp"
#include "gsg/platform/window.hpp"
#include "map_render.hpp"
#include "gsg/terrain/synth.hpp"
#include "gsg/text/raster.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace gsg::app {
namespace {

constexpr double k_rad = 3.14159265358979323846 / 180.0;

void text_at(draw::Image& image, int x, int y, std::string_view s, int size,
             draw::Rgba color) {
  const auto m = text::measure(s, size);
  if (m.width <= 0 || m.height <= 0) {
    return;
  }
  text::CoverageBuffer cov(m.width, m.height, 0);
  text::rasterize(s, cov, 0, 0, 255, size);
  image.blit_coverage(x, y, cov.width, cov.height, cov.pixels.data(), color);
}

}  // namespace

void focus_camera(globe::OrbitCamera& camera, double lat, double lon) noexcept {
  const globe::Vec3 d = globe::lat_lon_to_unit(lat, lon);
  camera.pitch_radians = std::asin(std::clamp(d.y, -1.f, 1.f));
  camera.yaw_radians = std::atan2(d.x, d.z);
}

void camera_focus(const globe::OrbitCamera& camera, double& lat, double& lon) noexcept {
  const globe::Vec3 n = globe::normalize(camera.focus_direction());
  lat = std::asin(std::clamp(static_cast<double>(n.y), -1.0, 1.0)) / k_rad;
  lon = std::atan2(-static_cast<double>(n.z), static_cast<double>(n.x)) / k_rad;
}

void RegionView::update(const globe::OrbitCamera& camera) noexcept {
  const float alt = globe::map_altitude(camera);
  if (active()) {
    if (alt > k_region_leave_altitude) {
      mode_ = MapMode::Globe;
    }
  } else if (alt < k_region_enter_altitude) {
    mode_ = MapMode::Region;
  }
  camera_focus(camera, lat_, lon_);
}

void RegionView::enter(globe::OrbitCamera& camera, double lat, double lon,
                       const terrain::TerrainSet& terrain) {
  (void)terrain;
  focus_camera(camera, lat, lon);
  const float alt = globe::map_altitude(camera);
  camera.distance = camera.surface_radius + std::min(alt, k_region_open_altitude);
  update(camera);
}

void RegionView::leave(globe::OrbitCamera& camera) {
  if (!active()) {
    return;
  }
  reset_view(camera);
  camera.distance = std::max(camera.distance, camera.surface_radius + k_globe_return_altitude);
  update(camera);
}

void RegionView::reset_view(globe::OrbitCamera& camera) noexcept {
  camera.heading_radians = 0.f;
  camera.tilt_bias_radians = 0.f;
}

globe::OrbitControlConfig RegionView::control_config() const noexcept {
  return globe::map_control_config();
}

bool RegionView::on_wheel(globe::OrbitCamera& camera, float wheel, int px, int py,
                          int width, int height, const terrain::TerrainSet& terrain) {
  if (wheel == 0.f) {
    return false;
  }
  const bool was = active();
  const terrain::TerrainSet* t = terrain.loaded() ? &terrain : nullptr;
  prepare_map_camera(camera, t);
  // Keep the ground under the cursor where it is: zoom, then turn the globe
  // so that point comes back under the cursor.
  const auto hit = globe::pick_globe(camera, px, py, width, height, 1.f);
  globe::apply_orbit_zoom(camera, wheel, control_config());
  prepare_map_camera(camera, t);
  if (hit) {
    for (int k = 0; k < 2; ++k) {
      if (!globe::apply_grab_orbit(camera, hit->point, px, py, width, height, 1.f)) {
        break;
      }
      prepare_map_camera(camera, t);
    }
  }
  update(camera);
  return was != active();
}

bool RegionView::on_turn(globe::OrbitCamera& camera, float dx, float dy) noexcept {
  if (!active() || (dx == 0.f && dy == 0.f)) {
    return false;
  }
  constexpr float k_two_pi = 6.2831853f;
  camera.heading_radians = std::fmod(camera.heading_radians + dx * 0.006f, k_two_pi);
  // Drag up leans the view toward the horizon.
  camera.tilt_bias_radians = std::clamp(camera.tilt_bias_radians - dy * 0.004f, -0.9f, 1.1f);
  return true;
}

namespace {

// Move the camera focus by `fwd` / `right` radians of arc along the view.
void move_focus(globe::OrbitCamera& camera, float fwd, float right) noexcept {
  const globe::Vec3 d = globe::normalize(camera.focus_direction());
  const globe::Vec3 f = camera.view_forward();
  const globe::Vec3 e = globe::normalize(globe::cross(f, d));
  const globe::Vec3 nd = globe::normalize(d + f * fwd + e * right);
  camera.pitch_radians = std::asin(std::clamp(nd.y, -1.f, 1.f));
  camera.yaw_radians = std::atan2(nd.x, nd.z);
}

}  // namespace

void RegionView::pan_pixels(globe::OrbitCamera& camera, float dx, float dy,
                            int height) noexcept {
  // Visible ground height at the focus is about 0.83 x altitude (45 degree
  // field of view); drag moves the ground with the cursor.
  const float per_px = 0.83f * globe::map_altitude(camera) / static_cast<float>(std::max(height, 1));
  move_focus(camera, dy * per_px, -dx * per_px);
}

bool RegionView::on_keys(globe::OrbitCamera& camera, const platform::HeldKeys& keys,
                         float dt, int height) noexcept {
  if (!keys.any()) {
    return false;
  }
  dt = std::clamp(dt, 0.f, 0.1f);
  const float px = 700.f * dt;  // about 700 screen pixels per second
  float dx = 0.f;
  float dy = 0.f;
  dx += keys.left ? px : 0.f;
  dx -= keys.right ? px : 0.f;
  dy += keys.up ? px : 0.f;
  dy -= keys.down ? px : 0.f;
  if (dx != 0.f || dy != 0.f) {
    pan_pixels(camera, dx, dy, height);
  }
  if (active()) {
    const float turn = (keys.turn_right ? 1.f : 0.f) - (keys.turn_left ? 1.f : 0.f);
    const float tilt = (keys.tilt_up ? 1.f : 0.f) - (keys.tilt_down ? 1.f : 0.f);
    (void)on_turn(camera, turn * 220.f * dt, -tilt * 160.f * dt);
  }
  update(camera);
  return true;
}

void RegionView::draw_overlay(draw::Image& image) const {
  if (!active()) {
    return;
  }
  // Title strip, like the reference's top bar.
  const int w = image.width();
  std::string title = theater_
                          ? "OPERATIONAL THEATER: " + theater_->name + " SECTOR MAP"
                          : "REGION: " + (place_.empty() ? std::string("OPEN WATER") : place_);
  title = upper_utf8(title);
  const int bar_y = 34;
  const auto m = text::measure(title, 15);
  const int bar_w = std::max(600, m.width + 40);
  image.fill_rect(w / 2 - bar_w / 2, bar_y, bar_w, 26, draw::Rgba{10, 18, 24, 200});
  text_at(image, w / 2 - m.width / 2, bar_y + (26 - m.height) / 2, title, 15,
          draw::Rgba{214, 226, 230, 255});
  const std::string hint =
      "DRAG: PAN    RIGHT-DRAG / [ ]  PGUP PGDN: TURN AND TILT    HOME: NORTH UP    V: TACTICAL    ESC: GLOBE";
  const auto hm = text::measure(hint, 12);
  // Its own dimmer strip, so the hint reads over bright farmland too.
  const int hint_w = std::max(bar_w, hm.width + 24);
  image.fill_rect(w / 2 - hint_w / 2, bar_y + 26, hint_w, hm.height + 8,
                  draw::Rgba{10, 18, 24, 150});
  text_at(image, w / 2 - hm.width / 2, bar_y + 30, hint, 12, draw::Rgba{170, 188, 196, 240});
}

}  // namespace gsg::app
