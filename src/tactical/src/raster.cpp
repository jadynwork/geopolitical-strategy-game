#include "raster.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <thread>

namespace gsg::tactical::gfx {

// --- noise -------------------------------------------------------------------

float hash2(int x, int y) {
  std::uint32_t h = static_cast<std::uint32_t>(x) * 374761393u +
                    static_cast<std::uint32_t>(y) * 668265263u;
  h = (h ^ (h >> 13)) * 1274126177u;
  h ^= h >> 16;
  return static_cast<float>(h & 0xFFFFFFu) / static_cast<float>(0xFFFFFF);
}

float noise2(float x, float y) {
  const float fx = std::floor(x);
  const float fy = std::floor(y);
  const int ix = static_cast<int>(fx);
  const int iy = static_cast<int>(fy);
  float tx = x - fx;
  float ty = y - fy;
  tx = tx * tx * (3.f - 2.f * tx);
  ty = ty * ty * (3.f - 2.f * ty);
  const float a = hash2(ix, iy);
  const float b = hash2(ix + 1, iy);
  const float c = hash2(ix, iy + 1);
  const float d = hash2(ix + 1, iy + 1);
  return a + (b - a) * tx + (c - a) * ty + (a - b - c + d) * tx * ty;
}

float fbm2(float x, float y, int octaves) {
  float sum = 0.f;
  float amp = 0.5f;
  float norm = 0.f;
  for (int i = 0; i < octaves; ++i) {
    sum += noise2(x, y) * amp;
    norm += amp;
    x = x * 2.03f + 17.1f;
    y = y * 2.03f + 9.7f;
    amp *= 0.5f;
  }
  return sum / norm;
}

// --- mesh building -----------------------------------------------------------

namespace {

V3 tri_normal(V3 a, V3 b, V3 c) { return normalize(cross(b - a, c - a)); }

}  // namespace

void Mesh::append(const Mesh& other, const Xf& xf) {
  const float c = std::cos(xf.yaw);
  const float s = std::sin(xf.yaw);
  auto turn = [c, s](V3 d) { return V3{d.x * c + d.z * s, d.y, -d.x * s + d.z * c}; };
  const std::size_t first = tris.size();
  tris.insert(tris.end(), other.tris.begin(), other.tris.end());
  for (std::size_t i = first; i < tris.size(); ++i) {
    Tri& t = tris[i];
    for (auto& v : t.v) {
      v.p = turn(v.p * xf.scale) + xf.pos;
      v.n = turn(v.n);
    }
    t.origin = turn(t.origin * xf.scale) + xf.pos;
  }
}

void Mesh::tri(V3 a, V3 b, V3 c, Col col, Mat mat) {
  tri(a, b, c, col, col, col, mat);
}

void Mesh::tri(V3 a, V3 b, V3 c, Col ca, Col cb, Col cc, Mat mat) {
  const V3 n = tri_normal(a, b, c);
  Tri t;
  t.v[0] = {a, n, ca};
  t.v[1] = {b, n, cb};
  t.v[2] = {c, n, cc};
  t.mat = mat;
  t.two_sided = true;
  tris.push_back(t);
}

void Mesh::face(V3 a, V3 b, V3 c, V3 d, V3 outward, Col col, Mat mat) {
  V3 n = tri_normal(a, b, c);
  if (dot(n, outward) < 0.f) {
    std::swap(b, d);
    n = n * -1.f;
  }
  const V3 on = normalize(outward);
  Tri t;
  t.mat = mat;
  t.v[0] = {a, on, col};
  t.v[1] = {b, on, col};
  t.v[2] = {c, on, col};
  tris.push_back(t);
  t.v[0] = {a, on, col};
  t.v[1] = {c, on, col};
  t.v[2] = {d, on, col};
  tris.push_back(t);
}

void Mesh::smooth(const Vtx& a, const Vtx& b, const Vtx& c, Mat mat) {
  Tri t;
  t.mat = mat;
  t.v[0] = a;
  t.v[1] = b;
  t.v[2] = c;
  const V3 g = cross(b.p - a.p, c.p - a.p);
  if (dot(g, a.n + b.n + c.n) < 0.f) {
    std::swap(t.v[1], t.v[2]);
  }
  tris.push_back(t);
}

void Mesh::box(V3 lo, V3 hi, Col col, Mat mat) { box(lo, hi, col, col, mat); }

void Mesh::box(V3 lo, V3 hi, Col side, Col top, Mat mat) {
  const V3 p000{lo.x, lo.y, lo.z}, p100{hi.x, lo.y, lo.z};
  const V3 p010{lo.x, hi.y, lo.z}, p110{hi.x, hi.y, lo.z};
  const V3 p001{lo.x, lo.y, hi.z}, p101{hi.x, lo.y, hi.z};
  const V3 p011{lo.x, hi.y, hi.z}, p111{hi.x, hi.y, hi.z};
  face(p010, p110, p111, p011, {0, 1, 0}, top, mat);
  face(p000, p100, p101, p001, {0, -1, 0}, side * 0.6f, mat);
  face(p000, p010, p011, p001, {-1, 0, 0}, side, mat);
  face(p100, p110, p111, p101, {1, 0, 0}, side, mat);
  face(p000, p100, p110, p010, {0, 0, -1}, side, mat);
  face(p001, p101, p111, p011, {0, 0, 1}, side, mat);
}

void Mesh::box_rot(V3 center, V3 half, float yaw, Col col, Mat mat) {
  Mesh local;
  local.box(half * -1.f, half, col, mat);
  Xf xf;
  xf.pos = center;
  xf.yaw = yaw;
  const std::size_t first = tris.size();
  append(local, xf);
  for (std::size_t i = first; i < tris.size(); ++i) {
    tris[i].origin = V3{};
  }
}

void Mesh::beam(V3 a, V3 b, float hw, float hh, Col col, Mat mat) {
  const V3 axis = b - a;
  const float len = length(axis);
  if (len < 1e-5f) {
    return;
  }
  const V3 f = axis * (1.f / len);
  V3 side = cross(f, V3{0, 1, 0});
  if (length(side) < 1e-3f) {
    side = V3{1, 0, 0};
  }
  side = normalize(side);
  const V3 up = normalize(cross(side, f));
  const V3 s = side * hw;
  const V3 u = up * hh;
  const V3 c[8] = {a - s - u, a + s - u, a + s + u, a - s + u,
                   b - s - u, b + s - u, b + s + u, b - s + u};
  face(c[3], c[2], c[6], c[7], up, col, mat);
  face(c[0], c[1], c[5], c[4], up * -1.f, col * 0.7f, mat);
  face(c[1], c[2], c[6], c[5], side, col, mat);
  face(c[0], c[3], c[7], c[4], side * -1.f, col, mat);
  face(c[0], c[1], c[2], c[3], f * -1.f, col, mat);
  face(c[4], c[5], c[6], c[7], f, col, mat);
}

void Mesh::cylinder(V3 base, float r, float top_r, float h, int segs, Col col,
                    Mat mat, bool caps) {
  constexpr float two_pi = 6.2831853f;
  const float slope = (r - top_r) / std::max(h, 1e-4f);
  for (int i = 0; i < segs; ++i) {
    const float a0 = two_pi * static_cast<float>(i) / static_cast<float>(segs);
    const float a1 = two_pi * static_cast<float>(i + 1) / static_cast<float>(segs);
    const V3 d0{std::cos(a0), 0.f, std::sin(a0)};
    const V3 d1{std::cos(a1), 0.f, std::sin(a1)};
    const V3 n0 = normalize(V3{d0.x, slope, d0.z});
    const V3 n1 = normalize(V3{d1.x, slope, d1.z});
    const Vtx b0{base + d0 * r, n0, col};
    const Vtx b1{base + d1 * r, n1, col};
    const Vtx t0{base + d0 * top_r + V3{0, h, 0}, n0, col};
    const Vtx t1{base + d1 * top_r + V3{0, h, 0}, n1, col};
    smooth(b0, b1, t1, mat);
    smooth(b0, t1, t0, mat);
    if (caps) {
      const V3 up{0, 1, 0};
      smooth({base + V3{0, h, 0}, up, col}, {t0.p, up, col}, {t1.p, up, col}, mat);
    }
  }
}

void Mesh::cylinder_axis(V3 a, V3 b, float r, int segs, Col col, Mat mat,
                         bool caps) {
  constexpr float two_pi = 6.2831853f;
  const V3 f = normalize(b - a);
  V3 s = cross(f, V3{0, 1, 0});
  if (length(s) < 1e-3f) {
    s = V3{1, 0, 0};
  }
  s = normalize(s);
  const V3 u = normalize(cross(s, f));
  for (int i = 0; i < segs; ++i) {
    const float a0 = two_pi * static_cast<float>(i) / static_cast<float>(segs);
    const float a1 = two_pi * static_cast<float>(i + 1) / static_cast<float>(segs);
    const V3 d0 = s * std::cos(a0) + u * std::sin(a0);
    const V3 d1 = s * std::cos(a1) + u * std::sin(a1);
    const Vtx p0{a + d0 * r, d0, col};
    const Vtx p1{a + d1 * r, d1, col};
    const Vtx q0{b + d0 * r, d0, col};
    const Vtx q1{b + d1 * r, d1, col};
    smooth(p0, p1, q1, mat);
    smooth(p0, q1, q0, mat);
    if (caps) {
      const Col cc = col * 0.85f;
      smooth({a, f * -1.f, cc}, {p0.p, f * -1.f, cc}, {p1.p, f * -1.f, cc}, mat);
      smooth({b, f, cc}, {q0.p, f, cc}, {q1.p, f, cc}, mat);
    }
  }
}

void Mesh::ellipsoid(V3 c, V3 r, int rings, int segs, Col col, Mat mat,
                     bool hemi) {
  constexpr float pi = 3.14159265f;
  auto point = [&](int ring, int seg, V3& p, V3& n) {
    const float v = (hemi ? 0.5f : 1.f) * pi * static_cast<float>(ring) /
                    static_cast<float>(rings);
    const float u = 2.f * pi * static_cast<float>(seg) / static_cast<float>(segs);
    const V3 unit{std::sin(v) * std::cos(u), std::cos(v), std::sin(v) * std::sin(u)};
    p = c + V3{unit.x * r.x, unit.y * r.y, unit.z * r.z};
    n = normalize(V3{unit.x / r.x, unit.y / r.y, unit.z / r.z});
  };
  for (int i = 0; i < rings; ++i) {
    for (int j = 0; j < segs; ++j) {
      V3 p00, p01, p10, p11, n00, n01, n10, n11;
      point(i, j, p00, n00);
      point(i, j + 1, p01, n01);
      point(i + 1, j, p10, n10);
      point(i + 1, j + 1, p11, n11);
      if (i > 0) {
        smooth({p00, n00, col}, {p01, n01, col}, {p11, n11, col}, mat);
      }
      smooth({p00, n00, col}, {p11, n11, col}, {p10, n10, col}, mat);
    }
  }
}

void Mesh::capsule(V3 a, V3 b, float ra, float rb, Col col, Mat mat, int segs) {
  constexpr float two_pi = 6.2831853f;
  const V3 axis = b - a;
  const float len = length(axis);
  if (len < 1e-5f) {
    ellipsoid(a, {ra, ra, ra}, 3, segs, col, mat);
    return;
  }
  const V3 f = axis * (1.f / len);
  V3 s = cross(f, V3{0, 1, 0});
  if (length(s) < 1e-3f) {
    s = V3{1, 0, 0};
  }
  s = normalize(s);
  const V3 u = normalize(cross(s, f));
  const float slope = (ra - rb) / len;
  for (int i = 0; i < segs; ++i) {
    const float a0 = two_pi * static_cast<float>(i) / static_cast<float>(segs);
    const float a1 = two_pi * static_cast<float>(i + 1) / static_cast<float>(segs);
    const V3 d0 = s * std::cos(a0) + u * std::sin(a0);
    const V3 d1 = s * std::cos(a1) + u * std::sin(a1);
    const V3 n0 = normalize(d0 + f * slope);
    const V3 n1 = normalize(d1 + f * slope);
    smooth({a + d0 * ra, n0, col}, {a + d1 * ra, n1, col}, {b + d1 * rb, n1, col}, mat);
    smooth({a + d0 * ra, n0, col}, {b + d1 * rb, n1, col}, {b + d0 * rb, n0, col}, mat);
  }
  ellipsoid(a, {ra, ra, ra}, 3, segs, col, mat);
  ellipsoid(b, {rb, rb, rb}, 3, segs, col, mat);
}

void Mesh::pillow(V3 c, V3 r, Col col, Mat mat) {
  constexpr float pi = 3.14159265f;
  const int rings = 5;
  const int segs = 10;
  auto sp = [](float v, float e) { return std::copysign(std::pow(std::fabs(v), e), v); };
  auto point = [&](int ring, int seg, V3& p, V3& n) {
    const float v = pi * static_cast<float>(ring) / static_cast<float>(rings);
    const float u = 2.f * pi * static_cast<float>(seg) / static_cast<float>(segs);
    const float sv = std::sin(v), cv = std::cos(v), su = std::sin(u), cu = std::cos(u);
    const float e1 = 0.45f;  // vertical squareness
    const float e2 = 0.35f;  // horizontal squareness
    const V3 unit{sp(sv, e1) * sp(cu, e2), sp(cv, e1), sp(sv, e1) * sp(su, e2)};
    p = c + V3{unit.x * r.x, unit.y * r.y, unit.z * r.z};
    // Normal of the matching smooth ellipsoid is close enough for shading.
    n = normalize(V3{sv * cu / r.x, cv / r.y * 0.8f, sv * su / r.z});
  };
  for (int i = 0; i < rings; ++i) {
    for (int j = 0; j < segs; ++j) {
      V3 p00, p01, p10, p11, n00, n01, n10, n11;
      point(i, j, p00, n00);
      point(i, j + 1, p01, n01);
      point(i + 1, j, p10, n10);
      point(i + 1, j + 1, p11, n11);
      if (i > 0) {
        smooth({p00, n00, col}, {p01, n01, col}, {p11, n11, col}, mat);
      }
      if (i < rings - 1) {
        smooth({p00, n00, col}, {p11, n11, col}, {p10, n10, col}, mat);
      }
    }
  }
}

// --- camera ------------------------------------------------------------------

V3 Camera::unproject_ground(float sx, float sy, float ground_y) const {
  const V3 r = right();
  const V3 u = up();
  const V3 f = forward();
  const float a = (sx - static_cast<float>(width) * 0.5f - off_x) / zoom;
  const float b = -(sy - static_cast<float>(height) * 0.5f - off_y) / zoom;
  // Point on the view plane through the target, then march along forward.
  const V3 p = target + r * a + u * b;
  if (std::fabs(f.y) < 1e-5f) {
    return p;
  }
  const float t = (ground_y - p.y) / f.y;
  return p + f * t;
}

// --- render target -----------------------------------------------------------

void RenderTarget::resize(int w, int h) {
  w_ = std::max(w, 1);
  h_ = std::max(h, 1);
  depth.assign(static_cast<std::size_t>(w_ * h_), std::numeric_limits<float>::max());
  color.assign(static_cast<std::size_t>(w_ * h_), Col{0, 0, 0});
}

void RenderTarget::clear(Col background) {
  std::fill(depth.begin(), depth.end(), std::numeric_limits<float>::max());
  std::fill(color.begin(), color.end(), background);
}

// --- shadow map --------------------------------------------------------------

V3 ShadowMap::to_map(V3 p) const {
  const V3 d = p - center_;
  return {static_cast<float>(res_) * 0.5f + dot(d, right_) * scale_,
          static_cast<float>(res_) * 0.5f - dot(d, up_) * scale_, dot(d, fwd_)};
}

void ShadowMap::build(const std::vector<const Mesh*>& meshes, const Light& light,
                      V3 lo, V3 hi, int resolution) {
  res_ = resolution;
  fwd_ = light.to_sun * -1.f;
  right_ = normalize(cross(fwd_, V3{0, 1, 0}));
  up_ = normalize(cross(right_, fwd_));
  center_ = (lo + hi) * 0.5f;
  const float extent = length(hi - lo) * 0.5f + 1.f;
  scale_ = static_cast<float>(res_) / (2.f * extent);
  depth_.assign(static_cast<std::size_t>(res_ * res_), std::numeric_limits<float>::max());
  for (const Mesh* m : meshes) {
    for (const Tri& t : m->tris) {
      if (t.mat == Mat::Emissive) {
        continue;
      }
      const V3 a = to_map(t.v[0].p);
      const V3 b = to_map(t.v[1].p);
      const V3 c = to_map(t.v[2].p);
      const float area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
      if (std::fabs(area) < 1e-6f) {
        continue;
      }
      const int x0 = std::max(0, static_cast<int>(std::floor(std::min({a.x, b.x, c.x}))));
      const int x1 = std::min(res_ - 1, static_cast<int>(std::ceil(std::max({a.x, b.x, c.x}))));
      const int y0 = std::max(0, static_cast<int>(std::floor(std::min({a.y, b.y, c.y}))));
      const int y1 = std::min(res_ - 1, static_cast<int>(std::ceil(std::max({a.y, b.y, c.y}))));
      const float inv = 1.f / area;
      for (int y = y0; y <= y1; ++y) {
        const float py = static_cast<float>(y) + 0.5f;
        for (int x = x0; x <= x1; ++x) {
          const float px = static_cast<float>(x) + 0.5f;
          const float w0 = ((b.x - px) * (c.y - py) - (b.y - py) * (c.x - px)) * inv;
          const float w1 = ((c.x - px) * (a.y - py) - (c.y - py) * (a.x - px)) * inv;
          const float w2 = 1.f - w0 - w1;
          if (w0 < 0.f || w1 < 0.f || w2 < 0.f) {
            continue;
          }
          const float z = w0 * a.z + w1 * b.z + w2 * c.z;
          float& d = depth_[static_cast<std::size_t>(y * res_ + x)];
          if (z < d) {
            d = z;
          }
        }
      }
    }
  }
}

float ShadowMap::lit(V3 p) const {
  if (depth_.empty()) {
    return 1.f;
  }
  const V3 m = to_map(p);
  const float bias = 0.035f;
  const float fx = m.x - 0.5f;
  const float fy = m.y - 0.5f;
  const int ix = static_cast<int>(std::floor(fx));
  const int iy = static_cast<int>(std::floor(fy));
  const float tx = fx - static_cast<float>(ix);
  const float ty = fy - static_cast<float>(iy);
  float s[2][2];
  for (int j = 0; j < 2; ++j) {
    for (int i = 0; i < 2; ++i) {
      const int x = ix + i;
      const int y = iy + j;
      if (x < 0 || y < 0 || x >= res_ || y >= res_) {
        s[j][i] = 1.f;
        continue;
      }
      s[j][i] = m.z - bias > depth_[static_cast<std::size_t>(y * res_ + x)] ? 0.f : 1.f;
    }
  }
  const float top = s[0][0] + (s[0][1] - s[0][0]) * tx;
  const float bot = s[1][0] + (s[1][1] - s[1][0]) * tx;
  return top + (bot - top) * ty;
}

// --- ambient occlusion --------------------------------------------------------

void AoField::build(const std::vector<float>& heights, int w, int h,
                    float tpu, V3 origin) {
  w_ = w;
  h_ = h;
  tpu_ = tpu;
  origin_ = origin;
  ao_.assign(static_cast<std::size_t>(w * h), 1.f);
  static constexpr int k_dirs = 8;
  const float radius = 1.6f * tpu;  // texels
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      const float h0 = heights[static_cast<std::size_t>(y * w + x)];
      float occl = 0.f;
      for (int d = 0; d < k_dirs; ++d) {
        const float ang = 6.2831853f * static_cast<float>(d) / k_dirs;
        const float dx = std::cos(ang);
        const float dy = std::sin(ang);
        float best = 0.f;
        for (int step = 1; step <= 6; ++step) {
          const float dist = radius * static_cast<float>(step) / 6.f;
          const int sx = x + static_cast<int>(std::lround(dx * dist));
          const int sy = y + static_cast<int>(std::lround(dy * dist));
          if (sx < 0 || sy < 0 || sx >= w || sy >= h) {
            break;
          }
          const float rise = heights[static_cast<std::size_t>(sy * w + sx)] - h0;
          if (rise > 0.f) {
            const float world_dist = dist / tpu;
            const float sinv = rise / std::sqrt(rise * rise + world_dist * world_dist);
            best = std::max(best, sinv);
          }
        }
        occl += best;
      }
      ao_[static_cast<std::size_t>(y * w + x)] =
          1.f - 0.85f * occl / static_cast<float>(k_dirs);
    }
  }
}

