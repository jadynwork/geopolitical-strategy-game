#include "region_view.hpp"

#include "gsg/draw/image.hpp"
#include "gsg/globe/map_view.hpp"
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

void RegionView::enter(globe::OrbitCamera& camera, double lat, double lon,
                       const terrain::TerrainSet& terrain) {
  if (mode_ == MapMode::Globe) {
    saved_ = camera;
  }
  // Real imagery pack if the point is on one, else the grid cell.
  bool placed = false;
  for (const auto& t : terrain.theaters()) {
    if (t.contains(lat, lon)) {
      lat_ = t.center.lat;
      lon_ = t.center.lon;
      const double mlat = (t.north - t.south) / 6.0;
      const double mlon = (t.east - t.west) / 6.0;
      west_ = t.west + mlon;
      east_ = t.east - mlon;
      south_ = t.south + mlat;
      north_ = t.north - mlat;
      placed = true;
      break;
    }
  }
  if (!placed) {
    const auto cell = terrain::theater_cell(lat, lon);
    lat_ = cell.center.lat;
    lon_ = cell.center.lon;
    const double mlat = (cell.north - cell.south) / 6.0;
    const double mlon = (cell.east - cell.west) / 6.0;
    west_ = cell.west + mlon;
    east_ = cell.east - mlon;
    south_ = cell.south + mlat;
    north_ = cell.north - mlat;
  }
  mode_ = MapMode::Region;
  theater_ = nullptr;
  // The tilted camera looks north from south of its focus point; aim a
  // little south of the centre so the whole frame sits in view.
  focus_camera(camera, lat_ - (north_ - south_) * 0.1, lon_);
  camera.distance = camera.surface_radius + k_region_start_altitude;
}

void RegionView::leave(globe::OrbitCamera& camera) {
  if (mode_ != MapMode::Region) {
    return;
  }
  mode_ = MapMode::Globe;
  theater_ = nullptr;
  camera = saved_;
  // Come back out a little above the globe's zoom limit, over the region.
  focus_camera(camera, lat_, lon_);
  camera.distance = std::max(camera.distance, camera.surface_radius + k_globe_min_altitude * 1.6f);
}

globe::OrbitControlConfig RegionView::control_config() const noexcept {
  globe::OrbitControlConfig c = globe::map_control_config();
  if (active()) {
    c.min_distance = 1.f + globe::k_map_min_altitude;
    c.max_distance = 1.f + k_region_max_altitude;
  } else {
    c.min_distance = 1.f + k_globe_min_altitude;
  }
  return c;
}

bool RegionView::on_wheel(globe::OrbitCamera& camera, float wheel,
                          const terrain::TerrainSet& terrain) {
  if (wheel == 0.f) {
    return false;
  }
  const auto cfg = control_config();
  const float alt = camera.distance - camera.surface_radius;
  if (active()) {
    if (wheel < 0.f && camera.distance >= cfg.max_distance - 1e-5f) {
      leave(camera);
      return true;
    }
  } else if (wheel > 0.f && camera.distance <= cfg.min_distance + 1e-5f &&
             alt < k_globe_min_altitude * 1.05f) {
    double lat = 0;
    double lon = 0;
    camera_focus(camera, lat, lon);
    if (terrain.loaded() && terrain::cell_land_fraction(terrain, terrain::theater_cell(lat, lon)) > 0.04f) {
      enter(camera, lat, lon, terrain);
      return true;
    }
  }
  globe::apply_orbit_zoom(camera, wheel, cfg);
  return false;
}

void RegionView::constrain(globe::OrbitCamera& camera) const noexcept {
  if (!active()) {
    return;
  }
  double lat = 0;
  double lon = 0;
  camera_focus(camera, lat, lon);
  // Focus sits south of what the tilted camera shows; allow it a little
  // past the southern frame edge.
  const double span = north_ - south_;
  const double clat = std::clamp(lat, south_ - span * 0.25, north_ - span * 0.1);
  const double clon = std::clamp(lon, west_, east_);
  if (clat != lat || clon != lon) {
    focus_camera(camera, clat, clon);
  }
}

void RegionView::draw_overlay(draw::Image& image) const {
  if (!active()) {
    return;
  }
  // Title strip, like the reference's top bar.
  const int w = image.width();
  const std::string name = theater_ ? theater_->name : std::string("Loading region");
  std::string title = "OPERATIONAL THEATER: " + name + (theater_ ? " SECTOR MAP" : "");
  for (auto& ch : title) {
    ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
  }
  const int bar_y = 34;
  image.fill_rect(w / 2 - 300, bar_y, 600, 26, draw::Rgba{10, 18, 24, 200});
  const auto m = text::measure(title, 15);
  text_at(image, w / 2 - m.width / 2, bar_y + (26 - m.height) / 2, title, 15,
          draw::Rgba{214, 226, 230, 255});
  const std::string hint = "V: TACTICAL VIEW    ESC / ZOOM OUT: GLOBE";
  const auto hm = text::measure(hint, 12);
  text_at(image, w / 2 - hm.width / 2, bar_y + 30, hint, 12, draw::Rgba{150, 170, 178, 230});
  if (!theater_) {
    const std::string msg = "Building region map...";
    const auto mm = text::measure(msg, 22);
    text_at(image, w / 2 - mm.width / 2, image.height() / 2 - mm.height / 2, msg, 22,
            draw::Rgba{230, 236, 238, 255});
  }
}

}  // namespace gsg::app
