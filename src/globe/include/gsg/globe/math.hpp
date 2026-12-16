#pragma once

#include <cmath>

namespace gsg::globe {

struct Vec3 {
  float x = 0.f;
  float y = 0.f;
  float z = 0.f;
};

struct Vec4 {
  float x = 0.f;
  float y = 0.f;
  float z = 0.f;
  float w = 1.f;
};

/// 4×4 matrix, **column-major** (m[col * 4 + row]). Written here — no GLM.
struct Mat4 {
  float m[16]{};
};

[[nodiscard]] inline Vec3 operator+(Vec3 a, Vec3 b) noexcept {
  return {a.x + b.x, a.y + b.y, a.z + b.z};
}
[[nodiscard]] inline Vec3 operator-(Vec3 a, Vec3 b) noexcept {
  return {a.x - b.x, a.y - b.y, a.z - b.z};
}
[[nodiscard]] inline Vec3 operator*(Vec3 v, float s) noexcept {
  return {v.x * s, v.y * s, v.z * s};
}

[[nodiscard]] inline float dot(Vec3 a, Vec3 b) noexcept {
  return a.x * b.x + a.y * b.y + a.z * b.z;
}

[[nodiscard]] inline Vec3 cross(Vec3 a, Vec3 b) noexcept {
  return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z,
          a.x * b.y - a.y * b.x};
}

[[nodiscard]] inline float length(Vec3 v) noexcept {
  return std::sqrt(dot(v, v));
}

[[nodiscard]] inline Vec3 normalize(Vec3 v) noexcept {
  const float len = length(v);
  if (len <= 0.f) {
    return {0.f, 0.f, 0.f};
  }
  return v * (1.f / len);
}

[[nodiscard]] Mat4 mat4_identity() noexcept;
[[nodiscard]] Mat4 mat4_multiply(const Mat4& a, const Mat4& b) noexcept;
[[nodiscard]] Vec4 mat4_mul_vec4(const Mat4& m, Vec4 v) noexcept;

/// Right-handed look-at: eye → target, Y-up.
[[nodiscard]] Mat4 mat4_look_at(Vec3 eye, Vec3 target, Vec3 up) noexcept;

/// Right-handed perspective; `fovy_radians`, `aspect = width/height`.
[[nodiscard]] Mat4 mat4_perspective(float fovy_radians, float aspect,
                                    float z_near, float z_far) noexcept;

}  // namespace gsg::globe
