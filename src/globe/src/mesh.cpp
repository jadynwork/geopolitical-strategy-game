#include "gsg/globe/mesh.hpp"

#include <cmath>
#include <stdexcept>

namespace gsg::globe {

Mesh make_uv_sphere(int lat_segments, int lon_segments, float radius) {
  if (lat_segments < 2 || lon_segments < 3) {
    throw std::invalid_argument(
        "make_uv_sphere requires lat_segments >= 2 and lon_segments >= 3");
  }
  if (!(radius > 0.f)) {
    throw std::invalid_argument("make_uv_sphere radius must be positive");
  }

  constexpr float k_pi = 3.14159265358979323846f;
  Mesh mesh;
  mesh.lat_segments = lat_segments;
  mesh.lon_segments = lon_segments;

  const int verts = sphere_vertex_count(lat_segments, lon_segments);
  mesh.positions.reserve(static_cast<std::size_t>(verts));
  mesh.normals.reserve(static_cast<std::size_t>(verts));

  for (int lat = 0; lat <= lat_segments; ++lat) {
    const float v = static_cast<float>(lat) / static_cast<float>(lat_segments);
    const float phi = v * k_pi;  // 0 at north pole
    const float sin_phi = std::sin(phi);
    const float cos_phi = std::cos(phi);
    for (int lon = 0; lon <= lon_segments; ++lon) {
      const float u =
          static_cast<float>(lon) / static_cast<float>(lon_segments);
      const float theta = u * (2.f * k_pi);
      const float sin_theta = std::sin(theta);
      const float cos_theta = std::cos(theta);
      Vec3 n{sin_phi * cos_theta, cos_phi, sin_phi * sin_theta};
      n = normalize(n);
      mesh.normals.push_back(n);
      mesh.positions.push_back(n * radius);
    }
  }

  mesh.indices.reserve(static_cast<std::size_t>(
      sphere_index_count(lat_segments, lon_segments)));
  const int stride = lon_segments + 1;
  for (int lat = 0; lat < lat_segments; ++lat) {
    for (int lon = 0; lon < lon_segments; ++lon) {
      const std::uint32_t i0 =
          static_cast<std::uint32_t>(lat * stride + lon);
      const std::uint32_t i1 = i0 + 1;
      const std::uint32_t i2 =
          static_cast<std::uint32_t>((lat + 1) * stride + lon);
      const std::uint32_t i3 = i2 + 1;
      mesh.indices.push_back(i0);
      mesh.indices.push_back(i2);
      mesh.indices.push_back(i1);
      mesh.indices.push_back(i1);
      mesh.indices.push_back(i2);
      mesh.indices.push_back(i3);
    }
  }
  return mesh;
}

}  // namespace gsg::globe
