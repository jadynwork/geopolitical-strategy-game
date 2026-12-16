#include "gsg/borders/borders.hpp"
#include "gsg/borders/lookup.hpp"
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
constexpr gsg::draw::Rgba k_country_hl_color{255, 196, 64, 255};
constexpr gsg::draw::Rgba k_region_hl_color{64, 210, 230, 255};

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

[[nodiscard]] std::vector<gsg::globe::LatLonRing> adm0_rings_for_iso(
    const gsg::borders::Dataset& dataset, const std::string& iso) {
  std::vector<gsg::globe::LatLonRing> rings;
  const auto* country = gsg::borders::find_country(dataset, iso);
  if (!country) {
    return rings;
  }
  for (const auto& ring : country->rings) {
    rings.push_back(ring_to_latlon(ring));
  }
  return rings;
}

[[nodiscard]] std::vector<gsg::globe::LatLonRing> adm1_rings_for_region(
    const gsg::borders::Dataset& dataset, const std::string& iso,
    const std::string& region_id) {
  std::vector<gsg::globe::LatLonRing> rings;
  const auto* country = gsg::borders::find_country(dataset, iso);
  if (!country) {
    return rings;
  }
  for (const auto& region : country->regions) {
    if (region.id != region_id) {
      continue;
    }
    for (const auto& ring : region.rings) {
      rings.push_back(ring_to_latlon(ring));
    }
    break;
  }
  return rings;
}

}  // namespace

int main(int argc, char** argv) {
  // Path suffixes:
  //   globe_adm1.ppm            — ADM0 + ADM1
  //   globe_borders.ppm         — ADM0 only
  //   globe_highlight.ppm       — ADM0 + amber USA
  //   globe_region_highlight.ppm — ADM0 + amber USA + cyan Kansas
  //   globe_rotation_a.ppm      — ADM0 at rotation A (borders intact)
  //   globe_rotation_b.ppm      — ADM0 at rotation B (borders intact)
  const std::string path =
      (argc > 1) ? argv[1]
                 : std::string("src/globe/samples/globe_region_highlight.ppm");
  const bool rotation_a =
      path.find("globe_rotation_a.ppm") != std::string::npos;
  const bool rotation_b =
      path.find("globe_rotation_b.ppm") != std::string::npos;
  const bool rotation_sample = rotation_a || rotation_b;
  const bool with_adm1 =
      !rotation_sample &&
      path.find("globe_borders.ppm") == std::string::npos &&
      path.find("globe_highlight.ppm") == std::string::npos &&
      path.find("globe_region_highlight.ppm") == std::string::npos;
  const bool with_country_hl =
      path.find("globe_highlight.ppm") != std::string::npos ||
      path.find("globe_region_highlight.ppm") != std::string::npos;
  const bool with_region_hl =
      path.find("globe_region_highlight.ppm") != std::string::npos;

  constexpr int k_lat = 16;
  constexpr int k_lon = 24;
  const auto mesh = gsg::globe::make_uv_sphere(k_lat, k_lon, 1.f);

  gsg::globe::OrbitCamera camera;
  gsg::globe::apply_globe_view_framing(camera);
  if (rotation_a) {
    camera.yaw_radians = 1.570796327f + 0.55f;
    camera.pitch_radians = 0.20f;
  } else if (rotation_b) {
    camera.yaw_radians = 1.570796327f + 2.40f;
    camera.pitch_radians = -0.15f;
  } else if (with_country_hl) {
    camera.yaw_radians = 1.570796327f + 1.71f;
    camera.pitch_radians = 0.35f;
  }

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

  if (with_country_hl) {
    const auto usa = gsg::globe::build_border_geometry(
        adm0_rings_for_iso(dataset, "USA"), 1.f);
    gsg::globe::BorderOverlayCache hl;
    gsg::globe::project_border_overlay(hl, usa, camera, image.width(),
                                       image.height(), k_country_hl_color, 1.f,
                                       /*stroke_width=*/3);
    gsg::globe::blit_border_overlay(image, hl.overlay);
    std::cout << "country highlight USA verts=" << usa.vertex_count
              << " project_ms=" << hl.last_project_ms << '\n';
  }

  if (with_region_hl) {
    // Kansas / geographic-center-ish point used by lookup tests.
    const gsg::borders::BorderIndex index(dataset);
    const auto hit = index.query(/*lat=*/39.0, /*lon=*/-98.0);
    if (!hit.found || !hit.has_region) {
      std::cerr << "Failed to resolve Kansas region for sample\n";
      return 1;
    }
    const auto region = gsg::globe::build_border_geometry(
        adm1_rings_for_region(dataset, hit.iso, hit.region_id), 1.f);
    gsg::globe::BorderOverlayCache rhl;
    gsg::globe::project_border_overlay(rhl, region, camera, image.width(),
                                       image.height(), k_region_hl_color, 1.f,
                                       /*stroke_width=*/2);
    gsg::globe::blit_border_overlay(image, rhl.overlay);
    std::cout << "region highlight " << hit.region_name << " (" << hit.region_id
              << ") verts=" << region.vertex_count
              << " project_ms=" << rhl.last_project_ms << '\n';
  }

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
