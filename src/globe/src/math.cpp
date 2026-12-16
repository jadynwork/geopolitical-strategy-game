#include "gsg/globe/math.hpp"

namespace gsg::globe {

Mat4 mat4_identity() noexcept {
  Mat4 m{};
  m.m[0] = m.m[5] = m.m[10] = m.m[15] = 1.f;
  return m;
}

Mat4 mat4_multiply(const Mat4& a, const Mat4& b) noexcept {
  Mat4 out{};
  for (int col = 0; col < 4; ++col) {
    for (int row = 0; row < 4; ++row) {
      float sum = 0.f;
      for (int k = 0; k < 4; ++k) {
        sum += a.m[k * 4 + row] * b.m[col * 4 + k];
      }
      out.m[col * 4 + row] = sum;
    }
  }
  return out;
}

Vec4 mat4_mul_vec4(const Mat4& m, Vec4 v) noexcept {
  return {
      m.m[0] * v.x + m.m[4] * v.y + m.m[8] * v.z + m.m[12] * v.w,
      m.m[1] * v.x + m.m[5] * v.y + m.m[9] * v.z + m.m[13] * v.w,
      m.m[2] * v.x + m.m[6] * v.y + m.m[10] * v.z + m.m[14] * v.w,
      m.m[3] * v.x + m.m[7] * v.y + m.m[11] * v.z + m.m[15] * v.w,
  };
}

Mat4 mat4_look_at(Vec3 eye, Vec3 target, Vec3 up) noexcept {
  const Vec3 f = normalize(target - eye);
  const Vec3 s = normalize(cross(f, up));
  const Vec3 u = cross(s, f);

  Mat4 m = mat4_identity();
  m.m[0] = s.x;
  m.m[4] = s.y;
  m.m[8] = s.z;
  m.m[1] = u.x;
  m.m[5] = u.y;
  m.m[9] = u.z;
  m.m[2] = -f.x;
  m.m[6] = -f.y;
  m.m[10] = -f.z;
  m.m[12] = -dot(s, eye);
  m.m[13] = -dot(u, eye);
  m.m[14] = dot(f, eye);
  return m;
}

Mat4 mat4_perspective(float fovy_radians, float aspect, float z_near,
                      float z_far) noexcept {
  Mat4 m{};
  const float f = 1.f / std::tan(fovy_radians * 0.5f);
  m.m[0] = f / aspect;
  m.m[5] = f;
  m.m[10] = (z_far + z_near) / (z_near - z_far);
  m.m[11] = -1.f;
  m.m[14] = (2.f * z_far * z_near) / (z_near - z_far);
  return m;
}

}  // namespace gsg::globe