float AoField::at(V3 p) const {
  if (ao_.empty()) {
    return 1.f;
  }
  const float fx = (p.x - origin_.x) * tpu_ - 0.5f;
  const float fy = (p.z - origin_.z) * tpu_ - 0.5f;
  const int ix = std::clamp(static_cast<int>(std::floor(fx)), 0, w_ - 2);
  const int iy = std::clamp(static_cast<int>(std::floor(fy)), 0, h_ - 2);
  const float tx = std::clamp(fx - static_cast<float>(ix), 0.f, 1.f);
  const float ty = std::clamp(fy - static_cast<float>(iy), 0.f, 1.f);
  const auto at = [&](int x, int y) { return ao_[static_cast<std::size_t>(y * w_ + x)]; };
  const float top = at(ix, iy) + (at(ix + 1, iy) - at(ix, iy)) * tx;
  const float bot = at(ix, iy + 1) + (at(ix + 1, iy + 1) - at(ix, iy + 1)) * tx;
  const float ground_ao = top + (bot - top) * ty;
  // Fades out with height above the ground.
  const float fade = std::clamp(p.y / 0.9f, 0.f, 1.f);
  return ground_ao + (1.f - ground_ao) * fade * 0.85f;
}

// --- materials ---------------------------------------------------------------

namespace {

Col material_detail(Mat mat, Col base, V3 wp, V3 lp, V3 n) {
  switch (mat) {
    case Mat::Sand: {
      const float big = fbm2(wp.x * 0.35f, wp.z * 0.35f, 3);
      const float mid = fbm2(wp.x * 2.1f, wp.z * 2.1f, 2);
      const float fine = hash2(static_cast<int>(wp.x * 38.f), static_cast<int>(wp.z * 38.f));
      Col c = mix(base, base * Col{1.06f, 1.03f, 0.97f}, big);
      c = c * (0.9f + 0.16f * mid);
      if (fine > 0.93f) {
        c = c * 0.78f;  // pebbles
      } else if (fine < 0.05f) {
        c = c * 1.12f;
      }
      // Darker dirt patches and fine grain.
      const float patch = fbm2(wp.x * 0.9f + 40.f, wp.z * 0.9f, 2);
      if (patch > 0.66f) {
        c = mix(c, c * Col{0.86f, 0.82f, 0.78f}, std::min(1.f, (patch - 0.66f) * 4.f));
      }
      const float grain = hash2(static_cast<int>(wp.x * 90.f), static_cast<int>(wp.z * 90.f));
      c = c * (0.95f + 0.1f * grain);
      // Faint wind ripples.
      const float ripple = std::sin((wp.x * 0.8f + wp.z * 0.6f) * 9.f + mid * 6.f);
      c = c * (0.985f + 0.03f * ripple * big);
      return c;
    }
    case Mat::Road: {
      const float mid = fbm2(wp.x * 1.6f, wp.z * 1.6f, 3);
      const float fine = hash2(static_cast<int>(wp.x * 30.f), static_cast<int>(wp.z * 30.f));
      Col c = base * (0.86f + 0.24f * mid);
      if (fine > 0.9f) {
        c = c * 0.85f;
      }
      // Darker packed patches where traffic runs.
      const float packed = fbm2(wp.x * 0.7f + 5.f, wp.z * 0.7f - 9.f, 2);
      c = c * (0.92f + 0.12f * packed);
      return c;
    }
    case Mat::MudBrick:
    case Mat::Plaster: {
      // Plaster with rain streaks; mud bricks show through where it flakes.
      const float u = std::fabs(n.x) > std::fabs(n.z) ? wp.z : wp.x;
      const float v = wp.y;
      const float streak = fbm2(u * 5.f, v * 0.7f, 2);
      const float blotch = fbm2(u * 1.3f + wp.y * 0.4f, v * 1.3f + 3.f, 3);
      Col c = base * (0.88f + 0.18f * streak);
      if (std::fabs(n.y) < 0.5f) {
        if (mat == Mat::MudBrick && blotch > 0.56f) {
          const float row = std::floor(v / 0.075f);
          const float off = std::fmod(row, 2.f) * 0.08f;
          const float bu = std::fmod(u + off + 100.f, 0.16f);
          const float bv = std::fmod(v + 100.f, 0.075f);
          const bool mortar = bu < 0.012f || bv < 0.010f;
          const Col brick = base * Col{0.92f, 0.82f, 0.72f} *
                            (0.85f + 0.2f * hash2(static_cast<int>(row), static_cast<int>((u + off) / 0.16f)));
          c = mortar ? base * 0.78f : brick;
        }
        // Dirt at the base of walls.
        const float base_dirt = std::clamp(1.f - wp.y / 0.35f, 0.f, 1.f);
        c = mix(c, c * Col{0.8f, 0.74f, 0.66f}, base_dirt * 0.7f);
      } else {
        c = c * (0.92f + 0.12f * fbm2(wp.x * 3.f, wp.z * 3.f, 2));
      }
      return c;
    }
    case Mat::Sandbag: {
      const float f = fbm2(lp.x * 22.f + lp.y * 9.f, lp.z * 22.f + lp.y * 7.f, 2);
      return base * (0.84f + 0.26f * f);
    }
    case Mat::Metal:
    case Mat::MetalZ: {
      const float axis = mat == Mat::Metal ? wp.x : wp.z;
      const float rib = std::sin(axis * 6.2831853f * 7.f);
      const bool vertical = std::fabs(n.y) < 0.5f;
      Col c = base * (vertical ? (0.9f + 0.1f * rib) : 1.f);
      const float rust = fbm2(wp.x * 2.5f + wp.y, wp.z * 2.5f + wp.y * 2.f, 3);
      if (rust > 0.58f) {
        c = mix(c, rgb(120, 70, 40), std::min(0.7f, (rust - 0.58f) * 3.f));
      }
      return c;
    }
    case Mat::Paint: {
      const float f = fbm2(lp.x * 4.f + lp.y * 2.f, lp.z * 4.f, 2);
      const float dust = std::clamp(0.5f - lp.y * 0.8f, 0.f, 0.5f);
      Col c = base * (0.9f + 0.16f * f);
      return mix(c, rgb(170, 140, 100), dust);
    }
    case Mat::Camo: {
      const float f = fbm2(lp.x * 9.f + lp.y * 5.f, lp.z * 9.f - lp.y * 4.f, 2);
      const float g = fbm2(lp.x * 13.f - lp.z * 6.f + 7.f, lp.y * 11.f + 3.f, 2);
      const Col brown = base * Col{0.72f, 0.62f, 0.52f};
      const Col olive = base * Col{0.68f, 0.74f, 0.56f};
      const Col light = base * Col{1.2f, 1.16f, 1.04f};
      if (f < 0.4f) {
        return brown;
      }
      if (g < 0.36f) {
        return olive;
      }
      return f > 0.62f ? light : base;
    }
    case Mat::Cloth: {
      const float f = hash2(static_cast<int>(lp.x * 60.f + lp.y * 40.f), static_cast<int>(lp.z * 60.f));
      return base * (0.93f + 0.1f * f);
    }
    case Mat::Foliage: {
      const float f = fbm2(wp.x * 7.f, wp.z * 7.f + wp.y * 3.f, 2);
      return base * (0.75f + 0.45f * f);
    }
    case Mat::Wood: {
      const float u = std::fabs(n.x) > std::fabs(n.z) ? wp.z : wp.x;
      const float grain = std::sin((u + wp.y * 0.1f) * 90.f + fbm2(u * 3.f, wp.y * 30.f, 2) * 6.f);
      const float plank = std::fmod(wp.y + 100.f, 0.12f) < 0.008f ? 0.7f : 1.f;
      return base * ((0.9f + 0.08f * grain) * plank);
    }
    case Mat::Concrete:
    case Mat::Rock: {
      const float f = fbm2(wp.x * 3.f + wp.y * 2.f, wp.z * 3.f - wp.y, 3);
      const float fine = hash2(static_cast<int>(wp.x * 50.f + wp.y * 31.f), static_cast<int>(wp.z * 50.f));
      return base * (0.8f + 0.3f * f + 0.06f * fine);
    }
    case Mat::Brick: {
      const bool vert = std::fabs(n.y) < 0.5f;
      if (!vert) {
        return base * (0.9f + 0.15f * fbm2(wp.x * 6.f, wp.z * 6.f, 2));
      }
      const float u = std::fabs(n.x) > std::fabs(n.z) ? wp.z : wp.x;
      const float v = wp.y;
      const float row = std::floor(v / 0.06f);
      const float off = std::fmod(row, 2.f) * 0.065f;
      const float bu = std::fmod(u + off + 100.f, 0.13f);
      const float bv = std::fmod(v + 100.f, 0.06f);
      const float brick = hash2(static_cast<int>((u + off) / 0.13f + 500.f), static_cast<int>(row + 500.f));
      Col c = base * (0.82f + 0.3f * brick);
      if (bu < 0.012f || bv < 0.01f) {
        c = rgb(150, 140, 128) * 0.9f;  // mortar
      }
      // Soot and grime toward the ground and in patches.
      const float grime = fbm2(u * 0.9f + 3.f, v * 1.4f, 3);
      c = c * (0.78f + 0.28f * grime) * (0.85f + 0.15f * std::min(1.f, v * 0.8f));
      return c;
    }
    case Mat::Snow: {
      const float f = fbm2(wp.x * 1.3f, wp.z * 1.3f, 3);
      const float fine = hash2(static_cast<int>(wp.x * 60.f), static_cast<int>(wp.z * 60.f));
      Col c = base * (0.93f + 0.07f * f + 0.03f * fine);
      // Wind-blown drifts: long soft ridges with cool blue troughs, and
      // trampled grey patches where the snow has been walked on.
      const float drift = fbm2(wp.x * 0.9f + wp.z * 0.35f, wp.z * 3.2f - wp.x * 0.4f, 3);
      c = mix(c, c * Col{0.82f, 0.88f, 1.f}, std::clamp((0.45f - drift) * 2.2f, 0.f, 0.45f));
      const float trod = fbm2(wp.x * 0.6f - 4.f, wp.z * 0.6f + 8.f, 3);
      c = mix(c, c * Col{0.8f, 0.8f, 0.82f}, std::clamp((trod - 0.62f) * 3.f, 0.f, 0.4f));
      return c;
    }
    case Mat::Water: {
      const float f = fbm2(wp.x * 1.5f + wp.z * 0.3f, wp.z * 4.f, 3);
      const float glint = fbm2(wp.x * 9.f, wp.z * 3.f, 2);
      Col c = base * (0.85f + 0.25f * f);
      if (glint > 0.72f) {
        c = mix(c, rgb(220, 235, 240), (glint - 0.72f) * 2.f);
      }
      return c;
    }
    case Mat::Grass: {
      // Base colour carries the grass; trodden mud shows through in patches.
      const float big = fbm2(wp.x * 0.45f + 17.f, wp.z * 0.45f, 3);
      const float mid = fbm2(wp.x * 2.3f, wp.z * 2.3f, 2);
      const float blade = hash2(static_cast<int>(wp.x * 70.f), static_cast<int>(wp.z * 70.f));
      Col c = base * (0.76f + 0.42f * mid) * (0.84f + 0.3f * blade);
      const Col dry = base * Col{1.25f, 1.12f, 0.85f};
      c = mix(c, dry, std::clamp((big - 0.55f) * 2.5f, 0.f, 0.6f));
      // Darker, lusher clumps a hand-span across, and short streaks of
      // flattened straw, so grass has visible texture at battle zoom.
      const float clump = fbm2(wp.x * 6.5f + 3.f, wp.z * 6.5f - 9.f, 2);
      c = mix(c, base * Col{0.62f, 0.78f, 0.6f}, std::clamp((clump - 0.55f) * 3.f, 0.f, 0.55f));
      const float streak = fbm2(wp.x * 14.f, wp.z * 3.5f, 2);
      c = mix(c, dry * 1.08f, std::clamp((streak - 0.68f) * 4.f, 0.f, 0.35f));
      return c;
    }
    case Mat::Thatch: {
      const float u = std::fabs(n.x) > std::fabs(n.z) ? wp.z : wp.x;
      const float strand = hash2(static_cast<int>(u * 90.f), static_cast<int>(wp.y * 12.f));
      return base * (0.8f + 0.3f * strand);
    }
    default:
      return base;
  }
}

// Bump detail: tilt the normal by the gradient of a height noise so flat
// sand and plaster catch the low sun.
V3 bump(Mat mat, V3 wp, V3 n) {
  float sx = 0.f, sz = 0.f;
  if (mat == Mat::Sand || mat == Mat::Road || mat == Mat::Grass || mat == Mat::Snow) {
    const float e = 0.02f;
    auto h = [](float x, float z) {
      return fbm2(x * 3.2f, z * 3.2f, 2) * 0.5f + noise2(x * 14.f, z * 14.f) * 0.18f;
    };
    const float h0 = h(wp.x, wp.z);
    sx = (h(wp.x + e, wp.z) - h0) / e;
    sz = (h(wp.x, wp.z + e) - h0) / e;
    const float k = mat == Mat::Road ? 0.06f : mat == Mat::Snow ? 0.05f : 0.09f;
    return normalize(V3{n.x - sx * k, n.y, n.z - sz * k});
  }
  if ((mat == Mat::MudBrick || mat == Mat::Plaster || mat == Mat::Brick) && std::fabs(n.y) < 0.5f) {
    const float u = std::fabs(n.x) > std::fabs(n.z) ? wp.z : wp.x;
    const float e = 0.01f;
    auto h = [](float a, float b) { return fbm2(a * 9.f, b * 9.f, 2); };
    const float h0 = h(u, wp.y);
    const float du = (h(u + e, wp.y) - h0) / e * 0.03f;
    const float dv = (h(u, wp.y + e) - h0) / e * 0.03f;
    const V3 t = std::fabs(n.x) > std::fabs(n.z) ? V3{0, 0, 1} : V3{1, 0, 0};
    return normalize(n - t * du - V3{0, 1, 0} * dv);
  }
  return n;
}

struct ProjTri {
  float x[3], y[3], z[3];
  const Tri* tri;
  bool flip;
};

void raster_band(RenderTarget& rt, const std::vector<ProjTri>& tris, int y_begin,
                 int y_end, const ShadeContext& ctx, V3 view_dir) {
  const int w = rt.width();
  const Light& L = *ctx.light;
  for (const ProjTri& pt : tris) {
    const float miny = std::min({pt.y[0], pt.y[1], pt.y[2]});
    const float maxy = std::max({pt.y[0], pt.y[1], pt.y[2]});
    int y0 = std::max(y_begin, static_cast<int>(std::floor(miny)));
    int y1 = std::min(y_end - 1, static_cast<int>(std::ceil(maxy)));
    if (y0 > y1) {
      continue;
    }
    const int x0 = std::max(0, static_cast<int>(std::floor(std::min({pt.x[0], pt.x[1], pt.x[2]}))));
    const int x1 = std::min(w - 1, static_cast<int>(std::ceil(std::max({pt.x[0], pt.x[1], pt.x[2]}))));
    if (x0 > x1) {
      continue;
    }
    const float area = (pt.x[1] - pt.x[0]) * (pt.y[2] - pt.y[0]) -
                       (pt.y[1] - pt.y[0]) * (pt.x[2] - pt.x[0]);
    if (std::fabs(area) < 1e-6f) {
      continue;
    }
    const float inv = 1.f / area;
    const Tri& t = *pt.tri;
    const bool emissive = t.mat == Mat::Emissive;
    for (int y = y0; y <= y1; ++y) {
      const float py = static_cast<float>(y) + 0.5f;
      for (int x = x0; x <= x1; ++x) {
        const float px = static_cast<float>(x) + 0.5f;
        const float w0 = ((pt.x[1] - px) * (pt.y[2] - py) - (pt.y[1] - py) * (pt.x[2] - px)) * inv;
        const float w1 = ((pt.x[2] - px) * (pt.y[0] - py) - (pt.y[2] - py) * (pt.x[0] - px)) * inv;
        const float w2 = 1.f - w0 - w1;
        if (w0 < -1e-5f || w1 < -1e-5f || w2 < -1e-5f) {
          continue;
        }
        const float z = w0 * pt.z[0] + w1 * pt.z[1] + w2 * pt.z[2];
        const std::size_t idx = static_cast<std::size_t>(y * w + x);
        if (z >= rt.depth[idx]) {
          continue;
        }
        rt.depth[idx] = z;
        const Col base{w0 * t.v[0].c.r + w1 * t.v[1].c.r + w2 * t.v[2].c.r,
                       w0 * t.v[0].c.g + w1 * t.v[1].c.g + w2 * t.v[2].c.g,
                       w0 * t.v[0].c.b + w1 * t.v[1].c.b + w2 * t.v[2].c.b};
        if (emissive) {
          rt.color[idx] = base;
          continue;
        }
        const V3 wp = t.v[0].p * w0 + t.v[1].p * w1 + t.v[2].p * w2;
        V3 n = normalize(t.v[0].n * w0 + t.v[1].n * w1 + t.v[2].n * w2);
        if (pt.flip) {
          n = n * -1.f;
        }
        const Col albedo = material_detail(t.mat, base, wp, wp - t.origin, n);
        n = bump(t.mat, wp, n);
        const float ndl = std::max(0.f, dot(n, L.to_sun));
        const float sh = ndl > 0.f && ctx.shadow != nullptr
                             ? ctx.shadow->lit(wp + n * 0.03f)
                             : (ndl > 0.f ? 1.f : 0.f);
        const float ao = ctx.ao != nullptr ? ctx.ao->at(wp) : 1.f;
        const float sky = 0.55f + 0.45f * n.y;
        const float bounce = std::max(0.f, -n.y) * 0.5f + std::max(0.f, 1.f - std::fabs(n.y)) * 0.25f;
        Col light = L.sky * (sky * ao) + L.bounce * (bounce * ao) +
                    L.sun * (ndl * sh * (0.75f + 0.25f * ao));
        // A little rim light toward the camera keeps vertical faces readable.
        const float rim = std::pow(1.f - std::fabs(dot(n, view_dir)), 3.f) * 0.08f;
        light = light + Col{rim, rim, rim};
        rt.color[idx] = albedo * light;
      }
    }
  }
}

int thread_count(int requested) {
  if (requested > 0) {
    return requested;
  }
  const unsigned hw = std::thread::hardware_concurrency();
  return std::clamp(static_cast<int>(hw == 0 ? 4 : hw), 1, 16);
}

}  // namespace

