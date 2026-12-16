#include "gsg/borders/borders.hpp"
#include "gsg/draw/ppm.hpp"
#include "gsg/globe/border_overlay.hpp"
#include "gsg/globe/camera.hpp"
#include "gsg/globe/mesh.hpp"
#include "gsg/globe/raster.hpp"
#include "gsg/globe/shade.hpp"

#include <iostream>
#include <string>
#include <vector>

#ifndef GSG_BORDERS_MANIFEST
#error "GSG_BORDERS_MANIFEST must be set to the ADM0 manifest path"
#endif

namespace {

[[nodiscard]] std::vector<gsg::globe::LatLonRing> adm0_rings_from_dataset(
    const gsg::borders::Dataset& dataset) {
  std::vector<gsg::globe::LatLonRing> rings;
  for (const auto& country : dataset.countries) {
    for (const auto& ring : country.rings) {
      gsg::globe::LatLonRing out;
      out.points.reserve(ring.points.size());
      for (const auto& p : ring.points) {
        out.points.push_back(gsg::globe::LatLon{
            static_cast<float>(p.lat),
            static_cast<float>(p.lon),
        });
      }
      rings.push_back(std::move(out));
    }
  }
  return rings;
}

}  // namespace

int main(int argc, char** argv) {
  const std::string path =
      (argc > 1) ? argv[1]
                 : std::string("src/globe/samples/globe_borders.ppm");

  constexpr int k_lat = 16;
  constexpr int k_lon = 24;
  const auto mesh = gsg::globe::make_uv_sphere(k_lat, k_lon, 1.f);

  gsg::globe::OrbitCamera camera;
  camera.distance = 2.8f;

  const auto dataset = gsg::borders::load_manifest(GSG_BORDERS_MANIFEST);
  const auto latlon_rings = adm0_rings_from_dataset(dataset);
  const auto border_geom =
      gsg::globe::build_border_geometry(latlon_rings, 1.f);

  gsg::draw::Image image(640, 480);
  gsg::globe::draw_shaded_globe(image, camera);

  gsg::globe::WireframeStyle wire{};
  wire.clear_background = false;
  wire.line = {70, 85, 100, 255};
  gsg::globe::draw_wireframe(image, mesh, camera, wire);

  gsg::globe::BorderOverlayCache cache;
  gsg::globe::project_border_overlay(cache, border_geom, camera, image.width(),
                                     image.height(),
                                     gsg::draw::Rgba{210, 215, 225, 255}, 1.f);
  gsg::globe::blit_border_overlay(image, cache.overlay);

  if (!gsg::draw::write_ppm(image, path)) {
    std::cerr << "Failed to write " << path << '\n';
    return 1;
  }
  std::cout << "Wrote " << path << " (shaded globe + ADM0 borders, "
            << border_geom.vertex_count << " verts, project "
            << cache.last_project_ms << " ms)\n";
  return 0;
}
