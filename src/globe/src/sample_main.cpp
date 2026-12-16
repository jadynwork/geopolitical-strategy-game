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
#error "GSG_BORDERS_MANIFEST must be set to the border manifest path"
#endif

namespace {

constexpr gsg::draw::Rgba k_adm0_color{230, 235, 245, 255};
constexpr gsg::draw::Rgba k_adm1_color{130, 145, 160, 255};

[[nodiscard]] gsg::globe::LatLonRing ring_to_latlon(
    const gsg::borders::Ring& ring) {
  gsg::globe::LatLonRing out;
  out.points.reserve(ring.points.size());
  for (const auto& p : ring.points) {
    out.points.push_back(gsg::globe::LatLon{static_cast<float>(p.lat),
                                            static_cast<float>(p.lon)});
  }
  return out;
}

[[nodiscard]] std::vector<gsg::globe::LatLonRing> adm0_rings(
    const gsg::borders::Dataset& dataset) {
  std::vector<gsg::globe::LatLonRing> rings;
  for (const auto& country : dataset.countries) {
    for (const auto& ring : country.rings) {
      rings.push_back(ring_to_latlon(ring));
    }
  }
  return rings;
}

[[nodiscard]] std::vector<gsg::globe::LatLonRing> adm1_rings(
    const gsg::borders::Dataset& dataset) {
  std::vector<gsg::globe::LatLonRing> rings;
  for (const auto& country : dataset.countries) {
    for (const auto& region : country.regions) {
      for (const auto& ring : region.rings) {
        rings.push_back(ring_to_latlon(ring));
      }
    }
  }
  return rings;
}

}  // namespace

int main(int argc, char** argv) {
  // Default sample shows ADM0 + ADM1. Pass a path ending in globe_borders.ppm
  // to emit the country-only image used previously.
  const std::string path =
      (argc > 1) ? argv[1]
                 : std::string("src/globe/samples/globe_adm1.ppm");
  const bool with_adm1 = path.find("globe_borders.ppm") == std::string::npos;

  constexpr int k_lat = 16;
  constexpr int k_lon = 24;
  const auto mesh = gsg::globe::make_uv_sphere(k_lat, k_lon, 1.f);

  gsg::globe::OrbitCamera camera;
  camera.distance = 2.8f;

  const auto dataset = gsg::borders::load_manifest(GSG_BORDERS_MANIFEST);
  const auto adm0_geom =
      gsg::globe::build_border_geometry(adm0_rings(dataset), 1.f);
  const auto adm1_geom =
      gsg::globe::build_border_geometry(adm1_rings(dataset), 1.f);

  gsg::draw::Image image(640, 480);
  gsg::globe::draw_shaded_globe(image, camera);

  gsg::globe::WireframeStyle wire{};
  wire.clear_background = false;
  wire.line = {70, 85, 100, 255};
  gsg::globe::draw_wireframe(image, mesh, camera, wire);

  gsg::globe::BorderOverlayCache adm1_cache;
  gsg::globe::BorderOverlayCache adm0_cache;
  if (with_adm1) {
    gsg::globe::project_border_overlay(adm1_cache, adm1_geom, camera,
                                       image.width(), image.height(),
                                       k_adm1_color, 1.f, /*stroke_width=*/1);
    gsg::globe::blit_border_overlay(image, adm1_cache.overlay);
  }
  gsg::globe::project_border_overlay(adm0_cache, adm0_geom, camera,
                                     image.width(), image.height(),
                                     k_adm0_color, 1.f, /*stroke_width=*/2);
  gsg::globe::blit_border_overlay(image, adm0_cache.overlay);

  if (!gsg::draw::write_ppm(image, path)) {
    std::cerr << "Failed to write " << path << '\n';
    return 1;
  }
  std::cout << "Wrote " << path << " (ADM0 verts=" << adm0_geom.vertex_count
            << " project_ms=" << adm0_cache.last_project_ms;
  if (with_adm1) {
    std::cout << ", ADM1 verts=" << adm1_geom.vertex_count
              << " project_ms=" << adm1_cache.last_project_ms;
  }
  std::cout << ")\n";
  return 0;
}