void render(RenderTarget& rt, const Camera& cam,
            const std::vector<const Mesh*>& meshes, const ShadeContext& ctx,
            int threads) {
  const V3 f = cam.forward();
  std::vector<ProjTri> proj;
  std::size_t total = 0;
  for (const Mesh* m : meshes) {
    total += m->tris.size();
  }
  proj.reserve(total);
  const float w = static_cast<float>(rt.width());
  const float h = static_cast<float>(rt.height());
  for (const Mesh* m : meshes) {
    for (const Tri& t : m->tris) {
      ProjTri p;
      p.tri = &t;
      float minx = 1e30f, maxx = -1e30f, miny = 1e30f, maxy = -1e30f;
      for (int i = 0; i < 3; ++i) {
        const V3 s = cam.project(t.v[i].p);
        p.x[i] = s.x;
        p.y[i] = s.y;
        p.z[i] = s.z;
        minx = std::min(minx, s.x);
        maxx = std::max(maxx, s.x);
        miny = std::min(miny, s.y);
        maxy = std::max(maxy, s.y);
      }
      if (maxx < 0.f || maxy < 0.f || minx >= w || miny >= h) {
        continue;
      }
      const V3 g = cross(t.v[1].p - t.v[0].p, t.v[2].p - t.v[0].p);
      const bool back = dot(g, f) > 0.f;
      if (back && !t.two_sided) {
        continue;
      }
      p.flip = back && t.two_sided;
      proj.push_back(p);
    }
  }
  const int n = thread_count(threads);
  const V3 view_dir = f * -1.f;
  if (n <= 1) {
    raster_band(rt, proj, 0, rt.height(), ctx, view_dir);
    return;
  }
  std::vector<std::thread> pool;
  const int band = (rt.height() + n - 1) / n;
  for (int i = 0; i < n; ++i) {
    const int y0 = i * band;
    const int y1 = std::min(rt.height(), y0 + band);
    if (y0 >= y1) {
      break;
    }
    pool.emplace_back([&, y0, y1] { raster_band(rt, proj, y0, y1, ctx, view_dir); });
  }
  for (auto& t : pool) {
    t.join();
  }
}

