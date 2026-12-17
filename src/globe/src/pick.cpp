#include "gsg/globe/pick.hpp"

#include <cmath>

namespace gsg::globe {
namespace {

constexpr float k_pi = 3.14159265358979323846f;
constexpr float k_rad_to_deg = 180.f / k_pi;

}  // namespace

void direction_to_lat_lon(Vec3 unit_from_center, float& latitude_deg,
                          float& longitude_deg) noexcept {
  const Vec3 n = normalize(unit_from_center);
  float y = n.y;
  if (y > 1.f) {
    y = 1.f;
  } else if (y < -1.f) {
    y = -1.f;
  }
  latitude_deg = std::asin(y) * k_rad_to_deg;
  longitude_deg = std::atan2(-n.z, n.x) * k_rad_to_deg;
}

Ray ray_from_pixel(const OrbitCamera& camera, int pixel_x, int pixel_y,
                   int image_width, int image_height) noexcept {
  Ray ray{};
  ray.origin = camera.eye_position();
  if (image_width <= 0 || image_height <= 0) {
    ray.direction = {0.f, 0.f, -1.f};
    return ray;
  }

  const float aspect = static_cast<float>(image_width) /
                       static_cast<float>(image_height);
  const float nx =
      (2.f * (static_cast<float>(pixel_x) + 0.5f) /
       static_cast<float>(image_width)) -
      1.f;
  const float ny =
      1.f - (2.f * (static_cast<float>(pixel_y) + 0.5f) /
             static_cast<float>(image_height));

  const float tan_half = std::tan(camera.fovy_radians * 0.5f);
  const float vx = nx * aspect * tan_half;
  const float vy = ny * tan_half;

  const Vec3 eye = ray.origin;
  const Vec3 f = normalize(camera.look_target() - eye);
  const Vec3 s = normalize(cross(f, camera.up_hint()));
  const Vec3 u = cross(s, f);
  // View looks down -Z; unproject (vx, vy, -1) into world.
  ray.direction = normalize(s * vx + u * vy + f);
  return ray;
}

std::optional<float> intersect_sphere(const Ray& ray, Vec3 center,
                                      float radius) noexcept {
  if (!(radius > 0.f)) {
    return std::nullopt;
  }
  const Vec3 d = normalize(ray.direction);
  const Vec3 oc = ray.origin - center;
  const float b = 2.f * dot(oc, d);
  const float c = dot(oc, oc) - radius * radius;
  const float disc = b * b - 4.f * c;
  if (disc < 0.f) {
    return std::nullopt;
  }
  const float sqrt_disc = std::sqrt(disc);
  const float t0 = (-b - sqrt_disc) * 0.5f;
  const float t1 = (-b + sqrt_disc) * 0.5f;
  constexpr float k_eps = 1e-5f;
  if (t0 > k_eps) {
    return t0;
  }
  if (t1 > k_eps) {
    return t1;
  }
  return std::nullopt;
}

std::optional<GlobeHit> pick_globe(const OrbitCamera& camera, int pixel_x,
                                   int pixel_y, int image_width,
                                   int image_height, float radius) noexcept {
  const Ray ray =
      ray_from_pixel(camera, pixel_x, pixel_y, image_width, image_height);
  const auto t = intersect_sphere(ray, camera.target, radius);
  if (!t) {
    return std::nullopt;
  }
  GlobeHit hit{};
  hit.t = *t;
  hit.point = ray.origin + normalize(ray.direction) * (*t);
  const Vec3 from_center = hit.point - camera.target;
  direction_to_lat_lon(from_center, hit.latitude_deg, hit.longitude_deg);
  return hit;
}

}  // namespace gsg::globe
