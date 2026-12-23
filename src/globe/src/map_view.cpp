#include "gsg/globe/map_view.hpp"

#include "gsg/globe/ground_view.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace gsg::globe {
namespace {

constexpr double k_deg = 3.14159265358979323846 / 180.0;

float smoothstep(float a, float b, float x) noexcept {
  const float t = std::clamp((x - a) / (b - a), 0.f, 1.f);
  return t * t * (3.f - 2.f * t);
}

}  // namespace

Vec3 lat_lon_to_unit(double lat_deg, double lon_deg) noexcept {
  const double la = lat_deg * k_deg;
  const double lo = lon_deg * k_deg;
  // pick.hpp: lon = atan2(-z, x), lat = asin(y).
  return Vec3{static_cast<float>(std::cos(la) * std::cos(lo)),
              static_cast<float>(std::sin(la)),
              static_cast<float>(-std::cos(la) * std::sin(lo))};
}

float map_altitude(const OrbitCamera& camera) noexcept {
  return std::max(camera.distance - camera.surface_radius, 1e-6f);
}

float map_detail(const OrbitCamera& camera) noexcept {
  const float lo = std::log(k_map_min_altitude);
  const float hi = std::log(k_map_globe_altitude);
  const float a = std::log(map_altitude(camera));
  return std::clamp((hi - a) / (hi - lo), 0.f, 1.f);
}

float map_exaggeration(const OrbitCamera& camera) noexcept {
  return 1.f + 2.f * smoothstep(0.4f, 1.f, map_detail(camera));
}

void update_map_camera(OrbitCamera& camera, float ground_units) noexcept {
  const float r = camera.surface_radius;
  // Never sink into exaggerated mountains.
  const float min_d = r + std::max(0.f, ground_units) + k_map_min_altitude * 0.6f;
  camera.distance = std::max(camera.distance, min_d);
  const float detail = map_detail(camera);
  // Automatic lean for the zoom, plus whatever the player added. The
  // player's share fades out toward the globe view, which is always
  // straight down with north up.
  const float region = smoothstep(0.35f, 0.55f, detail);
  const float tilt = k_map_max_tilt * smoothstep(0.35f, 1.f, detail) +
                     camera.tilt_bias_radians * region;
  camera.tilt_radians = std::clamp(tilt, 0.f, k_map_user_max_tilt);
  const float alt = map_altitude(camera);
  camera.z_near = std::clamp(alt * 0.15f, 1e-5f, 0.1f);
  camera.z_far = camera.distance + 3.f * r + 40.f;
}

OrbitControlConfig map_control_config() noexcept {
  OrbitControlConfig c;
  c.zoom_altitude = true;
  c.zoom_per_wheel = 0.22f;
  c.min_distance = 1.f + k_map_min_altitude;
  c.max_distance = 1.f + k_map_max_altitude;
  return c;
}

bool project_lat_lon(const OrbitCamera& camera, int width, int height,
                     double lat_deg, double lon_deg, float& px, float& py,
                     const SurfaceHeightFn& height_fn) noexcept {
  return GroundView(camera, width, height, height_fn)
      .project_lat_lon(lat_deg, lon_deg, px, py);
}

void shade_polygons(gsg::draw::Image& image,
                    const std::vector<std::vector<std::array<float, 2>>>& rings,
                    gsg::draw::Rgba color) {
  const int w = image.width();
  const int h = image.height();
  if (w <= 0 || h <= 0 || color.a == 0) {
    return;
  }
  // Rows of the image an edge crosses, at the middle of each row.
  const auto row_from = [h](float y) {
    return static_cast<int>(std::clamp(std::ceil(y - 0.5f), 0.f, static_cast<float>(h)));
  };
  const auto each_edge = [&](auto&& visit) {
    for (const auto& ring : rings) {
      for (std::size_t i = 0; i < ring.size(); ++i) {
        const auto& a = ring[i];
        const auto& b = ring[i + 1 < ring.size() ? i + 1 : 0];
        visit(a, b, row_from(std::min(a[1], b[1])), row_from(std::max(a[1], b[1])));
      }
    }
  };
  // Where edges cross each row: counted first, then kept row after row.
  std::vector<std::size_t> start(static_cast<std::size_t>(h) + 1, 0);
  each_edge([&](const auto&, const auto&, int y0, int y1) {
    for (int y = y0; y < y1; ++y) {
      ++start[static_cast<std::size_t>(y) + 1];
    }
  });
  for (std::size_t y = 1; y < start.size(); ++y) {
    start[y] += start[y - 1];
  }
  std::vector<float> cross(start.back());
  std::vector<std::size_t> next(start.begin(), start.end() - 1);
  each_edge([&](const auto& a, const auto& b, int y0, int y1) {
    for (int y = y0; y < y1; ++y) {
      const float sy = static_cast<float>(y) + 0.5f;
      cross[next[static_cast<std::size_t>(y)]++] =
          a[0] + (sy - a[1]) * (b[0] - a[0]) / (b[1] - a[1]);
    }
  });

  const auto edge_px = [w](float x) {
    return static_cast<int>(std::clamp(std::ceil(x - 0.5f), 0.f, static_cast<float>(w)));
  };
  for (int y = 0; y < h; ++y) {
    const std::size_t from = start[static_cast<std::size_t>(y)];
    const std::size_t to = start[static_cast<std::size_t>(y) + 1];
    std::sort(cross.data() + from, cross.data() + to);
    for (std::size_t i = from; i + 1 < to; i += 2) {
      const int x1 = edge_px(cross[i + 1]);
      for (int x = edge_px(cross[i]); x < x1; ++x) {
        std::uint8_t* p =
            image.bytes().data() + (static_cast<std::size_t>(y) * w + static_cast<std::size_t>(x)) * 4;
        if (p[3] == 0) {
          p[0] = color.r;
          p[1] = color.g;
          p[2] = color.b;
          p[3] = color.a;
        } else if (p[3] == 255) {
          const int a = color.a;
          p[0] = static_cast<std::uint8_t>((color.r * a + p[0] * (255 - a)) / 255);
          p[1] = static_cast<std::uint8_t>((color.g * a + p[1] * (255 - a)) / 255);
          p[2] = static_cast<std::uint8_t>((color.b * a + p[2] * (255 - a)) / 255);
        }
      }
    }
  }
}

}  // namespace gsg::globe
