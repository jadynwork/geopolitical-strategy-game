#include "gsg/render/battle_gpu.hpp"

#include <d3dcompiler.h>

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <stdexcept>
#include <vector>

#pragma comment(lib, "d3dcompiler.lib")

namespace gsg::render {
namespace {

using gsg::tactical::GpuDraw;
using gsg::tactical::GpuFrame;
using gsg::tactical::GpuPass;
using gsg::tactical::GpuStaticScene;
using gsg::tactical::GpuVertex;

// The shading is a port of src/tactical/src/raster.cpp (material_detail,
// bump, raster_band and resolve); keep the two in step. Material numbers are
// gfx::Mat values.
constexpr const char* k_hlsl = R"HLSL(
cbuffer FrameCB : register(b0) {
  row_major float4x4 viewProj;
  row_major float4x4 sunViewProj;
  float4 toSun;       // xyz, w: shadow compare bias (shadow depth units)
  float4 sunCol;
  float4 skyCol;
  float4 bounceCol;
  float4 viewFwd;     // camera forward (into the scene), w: 1 / depth range
  float4 aoMap;       // origin x, origin z, texels per unit, 0
  float4 aoSize;      // width, height, 1 / width, 1 / height
  float4 screen;      // width, height, 1 / width, 1 / height
  float4 misc;        // x: outline strength, y: shadow texel size
};

cbuffer DrawCB : register(b1) {
  float4 drawParams;  // x: alpha, y: depth bias (world units), z: lift, w: 1 for outlined units
};

Texture2D<float> shadowTex : register(t0);
Texture2D<float> aoTex : register(t1);
Texture2D<float4> sceneTex : register(t2);
Texture2D<float4> uiTex : register(t3);
SamplerComparisonState shadowSamp : register(s0);
SamplerState linearSamp : register(s1);

struct VSIn {
  float3 pos : POSITION;
  float3 nrm : NORMAL;
  float3 col : COLOR;
  float3 org : TEXCOORD0;
  float3 face : TEXCOORD1;
  uint2 mf : TEXCOORD2;
};

struct VSOut {
  float4 pos : SV_Position;
  float3 wp : TEXCOORD0;
  float3 nrm : NORMAL;
  float3 col : COLOR;
  nointerpolation float3 org : TEXCOORD1;
  nointerpolation float3 face : TEXCOORD2;
  nointerpolation uint2 mf : TEXCOORD3;
};

VSOut VSMain(VSIn v) {
  VSOut o;
  o.pos = mul(float4(v.pos, 1.0), viewProj);
  // Overlays test against the scene depth with a bias toward the camera.
  o.pos.z -= drawParams.y * viewFwd.w;
  o.wp = v.pos;
  o.nrm = v.nrm;
  o.col = v.col;
  o.org = v.org;
  o.face = v.face;
  o.mf = v.mf;
  return o;
}

float4 VSShadow(float3 pos : POSITION) : SV_Position {
  return mul(float4(pos, 1.0), sunViewProj);
}

// --- noise (same integer hash as the CPU) -----------------------------------

float hash2(int x, int y) {
  uint h = uint(x) * 374761393u + uint(y) * 668265263u;
  h = (h ^ (h >> 13)) * 1274126177u;
  h ^= h >> 16;
  return float(h & 0xFFFFFFu) / 16777215.0;
}

float noise2(float x, float y) {
  float fx = floor(x);
  float fy = floor(y);
  int ix = int(fx);
  int iy = int(fy);
  float tx = x - fx;
  float ty = y - fy;
  tx = tx * tx * (3.0 - 2.0 * tx);
  ty = ty * ty * (3.0 - 2.0 * ty);
  float a = hash2(ix, iy);
  float b = hash2(ix + 1, iy);
  float c = hash2(ix, iy + 1);
  float d = hash2(ix + 1, iy + 1);
  return a + (b - a) * tx + (c - a) * ty + (a - b - c + d) * tx * ty;
}

float fbm2(float x, float y, int octaves) {
  float sum = 0.0;
  float amp = 0.5;
  float norm = 0.0;
  [loop] for (int i = 0; i < octaves; ++i) {
    sum += noise2(x, y) * amp;
    norm += amp;
    x = x * 2.03 + 17.1;
    y = y * 2.03 + 9.7;
    amp *= 0.5;
  }
  return sum / norm;
}

float3 rgb8(float r, float g, float b) { return float3(r, g, b) / 255.0; }

// --- materials -----------------------------------------------------------------

float3 material_detail(uint mat, float3 base, float3 wp, float3 lp, float3 n) {
  if (mat == 1u) {  // Sand
    float big = fbm2(wp.x * 0.35, wp.z * 0.35, 3);
    float mid = fbm2(wp.x * 2.1, wp.z * 2.1, 2);
    float fine = hash2(int(wp.x * 38.0), int(wp.z * 38.0));
    float3 c = lerp(base, base * float3(1.06, 1.03, 0.97), big);
    c = c * (0.9 + 0.16 * mid);
    if (fine > 0.93) {
      c = c * 0.78;
    } else if (fine < 0.05) {
      c = c * 1.12;
    }
    float patch = fbm2(wp.x * 0.9 + 40.0, wp.z * 0.9, 2);
    if (patch > 0.66) {
      c = lerp(c, c * float3(0.86, 0.82, 0.78), min(1.0, (patch - 0.66) * 4.0));
    }
    float grain = hash2(int(wp.x * 90.0), int(wp.z * 90.0));
    c = c * (0.95 + 0.1 * grain);
    float ripple = sin((wp.x * 0.8 + wp.z * 0.6) * 9.0 + mid * 6.0);
    c = c * (0.985 + 0.03 * ripple * big);
    return c;
  }
  if (mat == 2u) {  // Road
    float mid = fbm2(wp.x * 1.6, wp.z * 1.6, 3);
    float fine = hash2(int(wp.x * 30.0), int(wp.z * 30.0));
    float3 c = base * (0.86 + 0.24 * mid);
    if (fine > 0.9) {
      c = c * 0.85;
    }
    float packed = fbm2(wp.x * 0.7 + 5.0, wp.z * 0.7 - 9.0, 2);
    c = c * (0.92 + 0.12 * packed);
    return c;
  }
  if (mat == 3u || mat == 4u) {  // MudBrick, Plaster
    float u = abs(n.x) > abs(n.z) ? wp.z : wp.x;
    float v = wp.y;
    float streak = fbm2(u * 5.0, v * 0.7, 2);
    float blotch = fbm2(u * 1.3 + wp.y * 0.4, v * 1.3 + 3.0, 3);
    float3 c = base * (0.88 + 0.18 * streak);
    if (abs(n.y) < 0.5) {
      if (mat == 3u && blotch > 0.56) {
        float row = floor(v / 0.075);
        float off = fmod(row, 2.0) * 0.08;
        float bu = fmod(u + off + 100.0, 0.16);
        float bv = fmod(v + 100.0, 0.075);
        bool mortar = bu < 0.012 || bv < 0.010;
        float3 brick = base * float3(0.92, 0.82, 0.72) *
                       (0.85 + 0.2 * hash2(int(row), int((u + off) / 0.16)));
        c = mortar ? base * 0.78 : brick;
      }
      float base_dirt = saturate(1.0 - wp.y / 0.35);
      c = lerp(c, c * float3(0.8, 0.74, 0.66), base_dirt * 0.7);
    } else {
      c = c * (0.92 + 0.12 * fbm2(wp.x * 3.0, wp.z * 3.0, 2));
    }
    return c;
  }
  if (mat == 5u) {  // Sandbag
    float f = fbm2(lp.x * 22.0 + lp.y * 9.0, lp.z * 22.0 + lp.y * 7.0, 2);
    return base * (0.84 + 0.26 * f);
  }
  if (mat == 6u || mat == 7u) {  // Metal, MetalZ
    float axis = mat == 6u ? wp.x : wp.z;
    float rib = sin(axis * 6.2831853 * 7.0);
    bool vertical = abs(n.y) < 0.5;
    float3 c = base * (vertical ? (0.9 + 0.1 * rib) : 1.0);
    float rust = fbm2(wp.x * 2.5 + wp.y, wp.z * 2.5 + wp.y * 2.0, 3);
    if (rust > 0.58) {
      c = lerp(c, rgb8(120, 70, 40), min(0.7, (rust - 0.58) * 3.0));
    }
    return c;
  }
  if (mat == 8u) {  // Paint
    float f = fbm2(lp.x * 4.0 + lp.y * 2.0, lp.z * 4.0, 2);
    float dust = clamp(0.5 - lp.y * 0.8, 0.0, 0.5);
    float3 c = base * (0.9 + 0.16 * f);
    return lerp(c, rgb8(170, 140, 100), dust);
  }
  if (mat == 10u) {  // Camo
    float f = fbm2(lp.x * 9.0 + lp.y * 5.0, lp.z * 9.0 - lp.y * 4.0, 2);
    float g = fbm2(lp.x * 13.0 - lp.z * 6.0 + 7.0, lp.y * 11.0 + 3.0, 2);
    if (f < 0.4) {
      return base * float3(0.72, 0.62, 0.52);
    }
    if (g < 0.36) {
      return base * float3(0.68, 0.74, 0.56);
    }
    return f > 0.62 ? base * float3(1.2, 1.16, 1.04) : base;
  }
  if (mat == 9u) {  // Cloth
    float f = hash2(int(lp.x * 60.0 + lp.y * 40.0), int(lp.z * 60.0));
    return base * (0.93 + 0.1 * f);
  }
  if (mat == 12u) {  // Foliage
    float f = fbm2(wp.x * 7.0, wp.z * 7.0 + wp.y * 3.0, 2);
    return base * (0.75 + 0.45 * f);
  }
  if (mat == 13u) {  // Wood
    float u = abs(n.x) > abs(n.z) ? wp.z : wp.x;
    float grain = sin((u + wp.y * 0.1) * 90.0 + fbm2(u * 3.0, wp.y * 30.0, 2) * 6.0);
    float plank = fmod(wp.y + 100.0, 0.12) < 0.008 ? 0.7 : 1.0;
    return base * ((0.9 + 0.08 * grain) * plank);
  }
  if (mat == 14u || mat == 16u) {  // Concrete, Rock
    float f = fbm2(wp.x * 3.0 + wp.y * 2.0, wp.z * 3.0 - wp.y, 3);
    float fine = hash2(int(wp.x * 50.0 + wp.y * 31.0), int(wp.z * 50.0));
    return base * (0.8 + 0.3 * f + 0.06 * fine);
  }
  if (mat == 18u) {  // Brick
    if (abs(n.y) >= 0.5) {
      return base * (0.9 + 0.15 * fbm2(wp.x * 6.0, wp.z * 6.0, 2));
    }
    float u = abs(n.x) > abs(n.z) ? wp.z : wp.x;
    float v = wp.y;
    float row = floor(v / 0.06);
    float off = fmod(row, 2.0) * 0.065;
    float bu = fmod(u + off + 100.0, 0.13);
    float bv = fmod(v + 100.0, 0.06);
    float brick = hash2(int((u + off) / 0.13 + 500.0), int(row + 500.0));
    float3 c = base * (0.82 + 0.3 * brick);
    if (bu < 0.012 || bv < 0.01) {
      c = rgb8(150, 140, 128) * 0.9;
    }
    float grime = fbm2(u * 0.9 + 3.0, v * 1.4, 3);
    c = c * (0.78 + 0.28 * grime) * (0.85 + 0.15 * min(1.0, v * 0.8));
    return c;
  }
  if (mat == 19u) {  // Snow
    float f = fbm2(wp.x * 1.3, wp.z * 1.3, 3);
    float fine = hash2(int(wp.x * 60.0), int(wp.z * 60.0));
    float3 c = base * (0.93 + 0.07 * f + 0.03 * fine);
    float drift = fbm2(wp.x * 0.9 + wp.z * 0.35, wp.z * 3.2 - wp.x * 0.4, 3);
    c = lerp(c, c * float3(0.82, 0.88, 1.0), clamp((0.45 - drift) * 2.2, 0.0, 0.45));
    float trod = fbm2(wp.x * 0.6 - 4.0, wp.z * 0.6 + 8.0, 3);
    c = lerp(c, c * float3(0.8, 0.8, 0.82), clamp((trod - 0.62) * 3.0, 0.0, 0.4));
    return c;
  }
  if (mat == 20u) {  // Water
    float f = fbm2(wp.x * 1.5 + wp.z * 0.3, wp.z * 4.0, 3);
    float glint = fbm2(wp.x * 9.0, wp.z * 3.0, 2);
    float3 c = base * (0.85 + 0.25 * f);
    if (glint > 0.72) {
      c = lerp(c, rgb8(220, 235, 240), (glint - 0.72) * 2.0);
    }
    return c;
  }
  if (mat == 21u) {  // Grass
    float big = fbm2(wp.x * 0.45 + 17.0, wp.z * 0.45, 3);
    float mid = fbm2(wp.x * 2.3, wp.z * 2.3, 2);
    float blade = hash2(int(wp.x * 70.0), int(wp.z * 70.0));
    float3 c = base * (0.76 + 0.42 * mid) * (0.84 + 0.3 * blade);
    float3 dry = base * float3(1.25, 1.12, 0.85);
    c = lerp(c, dry, clamp((big - 0.55) * 2.5, 0.0, 0.6));
    float clump = fbm2(wp.x * 6.5 + 3.0, wp.z * 6.5 - 9.0, 2);
    c = lerp(c, base * float3(0.62, 0.78, 0.6), clamp((clump - 0.55) * 3.0, 0.0, 0.55));
    float streak = fbm2(wp.x * 14.0, wp.z * 3.5, 2);
    c = lerp(c, dry * 1.08, clamp((streak - 0.68) * 4.0, 0.0, 0.35));
    return c;
  }
  if (mat == 22u) {  // Thatch
    float u = abs(n.x) > abs(n.z) ? wp.z : wp.x;
    float strand = hash2(int(u * 90.0), int(wp.y * 12.0));
    return base * (0.8 + 0.3 * strand);
  }
  return base;
}

float ground_height(float x, float z) {
  return fbm2(x * 3.2, z * 3.2, 2) * 0.5 + noise2(x * 14.0, z * 14.0) * 0.18;
}

float wall_height(float a, float b) { return fbm2(a * 9.0, b * 9.0, 2); }

float3 bump(uint mat, float3 wp, float3 n) {
  if (mat == 1u || mat == 2u || mat == 21u || mat == 19u) {
    float e = 0.02;
    float h0 = ground_height(wp.x, wp.z);
    float sx = (ground_height(wp.x + e, wp.z) - h0) / e;
    float sz = (ground_height(wp.x, wp.z + e) - h0) / e;
    float k = mat == 2u ? 0.06 : (mat == 19u ? 0.05 : 0.09);
    return normalize(float3(n.x - sx * k, n.y, n.z - sz * k));
  }
  if ((mat == 3u || mat == 4u || mat == 18u) && abs(n.y) < 0.5) {
    bool alongZ = abs(n.x) > abs(n.z);
    float u = alongZ ? wp.z : wp.x;
    float e = 0.01;
    float h0 = wall_height(u, wp.y);
    float du = (wall_height(u + e, wp.y) - h0) / e * 0.03;
    float dv = (wall_height(u, wp.y + e) - h0) / e * 0.03;
    float3 t = alongZ ? float3(0, 0, 1) : float3(1, 0, 0);
    return normalize(n - t * du - float3(0, 1, 0) * dv);
  }
  return n;
}

// --- light -------------------------------------------------------------------

float sun_visible(float3 p) {
  float4 s = mul(float4(p, 1.0), sunViewProj);
  float2 uv = float2(s.x * 0.5 + 0.5, 0.5 - s.y * 0.5);
  float ref = s.z - toSun.w;
  // 3x3 grid of bilinear comparisons: a soft edge about two texels wide.
  float sum = 0.0;
  float t = misc.y;
  [unroll] for (int j = -1; j <= 1; ++j) {
    [unroll] for (int i = -1; i <= 1; ++i) {
      sum += shadowTex.SampleCmpLevelZero(shadowSamp, uv + float2(i, j) * t, ref);
    }
  }
  return sum / 9.0;
}

float ambient_occlusion(float3 p) {
  float2 uv = float2((p.x - aoMap.x) * aoMap.z * aoSize.z,
                     (p.z - aoMap.y) * aoMap.z * aoSize.w);
  float ground_ao = aoTex.SampleLevel(linearSamp, uv, 0);
  float fade = saturate(p.y / 0.9);
  return ground_ao + (1.0 - ground_ao) * fade * 0.85;
}

float4 PSLit(VSOut i) : SV_Target {
  bool back = dot(i.face, viewFwd.xyz) > 0.0;
  bool twoSided = (i.mf.y & 1u) != 0u;
  if (back && !twoSided) {
    discard;
  }
  float mask = drawParams.w;
  float3 base = i.col;
  uint mat = i.mf.x;
  if (mat == 17u) {  // Emissive
    return float4(base * (mask > 0.5 ? drawParams.z : 1.0), mask);
  }
  float3 n = normalize(i.nrm);
  if (back) {
    n = -n;
  }
  float3 albedo = material_detail(mat, base, i.wp, i.wp - i.org, n);
  n = bump(mat, i.wp, n);
  float ndl = max(0.0, dot(n, toSun.xyz));
  float sh = ndl > 0.0 ? sun_visible(i.wp + n * 0.03) : 0.0;
  float ao = ambient_occlusion(i.wp);
  float sky = 0.55 + 0.45 * n.y;
  float bounce = max(0.0, -n.y) * 0.5 + max(0.0, 1.0 - abs(n.y)) * 0.25;
  float3 light = skyCol.rgb * (sky * ao) + bounceCol.rgb * (bounce * ao) +
                 sunCol.rgb * (ndl * sh * (0.75 + 0.25 * ao));
  float rim = pow(1.0 - abs(dot(n, -viewFwd.xyz)), 3.0) * 0.08;
  float3 c = albedo * (light + rim);
  if (mask > 0.5) {
    c *= drawParams.z;  // lift units off busy ground
  }
  return float4(c, mask);
}

float4 PSOverlay(VSOut i) : SV_Target {
  return float4(i.col, drawParams.x);
}

// --- full-screen passes ----------------------------------------------------------

float4 VSFull(uint id : SV_VertexID) : SV_Position {
  float2 uv = float2((id << 1) & 2, id & 2);
  return float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
}

float tone(float v) {
  v = max(0.0, v);
  v = v * (1.0 + v / 2.6) / (1.0 + v);
  v = v * v * (3.0 - 2.0 * v) * 0.5 + v * 0.5;
  return min(1.0, v * 1.12);
}

float4 PSResolve(float4 pos : SV_Position) : SV_Target {
  int2 p = int2(pos.xy);
  int2 hi = int2(screen.xy) - 1;
  float4 s = sceneTex.Load(int3(p, 0));
  float3 c = s.rgb;
  if (s.a < 0.5 && misc.x > 0.0) {
    // Dark outline just outside units (the CPU path's draw_lit_outlined).
    float nb = 0.0;
    nb += sceneTex.Load(int3(clamp(p + int2(-1, 0), 0, hi), 0)).a > 0.5 ? 1.0 : 0.0;
    nb += sceneTex.Load(int3(clamp(p + int2(1, 0), 0, hi), 0)).a > 0.5 ? 1.0 : 0.0;
    nb += sceneTex.Load(int3(clamp(p + int2(0, -1), 0, hi), 0)).a > 0.5 ? 1.0 : 0.0;
    nb += sceneTex.Load(int3(clamp(p + int2(0, 1), 0, hi), 0)).a > 0.5 ? 1.0 : 0.0;
    if (nb > 0.0) {
      c = lerp(c, rgb8(14, 18, 16), misc.x * min(1.0, 0.5 + 0.25 * nb));
    }
  }
  float r = tone(c.r * 1.02);
  float g = tone(c.g);
  float b = tone(c.b * 0.96);
  float luma = 0.299 * r + 0.587 * g + 0.114 * b;
  r = luma + (r - luma) * 0.86;
  g = luma + (g - luma) * 0.86;
  b = luma + (b - luma) * 0.86 + 0.025 * (1.0 - luma);
  float2 cxy = screen.xy * 0.5;
  float2 d = float2(p) - cxy;
  float vig = 1.0 - 0.28 * dot(d, d) / dot(cxy, cxy);
  return float4(saturate(float3(r, g, b) * vig), 1.0);
}

float4 PSUi(float4 pos : SV_Position) : SV_Target {
  return uiTex.Load(int3(int2(pos.xy), 0));
}
)HLSL";

struct FrameCB {
  float view_proj[16];
  float sun_view_proj[16];
  float to_sun[4];
  float sun[4];
  float sky[4];
  float bounce[4];
  float view_fwd[4];
  float ao_map[4];
  float ao_size[4];
  float screen[4];
  float misc[4];
};
static_assert(sizeof(FrameCB) <= 512, "FrameCB fits its 512-byte buffer");

struct V3 {
  float x, y, z;
};
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator*(V3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 cross(V3 a, V3 b) {
  return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
V3 normalize(V3 a) {
  const float l = std::sqrt(dot(a, a));
  return l > 0.f ? a * (1.f / l) : a;
}
V3 v3(const float* p) { return {p[0], p[1], p[2]}; }

// Row-vector matrix (clip = [p 1] * M) whose x, y, z outputs are affine
// functions a . p + b of the world position, w = 1.
void affine(float* m, V3 ax, float bx, V3 ay, float by, V3 az, float bz) {
  const float rows[16] = {ax.x, ay.x, az.x, 0.f,  //
                          ax.y, ay.y, az.y, 0.f,  //
                          ax.z, ay.z, az.z, 0.f,  //
                          bx,   by,   bz,   1.f};
  std::memcpy(m, rows, sizeof(rows));
}

void check(HRESULT hr, const char* what) {
  if (FAILED(hr)) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), " (HRESULT 0x%08lX)",
                  static_cast<unsigned long>(static_cast<ULONG>(hr)));
    throw std::runtime_error(std::string("BattleGpu: ") + what + buf);
  }
}

