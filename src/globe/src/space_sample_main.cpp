#include "gsg/draw/image.hpp"
#include "gsg/draw/ppm.hpp"
#include "gsg/globe/camera.hpp"
#include "gsg/globe/shade.hpp"
#include "gsg/globe/solar.hpp"

#include <iostream>
#include <string>

namespace {

void render_view(gsg::draw::Image& image, const gsg::globe::OrbitCamera& camera,
                 std::int32_t year, int doy) {
  gsg::globe::draw_space_backdrop(image, camera, year, doy);
  gsg::globe::ShadeStyle shade{};
  shade.clear_background = false;
  shade.light_direction = gsg::globe::solar_earth_light_direction();
  shade.ambient = 0.50f;
  gsg::globe::draw_shaded_globe(image, camera, shade, 1.f, 1);
}

}  // namespace

/// Renders window-sized composition previews: space backdrop + Earth globe
/// stand-in (no borders/UI). Writes the starting view and a rotated camera
/// view so the world-space backdrop and sun-lit Earth can be compared.
int main(int argc, char** argv) {
  const std::string out_a =
      argc > 1 ? argv[1] : "space_backdrop_preview.ppm";
  const std::string out_b =
      argc > 2 ? argv[2] : "space_backdrop_preview_orbit.ppm";
  constexpr int k_w = 1280;
  constexpr int k_h = 720;
  constexpr std::int32_t k_year = 2026;
  constexpr int k_doy = 1;  // 2026-01-01 start date

  gsg::globe::OrbitCamera camera;
  gsg::globe::apply_globe_view_framing(camera);

  gsg::draw::Image image(k_w, k_h);
  render_view(image, camera, k_year, k_doy);
  if (!gsg::draw::write_ppm(image, out_a)) {
    std::cerr << "failed to write " << out_a << '\n';
    return 1;
  }
  std::cout << "wrote " << out_a << '\n';

  // Clearly different camera angle: yaw so the sun/planets slide across the
  // view while remaining readable; Earth's brighter side stays sun-facing.
  camera.yaw_radians += 0.45f;
  camera.pitch_radians = 0.12f;
  render_view(image, camera, k_year, k_doy);
  if (!gsg::draw::write_ppm(image, out_b)) {
    std::cerr << "failed to write " << out_b << '\n';
    return 1;
  }
  std::cout << "wrote " << out_b << '\n';
  return 0;
}
