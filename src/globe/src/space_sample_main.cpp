#include "gsg/draw/image.hpp"
#include "gsg/draw/ppm.hpp"
#include "gsg/globe/camera.hpp"
#include "gsg/globe/shade.hpp"
#include "gsg/globe/solar.hpp"

#include <iostream>
#include <string>

/// Renders a window-sized composition preview: space backdrop + Earth globe
/// stand-in (no borders/UI). Used to verify the cinematic solar-system look.
int main(int argc, char** argv) {
  const std::string out =
      argc > 1 ? argv[1] : "space_backdrop_preview.ppm";
  constexpr int k_w = 1280;
  constexpr int k_h = 720;

  gsg::draw::Image image(k_w, k_h);
  gsg::globe::draw_space_backdrop(image, 2000, 45);

  gsg::globe::OrbitCamera camera;
  camera.distance = 2.8f;
  gsg::globe::ShadeStyle shade{};
  shade.clear_background = false;
  gsg::globe::draw_shaded_globe(image, camera, shade, 1.f, 1);

  if (!gsg::draw::write_ppm(image, out)) {
    std::cerr << "failed to write " << out << '\n';
    return 1;
  }
  std::cout << "wrote " << out << '\n';
  return 0;
}