bool compile(const char* entry, const char* target, ID3DBlob** blob, std::string& err) {
  Microsoft::WRL::ComPtr<ID3DBlob> errors;
  const UINT flags =
#if defined(_DEBUG)
      D3DCOMPILE_DEBUG | D3DCOMPILE_SKIP_OPTIMIZATION;
#else
      D3DCOMPILE_OPTIMIZATION_LEVEL3;
#endif
  const HRESULT hr = D3DCompile(k_hlsl, std::strlen(k_hlsl), "battle_gpu.hlsl", nullptr,
                                nullptr, entry, target, flags, 0, blob, &errors);
  if (FAILED(hr)) {
    err = std::string(entry) + ": ";
    if (errors) {
      err.append(static_cast<const char*>(errors->GetBufferPointer()),
                 static_cast<std::size_t>(errors->GetBufferSize()));
    } else {
      err += "D3DCompile failed";
    }
    return false;
  }
  return true;
}

D3D12_RESOURCE_BARRIER transition(ID3D12Resource* r, D3D12_RESOURCE_STATES from,
                                  D3D12_RESOURCE_STATES to) {
  D3D12_RESOURCE_BARRIER b{};
  b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
  b.Transition.pResource = r;
  b.Transition.StateBefore = from;
  b.Transition.StateAfter = to;
  b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
  return b;
}