void overlay(RenderTarget& rt, const Camera& cam, const Mesh& mesh, float alpha,
             bool additive, float depth_bias) {
  const int w = rt.width();
  const int h = rt.height();
  for (const Tri& t : mesh.tris) {
    V3 s[3];
    for (int i = 0; i < 3; ++i) {
      s[i] = cam.project(t.v[i].p);
    }
    const float area = (s[1].x - s[0].x) * (s[2].y - s[0].y) - (s[1].y - s[0].y) * (s[2].x - s[0].x);
    if (std::fabs(area) < 1e-6f) {
      continue;
    }
    const int x0 = std::max(0, static_cast<int>(std::floor(std::min({s[0].x, s[1].x, s[2].x}))));
    const int x1 = std::min(w - 1, static_cast<int>(std::ceil(std::max({s[0].x, s[1].x, s[2].x}))));
    const int y0 = std::max(0, static_cast<int>(std::floor(std::min({s[0].y, s[1].y, s[2].y}))));
    const int y1 = std::min(h - 1, static_cast<int>(std::ceil(std::max({s[0].y, s[1].y, s[2].y}))));
    const float inv = 1.f / area;
    for (int y = y0; y <= y1; ++y) {
      const float py = static_cast<float>(y) + 0.5f;
      for (int x = x0; x <= x1; ++x) {
        const float px = static_cast<float>(x) + 0.5f;
        const float w0 = ((s[1].x - px) * (s[2].y - py) - (s[1].y - py) * (s[2].x - px)) * inv;
        const float w1 = ((s[2].x - px) * (s[0].y - py) - (s[2].y - py) * (s[0].x - px)) * inv;
        const float w2 = 1.f - w0 - w1;
        if (w0 < 0.f || w1 < 0.f || w2 < 0.f) {
          continue;
        }
        const float z = w0 * s[0].z + w1 * s[1].z + w2 * s[2].z;
        const std::size_t idx = static_cast<std::size_t>(y * w + x);
        if (z > rt.depth[idx] + depth_bias) {
          continue;
        }
        const Col c{w0 * t.v[0].c.r + w1 * t.v[1].c.r + w2 * t.v[2].c.r,
                    w0 * t.v[0].c.g + w1 * t.v[1].c.g + w2 * t.v[2].c.g,
                    w0 * t.v[0].c.b + w1 * t.v[1].c.b + w2 * t.v[2].c.b};
        Col& d = rt.color[idx];
        d = additive ? d + c * alpha : mix(d, c, alpha);
      }
    }
  }
}

