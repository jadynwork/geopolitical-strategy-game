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

  const float ndotl = std::max(0.f, dot(n, l));
  float intensity = style.ambient + (1.f - style.ambient) * ndotl;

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
                       const ShadeStyle& style, float radius) noexcept {
  if (image.width() <= 0 || image.height() <= 0 || !(radius > 0.f)) {
    return;
  }
  if (style.clear_background) {
    image.clear(style.background);
  }

  const Vec3 eye = camera.eye_position();
  const Vec3 center = camera.target;

  for (int y = 0; y < image.height(); ++y) {
    for (int x = 0; x < image.width(); ++x) {
      const Ray ray = ray_from_pixel(camera, x, y, image.width(), image.height());
      const auto t = intersect_sphere(ray, center, radius);
      if (!t) {
        continue;
      }
      const Vec3 point = ray.origin + normalize(ray.direction) * (*t);
      const Vec3 normal = normalize(point - center);
      const Vec3 view = normalize(eye - point);
      image.set(x, y, shade_normal(normal, view, style));
    }
  }
}

}  // namespace gsg::globe