D3D12_RESOURCE_DESC buffer_desc(UINT64 bytes) {
  D3D12_RESOURCE_DESC d{};
  d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
  d.Width = std::max<UINT64>(bytes, 256);
  d.Height = 1;
  d.DepthOrArraySize = 1;
  d.MipLevels = 1;
  d.SampleDesc.Count = 1;
  d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  return d;
}

D3D12_RESOURCE_DESC tex_desc(int w, int h, DXGI_FORMAT f, D3D12_RESOURCE_FLAGS flags) {
  D3D12_RESOURCE_DESC d{};
  d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
  d.Width = static_cast<UINT64>(std::max(w, 1));
  d.Height = static_cast<UINT>(std::max(h, 1));
  d.DepthOrArraySize = 1;
  d.MipLevels = 1;
  d.Format = f;
  d.SampleDesc.Count = 1;
  d.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
  d.Flags = flags;
  return d;
}

Microsoft::WRL::ComPtr<ID3D12Resource> committed(ID3D12Device* device, D3D12_HEAP_TYPE heap,
                                                 const D3D12_RESOURCE_DESC& desc,
                                                 D3D12_RESOURCE_STATES state,
                                                 const D3D12_CLEAR_VALUE* clear,
                                                 const char* what) {
  D3D12_HEAP_PROPERTIES hp{};
  hp.Type = heap;
  Microsoft::WRL::ComPtr<ID3D12Resource> r;
  check(device->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &desc, state, clear,
                                        IID_PPV_ARGS(&r)),
        what);
  return r;
}

