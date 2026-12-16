#include "gsg/globe/camera.hpp"
#include "gsg/globe/math.hpp"
#include "gsg/globe/mesh.hpp"

#include <cmath>
#include <iostream>
#include <string>

namespace {

int g_failed = 0;

void expect(bool cond, const std::string& label) {
  if (!cond) {
    std::cerr << "FAIL: " << label << '\n';
    ++g_failed;
  } else {
    std::cout << "ok: " << label << '\n';
  }
}

void test_vertex_index_counts() {
  constexpr int lat = 8;
  constexpr int lon = 12;
  const auto mesh = gsg::globe::make_uv_sphere(lat, lon, 1.f);
  expect(static_cast<int>(mesh.positions.size()) ==
             gsg::globe::sphere_vertex_count(lat, lon),
         "vertex count matches formula");
  expect(mesh.normals.size() == mesh.positions.size(),
         "normal count matches vertex count");
  expect(static_cast<int>(mesh.indices.size()) ==
             gsg::globe::sphere_index_count(lat, lon),
         "index count matches formula");
  expect(mesh.lat_segments == lat && mesh.lon_segments == lon,
         "segment counts stored on mesh");
}

void test_indices_in_range() {
  constexpr int lat = 6;
  constexpr int lon = 10;
  const auto mesh = gsg::globe::make_uv_sphere(lat, lon, 1.f);
  const auto n = mesh.positions.size();
  bool ok = true;
  for (auto idx : mesh.indices) {
    if (idx >= n) {
      ok = false;
      break;
    }
  }
  expect(ok, "all indices in range");
  expect(mesh.indices.size() % 3 == 0, "indices form triangles");
}

void test_normals_unit_length() {
  const auto mesh = gsg::globe::make_uv_sphere(10, 14, 1.5f);
  bool ok = true;
  for (const auto& n : mesh.normals) {
    const float len = gsg::globe::length(n);
    if (std::abs(len - 1.f) > 1e-4f) {
      ok = false;
      break;
    }
  }
  expect(ok, "normals are unit length");
}

void test_center_projects_near_image_center() {
  gsg::globe::OrbitCamera camera;
  camera.target = {0.f, 0.f, 0.f};
  camera.yaw_radians = 0.4f;
  camera.pitch_radians = 0.25f;
  camera.distance = 3.f;

  constexpr int w = 200;
  constexpr int h = 150;
  const float aspect = static_cast<float>(w) / static_cast<float>(h);
  const auto vp = camera.view_projection_matrix(aspect);

  float px = 0.f;
  float py = 0.f;
  expect(gsg::globe::project_to_pixel(vp, camera.target, w, h, px, py),
         "sphere center projects successfully");

  const float cx = static_cast<float>(w) * 0.5f;
  const float cy = static_cast<float>(h) * 0.5f;
  expect(std::abs(px - cx) < 1.5f, "projected center near image center X");
  expect(std::abs(py - cy) < 1.5f, "projected center near image center Y");
}

}  // namespace

int main() {
  test_vertex_index_counts();
  test_indices_in_range();
  test_normals_unit_length();
  test_center_projects_near_image_center();

  if (g_failed != 0) {
    std::cerr << g_failed << " assertion(s) failed\n";
    return 1;
  }
  std::cout << "all globe tests passed\n";
  return 0;
}
