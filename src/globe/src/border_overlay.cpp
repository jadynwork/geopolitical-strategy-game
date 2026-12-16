#include "gsg/globe/border_overlay.hpp"

#include "gsg/globe/raster.hpp"

#include <chrono>
#include <cmath>
#include <thread>

namespace gsg::globe {
namespace {

bool nearly_equal(float a, float b) noexcept {
  return std::fabs(a - b) <= 1e-6f;
}

void draw_world_polyline_vp(gsg::draw::Image& image, const OrbitCamera& camera,
                            std::span<const Vec3> points, gsg::draw::Rgba color,
                            float radius, const Mat4& vp,
                            int stroke_width) noexcept {
  if (points.size() < 2 || image.width() <= 0 || image.height() <= 0) {
    return;
  }

  const Vec3 center = camera.target;
  const Vec3 eye = camera.eye_position();
  const int width = stroke_width < 1 ? 1 : stroke_width;

  for (std::size_t i = 0; i + 1 < points.size(); ++i) {
    const auto visible =
        clip_segment_to_front(points[i], points[i + 1], center, eye, radius);
    for (const auto& seg : visible) {
      float ax = 0.f;
      float ay = 0.f;
      float bx = 0.f;
      float by = 0.f;
      if (!project_to_pixel(vp, seg.a, image.width(), image.height(), ax, ay)) {
        continue;
      }
      if (!project_to_pixel(vp, seg.b, image.width(), image.height(), bx, by)) {
        continue;
      }
      draw_image_line_thick(image, static_cast<int>(std::lround(ax)),
                            static_cast<int>(std::lround(ay)),
                            static_cast<int>(std::lround(bx)),
                            static_cast<int>(std::lround(by)), color, width);
    }
  }
}

}  // namespace

bool BorderViewKey::matches(const BorderViewKey& o) const noexcept {
  return width == o.width && height == o.height && nearly_equal(yaw, o.yaw) &&
         nearly_equal(pitch, o.pitch) && nearly_equal(distance, o.distance) &&
         nearly_equal(fovy, o.fovy) && nearly_equal(target.x, o.target.x) &&
         nearly_equal(target.y, o.target.y) &&
         nearly_equal(target.z, o.target.z);
}

BorderViewKey make_border_view_key(const OrbitCamera& camera, int width,
                                   int height) noexcept {
  BorderViewKey key;
  key.width = width;
  key.height = height;
  key.yaw = camera.yaw_radians;
  key.pitch = camera.pitch_radians;
  key.distance = camera.distance;
  key.fovy = camera.fovy_radians;
  key.target = camera.target;
  return key;
}

BorderGeometry build_border_geometry(std::span<const LatLonRing> rings,
                                     float radius) {
  BorderGeometry geo;
  geo.rings.reserve(rings.size());
  for (const auto& ring : rings) {
    std::vector<Vec3> pts;
    pts.reserve(ring.points.size());
    for (const auto& ll : ring.points) {
      pts.push_back(lat_lon_to_point(ll, Vec3{0.f, 0.f, 0.f}, radius));
    }
    geo.vertex_count += pts.size();
    geo.rings.push_back(std::move(pts));
  }
  return geo;
}

void draw_world_polyline(gsg::draw::Image& image, const OrbitCamera& camera,
                         std::span<const Vec3> points, gsg::draw::Rgba color,
                         float radius) noexcept {
  if (image.width() <= 0 || image.height() <= 0) {
    return;
  }
  const float aspect = static_cast<float>(image.width()) /
                       static_cast<float>(image.height());
  const Mat4 vp = camera.view_projection_matrix(aspect);
  draw_world_polyline_vp(image, camera, points, color, radius, vp, 1);
}

void project_border_overlay(BorderOverlayCache& cache,
                            const BorderGeometry& geometry,
                            const OrbitCamera& camera, int width, int height,
                            gsg::draw::Rgba color, float radius,
                            int stroke_width) {
  const auto t0 = std::chrono::steady_clock::now();

  cache.key = make_border_view_key(camera, width, height);
  cache.overlay = gsg::draw::Image(width, height, gsg::draw::Rgba{0, 0, 0, 0});
  cache.valid = false;

  if (width <= 0 || height <= 0 || geometry.rings.empty()) {
    cache.valid = true;
    cache.last_project_ms = 0.0;
    return;
  }

  const float aspect = static_cast<float>(width) / static_cast<float>(height);
  const Mat4 vp = camera.view_projection_matrix(aspect);
  const int sw = stroke_width < 1 ? 1 : stroke_width;

  unsigned nthreads = std::thread::hardware_concurrency();
  if (nthreads < 1) {
    nthreads = 1;
  }
  if (nthreads > 8) {
    nthreads = 8;
  }

  if (nthreads == 1 || geometry.rings.size() < 32) {
    for (const auto& ring : geometry.rings) {
      draw_world_polyline_vp(cache.overlay, camera, ring, color, radius, vp,
                             sw);
    }
  } else {
    std::vector<gsg::draw::Image> locals;
    locals.reserve(nthreads);
    for (unsigned t = 0; t < nthreads; ++t) {
      locals.emplace_back(width, height, gsg::draw::Rgba{0, 0, 0, 0});
    }

    std::vector<std::thread> pool;
    pool.reserve(nthreads);
    const std::size_t n = geometry.rings.size();
    for (unsigned t = 0; t < nthreads; ++t) {
      pool.emplace_back([&, t] {
        const std::size_t begin = n * static_cast<std::size_t>(t) / nthreads;
        const std::size_t end =
            n * static_cast<std::size_t>(t + 1) / nthreads;
        for (std::size_t i = begin; i < end; ++i) {
          draw_world_polyline_vp(locals[t], camera, geometry.rings[i], color,
                                 radius, vp, sw);
        }
      });
    }
    for (auto& th : pool) {
      th.join();
    }

    auto& dst = cache.overlay.bytes();
    for (unsigned t = 0; t < nthreads; ++t) {
      const auto& src = locals[t].bytes();
      for (std::size_t i = 0; i + 3 < src.size(); i += 4) {
        if (src[i + 3] != 0) {
          dst[i] = src[i];
          dst[i + 1] = src[i + 1];
          dst[i + 2] = src[i + 2];
          dst[i + 3] = src[i + 3];
        }
      }
    }
  }

  const auto t1 = std::chrono::steady_clock::now();
  cache.last_project_ms =
      std::chrono::duration<double, std::milli>(t1 - t0).count();
  cache.valid = true;
}

void ensure_border_overlay(BorderOverlayCache& cache,
                           const BorderGeometry& geometry,
                           const OrbitCamera& camera, int width, int height,
                           gsg::draw::Rgba color, float radius,
                           int stroke_width) {
  const BorderViewKey key = make_border_view_key(camera, width, height);
  if (cache.valid && cache.key.matches(key)) {
    return;
  }
  project_border_overlay(cache, geometry, camera, width, height, color, radius,
                         stroke_width);
}

void blit_border_overlay(gsg::draw::Image& dest,
                         const gsg::draw::Image& overlay) noexcept {
  if (dest.width() != overlay.width() || dest.height() != overlay.height()) {
    return;
  }
  auto& dst = dest.bytes();
  const auto& src = overlay.bytes();
  for (std::size_t i = 0; i + 3 < src.size(); i += 4) {
    if (src[i + 3] != 0) {
      dst[i] = src[i];
      dst[i + 1] = src[i + 1];
      dst[i + 2] = src[i + 2];
      dst[i + 3] = 255;
    }
  }
}

}  // namespace gsg::globe