constexpr DXGI_FORMAT k_hdr_format = DXGI_FORMAT_R16G16B16A16_FLOAT;
constexpr DXGI_FORMAT k_out_format = DXGI_FORMAT_R8G8B8A8_UNORM;

}  // namespace

BattleGpu::~BattleGpu() {
  for (Slot& s : slots_) {
    if (s.cb && s.cb_mapped) s.cb->Unmap(0, nullptr);
    if (s.vb && s.vb_mapped) s.vb->Unmap(0, nullptr);
    if (s.ui_upload && s.ui_mapped) s.ui_upload->Unmap(0, nullptr);
  }
}

bool BattleGpu::try_init(ID3D12Device* device) {
  ready_ = false;
  if (!device) {
    last_error_ = "no device";
    return false;
  }
  try {
    if (!create_root_signature(device) || !create_psos(device)) {
      return false;
    }
    D3D12_DESCRIPTOR_HEAP_DESC srv{};
    srv.NumDescriptors = 4;
    srv.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    srv.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    check(device->CreateDescriptorHeap(&srv, IID_PPV_ARGS(&srv_heap_)), "SRV heap");
    srv_stride_ = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    D3D12_DESCRIPTOR_HEAP_DESC rtv{};
    rtv.NumDescriptors = 1;
    rtv.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    check(device->CreateDescriptorHeap(&rtv, IID_PPV_ARGS(&rtv_heap_)), "RTV heap");
    D3D12_DESCRIPTOR_HEAP_DESC dsv{};
    dsv.NumDescriptors = 2;
    dsv.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
    check(device->CreateDescriptorHeap(&dsv, IID_PPV_ARGS(&dsv_heap_)), "DSV heap");
    dsv_stride_ = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
    // Null views until the real resources exist.
    for (int i = 0; i < 4; ++i) {
      write_srv(device, i, nullptr, i < 2 ? DXGI_FORMAT_R32_FLOAT : k_hdr_format);
    }
    for (Slot& s : slots_) {
      s.cb = committed(device, D3D12_HEAP_TYPE_UPLOAD, buffer_desc(512),
                       D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, "constant buffer");
      check(s.cb->Map(0, nullptr, &s.cb_mapped), "map constant buffer");
    }
    if (!ensure_shadow_map(device)) {
      return false;
    }
  } catch (const std::exception& e) {
    last_error_ = e.what();
    return false;
  }
  ready_ = true;
  return true;
}

