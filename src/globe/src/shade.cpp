#include "gsg/globe/shade.hpp"

#include "gsg/globe/pick.hpp"

#include <algorithm>
#include <cmath>

namespace gsg::globe {
namespace {

std::uint8_t to_u8(float x) noexcept {
  if (x <= 0.f) {
    return 0;
  }
  if (x >= 1.f) {
    return 255;
  }
  return static_cast<std::uint8_t>(x * 255.f + 0.5f);
}

}  // namespace

gsg::draw::Rgba shade_normal(Vec3 unit_normal, Vec3 view_dir,
                             const ShadeStyle& style) noexcept {
  const Vec3 n = normalize(unit_normal);
  const Vec3 l = normalize(style.light_direction);
  const Vec3 v = normalize(view_dir);

  // Half-Lambert wrap keeps the sunward side brighter with a readable falloff
  // even when the camera sees mostly the night hemisphere (cinematic framing).
  const float ndotl = dot(n, l);
  const float day = std::max(0.f, ndotl * 0.5f + 0.5f);
  float intensity = style.ambient + (1.f - style.ambient) * (day * day);

  // Darker limb: less intensity when the normal faces away from the viewer.
  const float ndotv = std::max(0.f, dot(n, v));
  const float limb = 1.f - style.limb_strength * (1.f - ndotv);
  intensity *= std::max(0.f, limb);

  const float r = (style.albedo.r / 255.f) * intensity;
  const float g = (style.albedo.g / 255.f) * intensity;
  const float b = (style.albedo.b / 255.f) * intensity;
  return gsg::draw::Rgba{to_u8(r), to_u8(g), to_u8(b), 255};
}

void draw_shaded_globe(gsg::draw::Image& image, const OrbitCamera& camera,
                       const ShadeStyle& style, float radius,
                       int sample_step) noexcept {
  if (image.width() <= 0 || image.height() <= 0 || !(radius > 0.f)) {
    return;
  }
  if (style.clear_background) {
    image.clear(style.background);
  }

  const int step = sample_step < 1 ? 1 : sample_step;
  const Vec3 eye = camera.eye_position();
  const Vec3 center = camera.target;
  const int w = image.width();
  const int h = image.height();

  for (int y = 0; y < h; y += step) {
    for (int x = 0; x < w; x += step) {
      const int sx = x + step / 2;
      const int sy = y + step / 2;
      const Ray ray = ray_from_pixel(camera, sx < w ? sx : x, sy < h ? sy : y,
                                     w, h);
      const auto t = intersect_sphere(ray, center, radius);
      if (!t) {
        if (step > 1 && style.clear_background) {
          // Background already cleared; leave the block empty.
        }
        continue;
      }
      const Vec3 point = ray.origin + normalize(ray.direction) * (*t);
      const Vec3 normal = normalize(point - center);
      const Vec3 view = normalize(eye - point);
      const auto color = shade_normal(normal, view, style);
      if (step <= 1) {
        image.set(x, y, color);
      } else {
        image.fill_rect(x, y, step, step, color);
      }
    }
  }
}

}  // namespace gsg::globe