void planar_shadow(RenderTarget& rt, const Camera& cam, const Mesh& mesh,
                   const Light& light, float strength) {
  const int w = rt.width();
  const int h = rt.height();
  std::vector<std::uint8_t> mask(static_cast<std::size_t>(w * h), 0);
  int mx0 = w, my0 = h, mx1 = -1, my1 = -1;
  const V3 ts = light.to_sun;
  for (const Tri& t : mesh.tris) {
    V3 s[3];
    for (int i = 0; i < 3; ++i) {
      const V3 p = t.v[i].p;
      const V3 g = p - ts * (p.y / std::max(ts.y, 0.05f));
      s[i] = cam.project(V3{g.x, 0.f, g.z});
    }
    const float area = (s[1].x - s[0].x) * (s[2].y - s[0].y) - (s[1].y - s[0].y) * (s[2].x - s[0].x);
    if (std::fabs(area) < 1e-6f) {
      continue;
    }
    const int x0 = std::max(0, static_cast<int>(std::floor(std::min({s[0].x, s[1].x, s[2].x}))));
    const int x1 = std::min(w - 1, static_cast<int>(std::ceil(std::max({s[0].x, s[1].x, s[2].x}))));
    const int y0 = std::max(0, static_cast<int>(std::floor(std::min({s[0].y, s[1].y, s[2].y}))));
    const int y1 = std::min(h - 1, static_cast<int>(std::ceil(std::max({s[0].y, s[1].y, s[2].y}))));
    const float inv = 1.f / area;
    for (int y = y0; y <= y1; ++y) {
      const float py = static_cast<float>(y) + 0.5f;
      for (int x = x0; x <= x1; ++x) {
        const float px = static_cast<float>(x) + 0.5f;
        const float w0 = ((s[1].x - px) * (s[2].y - py) - (s[1].y - py) * (s[2].x - px)) * inv;
        const float w1 = ((s[2].x - px) * (s[0].y - py) - (s[2].y - py) * (s[0].x - px)) * inv;
        if (w0 < 0.f || w1 < 0.f || 1.f - w0 - w1 < 0.f) {
          continue;
        }
        const float z = w0 * s[0].z + w1 * s[1].z + (1.f - w0 - w1) * s[2].z;
        const std::size_t idx = static_cast<std::size_t>(y * w + x);
        // Only on visible ground near y = 0.
        if (std::fabs(z - rt.depth[idx]) > 0.08f) {
          continue;
        }
        mask[idx] = 1;
        mx0 = std::min(mx0, x);
        mx1 = std::max(mx1, x);
        my0 = std::min(my0, y);
        my1 = std::max(my1, y);
      }
    }
  }
  for (int y = std::max(0, my0); y <= my1; ++y) {
    for (int x = std::max(0, mx0); x <= mx1; ++x) {
      const std::size_t idx = static_cast<std::size_t>(y * w + x);
      if (mask[idx] != 0) {
        rt.color[idx] = rt.color[idx] * (1.f - strength);
      }
    }
  }
}