bool BattleGpu::create_root_signature(ID3D12Device* device) {
  D3D12_DESCRIPTOR_RANGE range{};
  range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
  range.NumDescriptors = 4;
  range.BaseShaderRegister = 0;

  D3D12_ROOT_PARAMETER params[3]{};
  params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
  params[0].Descriptor.ShaderRegister = 0;
  params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
  params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
  params[1].Constants.ShaderRegister = 1;
  params[1].Constants.Num32BitValues = 4;
  params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
  params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
  params[2].DescriptorTable.NumDescriptorRanges = 1;
  params[2].DescriptorTable.pDescriptorRanges = &range;
  params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

  D3D12_STATIC_SAMPLER_DESC samplers[2]{};
  // Shadow compare: outside the map counts as lit (white border = depth 1).
  samplers[0].Filter = D3D12_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
  samplers[0].AddressU = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
  samplers[0].AddressV = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
  samplers[0].AddressW = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
  samplers[0].ComparisonFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
  samplers[0].BorderColor = D3D12_STATIC_BORDER_COLOR_OPAQUE_WHITE;
  samplers[0].MaxLOD = D3D12_FLOAT32_MAX;
  samplers[0].ShaderRegister = 0;
  samplers[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
  samplers[1].Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
  samplers[1].AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
  samplers[1].AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
  samplers[1].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
  samplers[1].MaxLOD = D3D12_FLOAT32_MAX;
  samplers[1].ShaderRegister = 1;
  samplers[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

  D3D12_ROOT_SIGNATURE_DESC desc{};
  desc.NumParameters = 3;
  desc.pParameters = params;
  desc.NumStaticSamplers = 2;
  desc.pStaticSamplers = samplers;
  desc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

  ComPtr<ID3DBlob> sig;
  ComPtr<ID3DBlob> err;
  if (FAILED(D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1, &sig, &err))) {
    last_error_ = err ? std::string(static_cast<const char*>(err->GetBufferPointer()),
                                    err->GetBufferSize())
                      : "root signature";
    return false;
  }
  if (FAILED(device->CreateRootSignature(0, sig->GetBufferPointer(), sig->GetBufferSize(),
                                         IID_PPV_ARGS(&root_)))) {
    last_error_ = "CreateRootSignature";
    return false;
  }
  return true;
}

bool BattleGpu::create_psos(ID3D12Device* device) {
  ComPtr<ID3DBlob> vs_main, vs_shadow, vs_full, ps_lit, ps_overlay, ps_resolve, ps_ui;
  if (!compile("VSMain", "vs_5_0", &vs_main, last_error_) ||
      !compile("VSShadow", "vs_5_0", &vs_shadow, last_error_) ||
      !compile("VSFull", "vs_5_0", &vs_full, last_error_) ||
      !compile("PSLit", "ps_5_0", &ps_lit, last_error_) ||
      !compile("PSOverlay", "ps_5_0", &ps_overlay, last_error_) ||
      !compile("PSResolve", "ps_5_0", &ps_resolve, last_error_) ||
      !compile("PSUi", "ps_5_0", &ps_ui, last_error_)) {
    return false;
  }

  const D3D12_INPUT_ELEMENT_DESC layout[] = {
      {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(GpuVertex, pos),
       D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
      {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(GpuVertex, normal),
       D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
      {"COLOR", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(GpuVertex, color),
       D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
      {"TEXCOORD", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(GpuVertex, origin),
       D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
      {"TEXCOORD", 1, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(GpuVertex, face),
       D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
      {"TEXCOORD", 2, DXGI_FORMAT_R32G32_UINT, 0, offsetof(GpuVertex, material),
       D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
  };

  auto base = [&]() {
    D3D12_GRAPHICS_PIPELINE_STATE_DESC d{};
    d.pRootSignature = root_.Get();
    d.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    d.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    d.RasterizerState.DepthClipEnable = TRUE;
    d.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    d.SampleMask = UINT_MAX;
    d.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    d.SampleDesc.Count = 1;
    return d;
  };
  auto make = [&](const D3D12_GRAPHICS_PIPELINE_STATE_DESC& d, ComPtr<ID3D12PipelineState>& out,
                  const char* name) {
    if (FAILED(device->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(&out)))) {
      last_error_ = std::string("PSO ") + name;
      return false;
    }
    return true;
  };

  // Shadow map: depth only, every caster from both sides.
  {
    auto d = base();
    d.VS = {vs_shadow->GetBufferPointer(), vs_shadow->GetBufferSize()};
    d.InputLayout = {layout, static_cast<UINT>(std::size(layout))};
    d.RasterizerState.SlopeScaledDepthBias = 1.5f;
    d.DepthStencilState.DepthEnable = TRUE;
    d.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
    d.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS;
    d.NumRenderTargets = 0;
    d.DSVFormat = DXGI_FORMAT_D32_FLOAT;
    if (!make(d, pso_shadow_, "shadow")) return false;
  }
  // Lit geometry into the HDR target; alpha marks unit pixels for outlines.
  {
    auto d = base();
    d.VS = {vs_main->GetBufferPointer(), vs_main->GetBufferSize()};
    d.PS = {ps_lit->GetBufferPointer(), ps_lit->GetBufferSize()};
    d.InputLayout = {layout, static_cast<UINT>(std::size(layout))};
    d.DepthStencilState.DepthEnable = TRUE;
    d.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
    d.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS;
    d.NumRenderTargets = 1;
    d.RTVFormats[0] = k_hdr_format;
    d.DSVFormat = DXGI_FORMAT_D32_FLOAT;
    if (!make(d, pso_lit_, "lit")) return false;
  }
  // Ground overlays: unlit, blended, depth tested with a bias, no depth write,
  // and the unit mask in alpha left alone.
  for (int additive = 0; additive < 2; ++additive) {
    auto d = base();
    d.VS = {vs_main->GetBufferPointer(), vs_main->GetBufferSize()};
    d.PS = {ps_overlay->GetBufferPointer(), ps_overlay->GetBufferSize()};
    d.InputLayout = {layout, static_cast<UINT>(std::size(layout))};
    auto& rt = d.BlendState.RenderTarget[0];
    rt.BlendEnable = TRUE;
    rt.SrcBlend = D3D12_BLEND_SRC_ALPHA;
    rt.DestBlend = additive ? D3D12_BLEND_ONE : D3D12_BLEND_INV_SRC_ALPHA;
    rt.BlendOp = D3D12_BLEND_OP_ADD;
    rt.SrcBlendAlpha = D3D12_BLEND_ZERO;
    rt.DestBlendAlpha = D3D12_BLEND_ONE;
    rt.BlendOpAlpha = D3D12_BLEND_OP_ADD;
    rt.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_RED | D3D12_COLOR_WRITE_ENABLE_GREEN |
                               D3D12_COLOR_WRITE_ENABLE_BLUE;
    d.DepthStencilState.DepthEnable = TRUE;
    d.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
    d.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
    d.NumRenderTargets = 1;
    d.RTVFormats[0] = k_hdr_format;
    d.DSVFormat = DXGI_FORMAT_D32_FLOAT;
    if (!make(d, additive ? pso_additive_ : pso_overlay_, "overlay")) return false;
  }
  // Tone map + outlines into the output.
  {
    auto d = base();
    d.VS = {vs_full->GetBufferPointer(), vs_full->GetBufferSize()};
    d.PS = {ps_resolve->GetBufferPointer(), ps_resolve->GetBufferSize()};
    d.NumRenderTargets = 1;
    d.RTVFormats[0] = k_out_format;
    if (!make(d, pso_resolve_, "resolve")) return false;
  }
  // HUD, premultiplied alpha.
  {
    auto d = base();
    d.VS = {vs_full->GetBufferPointer(), vs_full->GetBufferSize()};
    d.PS = {ps_ui->GetBufferPointer(), ps_ui->GetBufferSize()};
    auto& rt = d.BlendState.RenderTarget[0];
    rt.BlendEnable = TRUE;
    rt.SrcBlend = D3D12_BLEND_ONE;
    rt.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
    rt.BlendOp = D3D12_BLEND_OP_ADD;
    rt.SrcBlendAlpha = D3D12_BLEND_ONE;
    rt.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
    rt.BlendOpAlpha = D3D12_BLEND_OP_ADD;
    d.NumRenderTargets = 1;
    d.RTVFormats[0] = k_out_format;
    if (!make(d, pso_ui_, "ui")) return false;
  }
  return true;
}

void BattleGpu::write_srv(ID3D12Device* device, int index, ID3D12Resource* resource,
                          DXGI_FORMAT format) {
  D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
  srv.Format = format;
  srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
  srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
  srv.Texture2D.MipLevels = 1;
  D3D12_CPU_DESCRIPTOR_HANDLE h = srv_heap_->GetCPUDescriptorHandleForHeapStart();
  h.ptr += static_cast<SIZE_T>(index) * srv_stride_;
  device->CreateShaderResourceView(resource, &srv, h);
}

bool BattleGpu::ensure_shadow_map(ID3D12Device* device) {
  if (shadow_tex_) {
    return true;
  }
  D3D12_CLEAR_VALUE clear{};
  clear.Format = DXGI_FORMAT_D32_FLOAT;
  clear.DepthStencil.Depth = 1.f;
  shadow_tex_ = committed(device, D3D12_HEAP_TYPE_DEFAULT,
                          tex_desc(k_shadow_res, k_shadow_res, DXGI_FORMAT_R32_TYPELESS,
                                   D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL),
                          D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, &clear, "shadow map");
  D3D12_DEPTH_STENCIL_VIEW_DESC dv{};
  dv.Format = DXGI_FORMAT_D32_FLOAT;
  dv.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
  D3D12_CPU_DESCRIPTOR_HANDLE h = dsv_heap_->GetCPUDescriptorHandleForHeapStart();
  h.ptr += dsv_stride_;
  device->CreateDepthStencilView(shadow_tex_.Get(), &dv, h);
  write_srv(device, 0, shadow_tex_.Get(), DXGI_FORMAT_R32_FLOAT);
  return true;
}

void BattleGpu::ensure_size(ID3D12Device* device, int width, int height) {
  if (hdr_ && width == width_ && height == height_) {
    return;
  }
  width_ = width;
  height_ = height;
  D3D12_CLEAR_VALUE hc{};
  hc.Format = k_hdr_format;
  hdr_ = committed(device, D3D12_HEAP_TYPE_DEFAULT,
                   tex_desc(width, height, k_hdr_format, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET),
                   D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, &hc, "HDR target");
  device->CreateRenderTargetView(hdr_.Get(), nullptr,
                                 rtv_heap_->GetCPUDescriptorHandleForHeapStart());
  write_srv(device, 2, hdr_.Get(), k_hdr_format);

  D3D12_CLEAR_VALUE dc{};
  dc.Format = DXGI_FORMAT_D32_FLOAT;
  dc.DepthStencil.Depth = 1.f;
  depth_ = committed(device, D3D12_HEAP_TYPE_DEFAULT,
                     tex_desc(width, height, DXGI_FORMAT_D32_FLOAT,
                              D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL),
                     D3D12_RESOURCE_STATE_DEPTH_WRITE, &dc, "depth");
  device->CreateDepthStencilView(depth_.Get(), nullptr,
                                 dsv_heap_->GetCPUDescriptorHandleForHeapStart());

  ui_tex_ = committed(device, D3D12_HEAP_TYPE_DEFAULT,
                      tex_desc(width, height, k_out_format, D3D12_RESOURCE_FLAG_NONE),
                      D3D12_RESOURCE_STATE_COPY_DEST, nullptr, "HUD texture");
  write_srv(device, 3, ui_tex_.Get(), k_out_format);
  UINT64 bytes = 0;
  const auto td = ui_tex_->GetDesc();
  device->GetCopyableFootprints(&td, 0, 1, 0, nullptr, nullptr, nullptr, &bytes);
  for (Slot& s : slots_) {
    if (s.ui_upload && s.ui_mapped) {
      s.ui_upload->Unmap(0, nullptr);
    }
    s.ui_upload = committed(device, D3D12_HEAP_TYPE_UPLOAD, buffer_desc(bytes),
                            D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, "HUD upload");
    check(s.ui_upload->Map(0, nullptr, &s.ui_mapped), "map HUD upload");
  }
}

void BattleGpu::ensure_dynamic(ID3D12Device* device, int slot, std::size_t bytes) {
  Slot& s = slots_[slot];
  if (s.vb && s.vb_capacity >= bytes) {
    return;
  }
  if (s.vb && s.vb_mapped) {
    s.vb->Unmap(0, nullptr);
  }
  s.vb_capacity = std::max<std::size_t>(bytes + bytes / 2, 1u << 20);
  s.vb = committed(device, D3D12_HEAP_TYPE_UPLOAD, buffer_desc(s.vb_capacity),
                   D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, "dynamic vertices");
  check(s.vb->Map(0, nullptr, &s.vb_mapped), "map dynamic vertices");
}

bool BattleGpu::set_scene(ID3D12Device* device, ID3D12GraphicsCommandList* list,
                          const GpuStaticScene& scene) {
  if (!ready_) {
    return false;
  }
  try {
    static_vb_.Reset();
    static_staging_.Reset();
    ao_tex_.Reset();
    ao_staging_.Reset();
    static_count_ = static_cast<UINT>(scene.vertices.size());
    caster_first_ = std::min(scene.caster_first, static_count_);

    const UINT64 vb_bytes = static_cast<UINT64>(scene.vertices.size()) * sizeof(GpuVertex);
    if (vb_bytes > 0) {
      static_staging_ = committed(device, D3D12_HEAP_TYPE_UPLOAD, buffer_desc(vb_bytes),
                                  D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, "scene staging");
      void* p = nullptr;
      check(static_staging_->Map(0, nullptr, &p), "map scene staging");
      std::memcpy(p, scene.vertices.data(), static_cast<std::size_t>(vb_bytes));
      static_staging_->Unmap(0, nullptr);
      static_vb_ = committed(device, D3D12_HEAP_TYPE_DEFAULT, buffer_desc(vb_bytes),
                             D3D12_RESOURCE_STATE_COPY_DEST, nullptr, "scene vertices");
      list->CopyBufferRegion(static_vb_.Get(), 0, static_staging_.Get(), 0, vb_bytes);
      const auto b = transition(static_vb_.Get(), D3D12_RESOURCE_STATE_COPY_DEST,
                                D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);
      list->ResourceBarrier(1, &b);
    }

    // Ambient occlusion field (1x1 white when the scene has none).
    const int aw = scene.ao.empty() ? 1 : std::max(1, scene.ao_width);
    const int ah = scene.ao.empty() ? 1 : std::max(1, scene.ao_height);
    const auto ad = tex_desc(aw, ah, DXGI_FORMAT_R32_FLOAT, D3D12_RESOURCE_FLAG_NONE);
    ao_tex_ = committed(device, D3D12_HEAP_TYPE_DEFAULT, ad, D3D12_RESOURCE_STATE_COPY_DEST,
                        nullptr, "AO texture");
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp{};
    UINT64 total = 0;
    device->GetCopyableFootprints(&ad, 0, 1, 0, &fp, nullptr, nullptr, &total);
    ao_staging_ = committed(device, D3D12_HEAP_TYPE_UPLOAD, buffer_desc(total),
                            D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, "AO staging");
    std::uint8_t* dst = nullptr;
    check(ao_staging_->Map(0, nullptr, reinterpret_cast<void**>(&dst)), "map AO staging");
    const float one = 1.f;
    for (int y = 0; y < ah; ++y) {
      const float* src = scene.ao.empty() ? &one : scene.ao.data() + static_cast<std::size_t>(y) * aw;
      std::memcpy(dst + fp.Offset + static_cast<std::size_t>(y) * fp.Footprint.RowPitch, src,
                  static_cast<std::size_t>(aw) * sizeof(float));
    }
    ao_staging_->Unmap(0, nullptr);
    D3D12_TEXTURE_COPY_LOCATION to{};
    to.pResource = ao_tex_.Get();
    to.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    D3D12_TEXTURE_COPY_LOCATION from{};
    from.pResource = ao_staging_.Get();
    from.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    from.PlacedFootprint = fp;
    list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
    const auto b = transition(ao_tex_.Get(), D3D12_RESOURCE_STATE_COPY_DEST,
                              D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    list->ResourceBarrier(1, &b);
    write_srv(device, 1, ao_tex_.Get(), DXGI_FORMAT_R32_FLOAT);

    info_ = GpuStaticScene{};
    info_.version = scene.version;
    info_.caster_first = scene.caster_first;
    std::memcpy(info_.lo, scene.lo, sizeof(info_.lo));
    std::memcpy(info_.hi, scene.hi, sizeof(info_.hi));
    info_.ao_width = aw;
    info_.ao_height = ah;
    info_.ao_texels_per_unit = scene.ao.empty() ? 1.f : scene.ao_texels_per_unit;
    std::memcpy(info_.ao_origin, scene.ao_origin, sizeof(info_.ao_origin));
    info_.light = scene.light;
    std::memcpy(info_.background, scene.background, sizeof(info_.background));
    scene_version_ = scene.version;
  } catch (const std::exception& e) {
    last_error_ = e.what();
    scene_version_ = 0;
    return false;
  }
  return true;
}

void BattleGpu::release_staging() {
  static_staging_.Reset();
  ao_staging_.Reset();
}

void BattleGpu::record(ID3D12Device* device, ID3D12GraphicsCommandList* list,
                       D3D12_CPU_DESCRIPTOR_HANDLE target, int width, int height,
                       const GpuFrame& frame, const std::uint8_t* ui_rgba, int slot) {
  if (!ready_ || width <= 0 || height <= 0) {
    return;
  }
  slot = std::clamp(slot, 0, k_slots - 1);
  Slot& s = slots_[slot];
  ensure_size(device, width, height);

  // --- constants -------------------------------------------------------------
  const auto& v = frame.view;
  const float cp = std::cos(v.pitch);
  const V3 right{std::cos(v.yaw), 0.f, -std::sin(v.yaw)};
  const V3 fwd{-std::sin(v.yaw) * cp, -std::sin(v.pitch), -std::cos(v.yaw) * cp};
  const V3 up = cross(right, fwd);
  const V3 target_pt = v3(v.target);
  const V3 lo = v3(info_.lo);
  const V3 hi = v3(info_.hi);
  // Depth range: the scene box, padded for units and effects above it.
  float zn = 1e30f;
  float zf = -1e30f;
  for (int i = 0; i < 8; ++i) {
    const V3 c{(i & 1) ? hi.x : lo.x, (i & 2) ? hi.y + 6.f : lo.y - 2.f, (i & 4) ? hi.z : lo.z};
    const float d = dot(c - target_pt, fwd);
    zn = std::min(zn, d);
    zf = std::max(zf, d);
  }
  zn -= 4.f;
  zf += 4.f;
  const float inv_range = 1.f / std::max(zf - zn, 1e-3f);

  FrameCB cb{};
  const float sx = 2.f * v.zoom / static_cast<float>(width);
  const float sy = 2.f * v.zoom / static_cast<float>(height);
  affine(cb.view_proj, right * sx, -dot(right, target_pt) * sx, up * sy,
         -dot(up, target_pt) * sy, fwd * inv_range, (-dot(fwd, target_pt) - zn) * inv_range);

  const V3 to_sun = normalize(v3(info_.light.to_sun));
  const V3 s_fwd = to_sun * -1.f;
  const V3 s_right = normalize(cross(s_fwd, V3{0, 1, 0}));
  const V3 s_up = normalize(cross(s_right, s_fwd));
  const V3 center = (lo + hi) * 0.5f;
  const V3 ext3 = hi - lo;
  // Room above the box for tall props and units.
  const float extent = std::sqrt(dot(ext3, ext3)) * 0.5f + 4.f;
  const float inv_e = 1.f / extent;
  affine(cb.sun_view_proj, s_right * inv_e, -dot(s_right, center) * inv_e, s_up * inv_e,
         -dot(s_up, center) * inv_e, s_fwd * (0.5f * inv_e),
         0.5f - dot(s_fwd, center) * 0.5f * inv_e);

  cb.to_sun[0] = to_sun.x;
  cb.to_sun[1] = to_sun.y;
  cb.to_sun[2] = to_sun.z;
  cb.to_sun[3] = 0.035f * 0.5f * inv_e;  // the CPU's 0.035 world-unit bias
  std::memcpy(cb.sun, info_.light.sun, sizeof(float) * 3);
  std::memcpy(cb.sky, info_.light.sky, sizeof(float) * 3);
  std::memcpy(cb.bounce, info_.light.bounce, sizeof(float) * 3);
  cb.view_fwd[0] = fwd.x;
  cb.view_fwd[1] = fwd.y;
  cb.view_fwd[2] = fwd.z;
  cb.view_fwd[3] = inv_range;
  cb.ao_map[0] = info_.ao_origin[0];
  cb.ao_map[1] = info_.ao_origin[2];
  cb.ao_map[2] = info_.ao_texels_per_unit;
  cb.ao_size[0] = static_cast<float>(info_.ao_width);
  cb.ao_size[1] = static_cast<float>(info_.ao_height);
  cb.ao_size[2] = 1.f / static_cast<float>(std::max(1, info_.ao_width));
  cb.ao_size[3] = 1.f / static_cast<float>(std::max(1, info_.ao_height));
  cb.screen[0] = static_cast<float>(width);
  cb.screen[1] = static_cast<float>(height);
  cb.screen[2] = 1.f / static_cast<float>(width);
  cb.screen[3] = 1.f / static_cast<float>(height);
  float outline = 0.f;
  for (const GpuDraw& d : frame.draws) {
    if (d.pass == GpuPass::LitOutlined) {
      outline = std::max(outline, d.outline);
    }
  }
  cb.misc[0] = outline;
  cb.misc[1] = 1.f / static_cast<float>(k_shadow_res);
  std::memcpy(s.cb_mapped, &cb, sizeof(cb));

  // --- dynamic vertices -------------------------------------------------------
  const std::size_t dyn_bytes = frame.vertices.size() * sizeof(GpuVertex);
  D3D12_VERTEX_BUFFER_VIEW dyn_view{};
  if (dyn_bytes > 0) {
    ensure_dynamic(device, slot, dyn_bytes);
    std::memcpy(s.vb_mapped, frame.vertices.data(), dyn_bytes);
    dyn_view.BufferLocation = s.vb->GetGPUVirtualAddress();
    dyn_view.SizeInBytes = static_cast<UINT>(dyn_bytes);
    dyn_view.StrideInBytes = sizeof(GpuVertex);
  }
  D3D12_VERTEX_BUFFER_VIEW static_view{};
  if (static_vb_) {
    static_view.BufferLocation = static_vb_->GetGPUVirtualAddress();
    static_view.SizeInBytes = static_count_ * static_cast<UINT>(sizeof(GpuVertex));
    static_view.StrideInBytes = sizeof(GpuVertex);
  }

  list->SetGraphicsRootSignature(root_.Get());
  ID3D12DescriptorHeap* heaps[] = {srv_heap_.Get()};
  list->SetDescriptorHeaps(1, heaps);
  list->SetGraphicsRootConstantBufferView(0, s.cb->GetGPUVirtualAddress());
  list->SetGraphicsRootDescriptorTable(2, srv_heap_->GetGPUDescriptorHandleForHeapStart());
  list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  auto set_draw = [&](float alpha, float bias, float lift, float mask) {
    const float c[4] = {alpha, bias, lift, mask};
    list->SetGraphicsRoot32BitConstants(1, 4, c, 0);
  };
  auto is_lit = [](GpuPass p) { return p == GpuPass::Lit || p == GpuPass::LitOutlined; };

  // --- sun shadow map: props and every moving mesh cast ------------------------
  {
    auto b = transition(shadow_tex_.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                        D3D12_RESOURCE_STATE_DEPTH_WRITE);
    list->ResourceBarrier(1, &b);
    D3D12_CPU_DESCRIPTOR_HANDLE dsv = dsv_heap_->GetCPUDescriptorHandleForHeapStart();
    dsv.ptr += dsv_stride_;
    list->OMSetRenderTargets(0, nullptr, FALSE, &dsv);
    list->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1.f, 0, 0, nullptr);
    D3D12_VIEWPORT vp{0.f, 0.f, static_cast<float>(k_shadow_res),
                      static_cast<float>(k_shadow_res), 0.f, 1.f};
    D3D12_RECT sc{0, 0, k_shadow_res, k_shadow_res};
    list->RSSetViewports(1, &vp);
    list->RSSetScissorRects(1, &sc);
    list->SetPipelineState(pso_shadow_.Get());
    set_draw(1.f, 0.f, 1.f, 0.f);
    if (static_vb_ && static_count_ > caster_first_) {
      list->IASetVertexBuffers(0, 1, &static_view);
      list->DrawInstanced(static_count_ - caster_first_, 1, caster_first_, 0);
    }
    if (dyn_bytes > 0) {
      list->IASetVertexBuffers(0, 1, &dyn_view);
      for (const GpuDraw& d : frame.draws) {
        if (is_lit(d.pass) && d.count > 0) {
          list->DrawInstanced(d.count, 1, d.first, 0);
        }
      }
    }
    std::swap(b.Transition.StateBefore, b.Transition.StateAfter);
    list->ResourceBarrier(1, &b);
  }

  // --- lit scene into HDR -----------------------------------------------------
  {
    auto b = transition(hdr_.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                        D3D12_RESOURCE_STATE_RENDER_TARGET);
    list->ResourceBarrier(1, &b);
    const D3D12_CPU_DESCRIPTOR_HANDLE rtv = rtv_heap_->GetCPUDescriptorHandleForHeapStart();
    const D3D12_CPU_DESCRIPTOR_HANDLE dsv = dsv_heap_->GetCPUDescriptorHandleForHeapStart();
    list->OMSetRenderTargets(1, &rtv, FALSE, &dsv);
    const float bg[4] = {info_.background[0], info_.background[1], info_.background[2], 0.f};
    list->ClearRenderTargetView(rtv, bg, 0, nullptr);
    list->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1.f, 0, 0, nullptr);
    D3D12_VIEWPORT vp{0.f, 0.f, static_cast<float>(width), static_cast<float>(height), 0.f, 1.f};
    D3D12_RECT sc{0, 0, width, height};
    list->RSSetViewports(1, &vp);
    list->RSSetScissorRects(1, &sc);

    if (static_vb_ && static_count_ > 0) {
      list->SetPipelineState(pso_lit_.Get());
      set_draw(1.f, 0.f, 1.f, 0.f);
      list->IASetVertexBuffers(0, 1, &static_view);
      list->DrawInstanced(static_count_, 1, 0, 0);
    }
    if (dyn_bytes > 0) {
      list->IASetVertexBuffers(0, 1, &dyn_view);
      for (const GpuDraw& d : frame.draws) {
        if (d.count == 0) {
          continue;
        }
        switch (d.pass) {
          case GpuPass::Lit:
            list->SetPipelineState(pso_lit_.Get());
            set_draw(1.f, 0.f, 1.f, 0.f);
            break;
          case GpuPass::LitOutlined:
            list->SetPipelineState(pso_lit_.Get());
            set_draw(1.f, 0.f, d.lift, 1.f);
            break;
          case GpuPass::Overlay:
            list->SetPipelineState(pso_overlay_.Get());
            set_draw(d.alpha, d.depth_bias, 1.f, 0.f);
            break;
          case GpuPass::OverlayAdditive:
            list->SetPipelineState(pso_additive_.Get());
            set_draw(d.alpha, d.depth_bias, 1.f, 0.f);
            break;
          case GpuPass::GroundShadow:
            // Units cast real shadows into the sun shadow map instead.
            continue;
        }
        list->DrawInstanced(d.count, 1, d.first, 0);
      }
    }
    std::swap(b.Transition.StateBefore, b.Transition.StateAfter);
    list->ResourceBarrier(1, &b);
  }

  // --- tone map + outlines, then the HUD ----------------------------------------
  list->OMSetRenderTargets(1, &target, FALSE, nullptr);
  list->SetPipelineState(pso_resolve_.Get());
  list->DrawInstanced(3, 1, 0, 0);

  if (ui_rgba) {
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp{};
    UINT rows = 0;
    UINT64 row_bytes = 0;
    UINT64 total = 0;
    const auto td = ui_tex_->GetDesc();
    device->GetCopyableFootprints(&td, 0, 1, 0, &fp, &rows, &row_bytes, &total);
    auto* dst = static_cast<std::uint8_t*>(s.ui_mapped);
    const std::size_t pitch = static_cast<std::size_t>(width) * 4u;
    for (UINT r = 0; r < rows; ++r) {
      std::memcpy(dst + fp.Offset + static_cast<std::size_t>(r) * fp.Footprint.RowPitch,
                  ui_rgba + static_cast<std::size_t>(r) * pitch, pitch);
    }
    D3D12_TEXTURE_COPY_LOCATION to{};
    to.pResource = ui_tex_.Get();
    to.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    D3D12_TEXTURE_COPY_LOCATION from{};
    from.pResource = s.ui_upload.Get();
    from.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    from.PlacedFootprint = fp;
    list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
    auto b = transition(ui_tex_.Get(), D3D12_RESOURCE_STATE_COPY_DEST,
                        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    list->ResourceBarrier(1, &b);
    list->SetPipelineState(pso_ui_.Get());
    list->DrawInstanced(3, 1, 0, 0);
    std::swap(b.Transition.StateBefore, b.Transition.StateAfter);
    list->ResourceBarrier(1, &b);
  }
}

}  // namespace gsg::render
