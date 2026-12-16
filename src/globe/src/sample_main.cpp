#include "gsg/draw/ppm.hpp"
#include "gsg/globe/camera.hpp"
#include "gsg/globe/mesh.hpp"
#include "gsg/globe/raster.hpp"

#include <iostream>
#include <string>

int main(int argc, char** argv) {
  const std::string path =
      (argc > 1) ? argv[1] : std::string("src/globe/samples/globe_wireframe.ppm");

  constexpr int k_lat = 16;
  constexpr int k_lon = 24;
  const auto mesh = gsg::globe::make_uv_sphere(k_lat, k_lon, 1.f);

  gsg::globe::OrbitCamera camera;
  camera.yaw_radians = 0.6f;
  camera.pitch_radians = 0.35f;
  camera.distance = 2.8f;

  gsg::draw::Image image(320, 240);
  gsg::globe::draw_wireframe(image, mesh, camera);

  if (!gsg::draw::write_ppm(image, path)) {
    std::cerr << "Failed to write " << path << '\n';
    return 1;
  }
  std::cout << "Wrote " << path << " (" << k_lat << "x" << k_lon
            << " segments)\n";
  return 0;
}