void resolve(const RenderTarget& rt, gsg::draw::Image& out, int dst_x, int dst_y,
             bool vignette) {
  const int w = out.width();
  const int h = out.height();
  auto& bytes = out.bytes();
  const float cx = static_cast<float>(w) * 0.5f;
  const float cy = static_cast<float>(h) * 0.5f;
  const float inv_r2 = 1.f / (cx * cx + cy * cy);
  for (int y = 0; y < h; ++y) {
    const int sy = y + dst_y;
    for (int x = 0; x < w; ++x) {
      const int sx = x + dst_x;
      Col c{0.05f, 0.06f, 0.08f};
      if (sx >= 0 && sy >= 0 && sx < rt.width() && sy < rt.height()) {
        c = rt.color[static_cast<std::size_t>(sy * rt.width() + sx)];
      }
      // Soft shoulder tone curve, a touch of warmth and contrast.
      auto tone = [](float v) {
        v = std::max(0.f, v);
        v = v * (1.f + v / 2.6f) / (1.f + v);
        v = v * v * (3.f - 2.f * v) * 0.5f + v * 0.5f;
        return std::min(1.f, v * 1.12f);
      };
      float r = tone(c.r * 1.02f);
      float g = tone(c.g);
      float b = tone(c.b * 0.96f);
      // Grade toward the reference's dusty, muted palette: pull saturation
      // down and give the shadows a slightly cool lift.
      const float luma = 0.299f * r + 0.587f * g + 0.114f * b;
      const float sat = 0.86f;
      r = luma + (r - luma) * sat;
      g = luma + (g - luma) * sat;
      b = luma + (b - luma) * sat + 0.025f * (1.f - luma);
      if (vignette) {
        const float dx = static_cast<float>(x) - cx;
        const float dy = static_cast<float>(y) - cy;
        const float v = 1.f - 0.28f * (dx * dx + dy * dy) * inv_r2;
        r *= v;
        g *= v;
        b *= v;
      }
      const std::size_t i = static_cast<std::size_t>(y * w + x) * 4u;
      bytes[i] = static_cast<std::uint8_t>(std::clamp(r, 0.f, 1.f) * 255.f + 0.5f);
      bytes[i + 1] = static_cast<std::uint8_t>(std::clamp(g, 0.f, 1.f) * 255.f + 0.5f);
      bytes[i + 2] = static_cast<std::uint8_t>(std::clamp(b, 0.f, 1.f) * 255.f + 0.5f);
      bytes[i + 3] = 255;
    }
  }
}

}  // namespace gsg::tactical::gfx
