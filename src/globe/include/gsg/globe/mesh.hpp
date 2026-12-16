#pragma once

#include "gsg/globe/math.hpp"

#include <cstdint>
#include <vector>

namespace gsg::globe {

struct Mesh {
  std::vector<Vec3> positions;
  std::vector<Vec3> normals;
  std::vector<std::uint32_t> indices;  ///< Triangle list
  int lat_segments = 0;
  int lon_segments = 0;
};

/// UV unit sphere.
///
/// Segment counts (both required ≥ 2 for lon, ≥ 2 for lat):
/// - `lat_segments`: number of stacks from north pole to south pole
/// - `lon_segments`: number of slices around the Y axis
///
/// Counts:
/// - vertices = (lat_segments + 1) * (lon_segments + 1)  (seam vertices duplicated)
/// - triangles = lat_segments * lon_segments * 2
/// - indices = triangles * 3
[[nodiscard]] Mesh make_uv_sphere(int lat_segments, int lon_segments,
                                  float radius = 1.f);

[[nodiscard]] inline int sphere_vertex_count(int lat_segments,
                                             int lon_segments) noexcept {
  return (lat_segments + 1) * (lon_segments + 1);
}

[[nodiscard]] inline int sphere_triangle_count(int lat_segments,
                                               int lon_segments) noexcept {
  return lat_segments * lon_segments * 2;
}

[[nodiscard]] inline int sphere_index_count(int lat_segments,
                                            int lon_segments) noexcept {
  return sphere_triangle_count(lat_segments, lon_segments) * 3;
}

}  // namespace gsg::globe
