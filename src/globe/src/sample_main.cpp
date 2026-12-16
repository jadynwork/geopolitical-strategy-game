#include "gsg/draw/ppm.hpp"
#include "gsg/globe/camera.hpp"
#include "gsg/globe/mesh.hpp"
#include "gsg/globe/polyline.hpp"
#include "gsg/globe/raster.hpp"
#include "gsg/globe/shade.hpp"

#include <iostream>
#include <string>

int main(int argc, char** argv) {
  const std::string path =
      (argc > 1) ? argv[1]
                 : std::string("src/globe/samples/globe_shaded.ppm");

  constexpr int k_lat = 16;
  constexpr int k_lon = 24;
  const auto mesh = gsg::globe::make_uv_sphere(k_lat, k_lon, 1.f);

  // Default camera faces +X so the hand-written test polyline is on the front.
  gsg::globe::OrbitCamera camera;
  camera.distance = 2.8f;

  gsg::draw::Image image(320, 240);
  gsg::globe::draw_shaded_globe(image, camera);

  gsg::globe::WireframeStyle wire{};
  wire.clear_background = false;
  wire.line = {90, 110, 130, 255};
  gsg::globe::draw_wireframe(image, mesh, camera, wire);

  const auto path_ll = gsg::globe::sample_test_polyline();
  gsg::globe::draw_lat_lon_polyline(image, camera, path_ll,
                                    gsg::draw::Rgba{240, 200, 80, 255}, 1.f);

  if (!gsg::draw::write_ppm(image, path)) {
    std::cerr << "Failed to write " << path << '\n';
    return 1;
  }
  std::cout << "Wrote " << path
            << " (shaded globe + wireframe + test polyline)\n";
  return 0;
}
