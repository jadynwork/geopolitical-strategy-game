#include "gsg/render/globe_gpu.hpp"

#include <d3dcompiler.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <vector>
#include <string>

#pragma comment(lib, "d3dcompiler.lib")

namespace gsg::render {
namespace {

constexpr const char* k_hlsl = R"HLSL(
cbuffer GlobeCB : register(b0) {
  float4x4 viewProj;
  float3 eye;
  float radiusSq;
  float3 lightDir;
  float ambient;
  float3 albedo;
  float limbStrength;
  float4 lineColor;
  float3 center;
  float frontEps;
  float3 sunPos;
  float regionMode;  // 1 in the region view: no plate surround, map fills the screen
  // x: globe units of lift per metre (exaggeration / Earth radius)
  // y: map detail 0 (globe) .. 1 (sector zoom)
  // z: highlight shell lift scale (1 at the globe, small up close)
  // w: relief shading exaggeration
  float4 terrainA;
  float4 theaterRect;  // west, south, east, north (degrees)
  float4 patchRect;    // west, south, east, north (degrees) of the close patch
  // x: theater on, y: patch on, z: thick line width (px), w: terrain on
  float4 misc;
  float4 screen;       // width, height, 1/width, 1/height
  float4 landRect;     // west, south, east, north of the land patch (zero: off)
};

Texture2D<float4> worldColor : register(t0);
Texture2D<float4> worldTerrain : register(t1);  // r: elevation code, g: water
Texture2D<float4> theaterColor : register(t2);
Texture2D<float4> theaterHeight : register(t3); // r16: (m + 32768) / 65535
Texture2D<float4> landPatch : register(t4);     // r: coast distance, gba: land colour
SamplerState sampWrap : register(s0);            // wrap U, clamp V
SamplerState sampClamp : register(s1);

static const float PI = 3.14159265;

struct VSIn {
  float3 pos : POSITION;
  float3 nrm : NORMAL;
};

struct VSOut {
  float4 clip : SV_POSITION;
  float3 world : TEXCOORD0;
  float3 nrm : TEXCOORD1;
  float front : TEXCOORD2;
  float3 shell : TEXCOORD3;  // undisplaced position (selection shells)
};

struct VSOutLine {
  float4 clip : SV_POSITION;
  float3 world : TEXCOORD0;
  float front : TEXCOORD1;       // planar metric at this sample (lerps along chord)
  float segFrontMax : TEXCOORD2; // max planar metric of the two segment ends
};

// ---- terrain helpers -------------------------------------------------------

float2 latLonOf(float3 p) {
  float3 n = normalize(p);
  return float2(degrees(asin(clamp(n.y, -1.0, 1.0))), degrees(atan2(-n.z, n.x)));
}

float3 unitOf(float latDeg, float lonDeg) {
  float la = radians(latDeg);
  float lo = radians(lonDeg);
  return float3(cos(la) * cos(lo), sin(la), -cos(la) * sin(lo));
}

float2 worldUV(float2 ll) {
  return float2((ll.y + 180.0) / 360.0, (90.0 - ll.x) / 180.0);
}

float decodeElevation(float code01) {
  float code = code01 * 255.0;
  if (code >= 127.5) {
    float t = max(0.0, (code - 128.0) / 127.0);
    return 8850.0 * t * t;
  }
  float t = max(0.0, (127.0 - code) / 127.0);
  return -11000.0 * t * t;
}

bool inRect(float2 ll, float4 r) {
  return misc.w > 0.5 && ll.x >= r.y && ll.x <= r.w && ll.y >= r.x && ll.y <= r.z;
}

float2 theaterUV(float2 ll) {
  return float2((ll.y - theaterRect.x) / (theaterRect.z - theaterRect.x),
                (theaterRect.w - ll.x) / (theaterRect.w - theaterRect.y));
}

// 0 at the theater edge, 1 a few percent inside.
float theaterWeight(float2 ll) {
  if (misc.x < 0.5 || !inRect(ll, theaterRect)) {
    return 0.0;
  }
  float2 uv = theaterUV(ll);
  float2 e = min(uv, 1.0 - uv);
  // Fades in as the camera comes down, so a far-off 30 km pack never shows
  // as a square on the map.
  return smoothstep(0.0, 0.12, min(e.x, e.y)) * smoothstep(0.5, 0.6, terrainA.y);
}

// Land patch from the border outlines: 0 outside, 1 a little inside.
float landWeight(float2 ll) {
  if (landRect.z <= landRect.x || ll.x < landRect.y || ll.x > landRect.w ||
      ll.y < landRect.x || ll.y > landRect.z) {
    return 0.0;
  }
  float2 uv = float2((ll.y - landRect.x) / (landRect.z - landRect.x),
                     (landRect.w - ll.x) / (landRect.w - landRect.y));
  float2 e = min(uv, 1.0 - uv);
  return smoothstep(0.0, 0.06, min(e.x, e.y));
}

// Smooth B-spline magnification (four bilinear taps): up close the ~10 km
// world imagery shows soft blends instead of square texels.
float3 sampleSmooth(Texture2D<float4> t, float2 uv) {
  float w, hgt;
  t.GetDimensions(w, hgt);
  float2 size = float2(w, hgt);
  float2 st = uv * size - 0.5;
  float2 i0 = floor(st);
  float2 f = st - i0;
  float2 f2 = f * f;
  float2 f3 = f2 * f;
  float2 w0 = (1.0 - 3.0 * f + 3.0 * f2 - f3) / 6.0;
  float2 w1 = (4.0 - 6.0 * f2 + 3.0 * f3) / 6.0;
  float2 w2 = (1.0 + 3.0 * f + 3.0 * f2 - 3.0 * f3) / 6.0;
  float2 w3 = f3 / 6.0;
  float2 g0 = w0 + w1;
  float2 g1 = w2 + w3;
  float2 h0 = (i0 - 0.5 + w1 / g0) / size;
  float2 h1 = (i0 + 1.5 + w3 / g1) / size;
  return g0.y * (g0.x * t.SampleLevel(sampWrap, float2(h0.x, h0.y), 0.0).rgb +
                 g1.x * t.SampleLevel(sampWrap, float2(h1.x, h0.y), 0.0).rgb) +
         g1.y * (g0.x * t.SampleLevel(sampWrap, float2(h0.x, h1.y), 0.0).rgb +
                 g1.x * t.SampleLevel(sampWrap, float2(h1.x, h1.y), 0.0).rgb);
}

float2 landUV(float2 ll) {
  return float2((ll.y - landRect.x) / (landRect.z - landRect.x),
                (landRect.w - ll.x) / (landRect.w - landRect.y));
}

float worldHeightLod(float2 ll, float lod) {
  return decodeElevation(worldTerrain.SampleLevel(sampWrap, worldUV(ll), lod).r);
}

float theaterHeightLod(float2 ll, float lod) {
  return theaterHeight.SampleLevel(sampClamp, theaterUV(ll), lod).r * 65535.0 - 32768.0;
}

// Ground height in metres; sea floor negative.
float groundHeight(float2 ll, float lod) {
  float h = worldHeightLod(ll, lod);
  float w = theaterWeight(ll);
  if (w > 0.0) {
    h = lerp(h, theaterHeightLod(ll, 0.0), w);
  }
  return h;
}

// Radius of the drawn ground: land and lake surfaces lifted, sea at 1.
float groundRadius(float2 ll, float lod) {
  if (misc.w < 0.5) {
    return 1.0;
  }
  return 1.0 + max(groundHeight(ll, lod), 0.0) * terrainA.x;
}

float3 displaceUnit(float3 n, float lod) {
  return center + n * groundRadius(latLonOf(n), lod);
}

// ---- vertex shaders --------------------------------------------------------

VSOut VSMain(VSIn i) {
  VSOut o;
  float3 n = normalize(i.pos - center);
  float3 p = displaceUnit(n, 1.0);
  o.world = p;
  o.shell = i.pos;
  o.nrm = n;
  o.clip = mul(viewProj, float4(p, 1.0));
  o.front = dot(p - center, eye - center);
  return o;
}

// Close-zoom patch: POSITION.xy = (u, v) in [0,1] across patchRect.
VSOut VSPatch(VSIn i) {
  VSOut o;
  float lat = lerp(patchRect.y, patchRect.w, i.pos.y);
  float lon = lerp(patchRect.x, patchRect.z, i.pos.x);
  float3 n = unitOf(lat, lon);
  float3 p = displaceUnit(n, 0.0);
  o.world = p;
  o.shell = p;
  o.nrm = n;
  o.clip = mul(viewProj, float4(p, 1.0));
  o.front = dot(p - center, eye - center);
  return o;
}

// Border lines: POSITION = this endpoint, NORMAL = the other endpoint of the
// same segment (not a shading normal). Far-side chords that hug the silhouette
// stay on the Earth disk (stencil cannot reject them); we cull by source ends.
// The drawn line is draped onto the relief; the clip tests below still use
// the undisplaced unit-sphere chord.
struct VSOutLineD {
  float4 clip : SV_POSITION;
  float3 world : TEXCOORD0;
  float front : TEXCOORD1;
  float segFrontMax : TEXCOORD2;
};

VSOutLineD VSLine(VSIn i) {
  VSOutLineD o;
  o.world = i.pos;
  float3 n = i.pos - center;
  float r = length(n);
  float lift = (misc.w > 0.5) ? (groundRadius(latLonOf(n), 1.0) - 1.0) : 0.0;
  float3 drawn = center + n * (1.0 + lift / max(r, 1e-6));
  o.clip = mul(viewProj, float4(drawn, 1.0));
  float3 ec = eye - center;
  float frontThis = dot(i.pos - center, ec);
  float frontOther = dot(i.nrm - center, ec);
  o.front = frontThis;
  o.segFrontMax = max(frontThis, frontOther);
  return o;
}

// Selection shells keep their own radius ordering (fill under outline) but
// ride on the relief, and shrink toward the ground as the camera comes down
// so they never float above a close camera.
VSOut VSHighlight(VSIn i) {
  VSOut o;
  float3 pc = i.pos - center;
  float r = length(pc);
  float3 n = pc / max(r, 1e-6);
  float ground = groundRadius(latLonOf(n), 1.0);
  float3 p = center + n * (ground + (r - 1.0) * terrainA.z);
  o.world = p;
  o.shell = i.pos;
  o.nrm = n;
  o.clip = mul(viewProj, float4(p, 1.0));
  o.front = dot(p - center, eye - center);
  return o;
}

// ---- shading ---------------------------------------------------------------

// Local east/north/up frame at unit direction n.
void enuFrame(float3 n, out float3 east, out float3 north) {
  east = normalize(cross(float3(0.0, 1.0, 0.0), n));
  if (dot(east, east) < 1e-8) {
    east = float3(1.0, 0.0, 0.0);
  }
  east = normalize(east);
  north = cross(n, east);
}

// Relief normal in the local frame from height differences at `lod`.
float3 reliefNormal(float2 ll, float lod, float stepDeg, float exag) {
  float dLon = stepDeg / max(cos(radians(ll.x)), 0.05);
  float he = groundHeight(ll + float2(0.0, dLon), lod);
  float hw = groundHeight(ll - float2(0.0, dLon), lod);
  float hn = groundHeight(ll + float2(stepDeg, 0.0), lod);
  float hs = groundHeight(ll - float2(stepDeg, 0.0), lod);
  he = max(he, 0.0); hw = max(hw, 0.0); hn = max(hn, 0.0); hs = max(hs, 0.0);
  float metres = radians(stepDeg) * 6371000.0 * 2.0;
  float dx = (he - hw) / metres * exag;
  float dy = (hn - hs) / metres * exag;
  // Compress steep slopes so mountains keep detail without going black.
  float g = length(float2(dx, dy));
  float k = 1.0 / (1.0 + 1.0 * g);
  return normalize(float3(-dx * k, -dy * k, 1.0));
}

// Value noise for ground texture where the world data is coarse (5-10 km
// texels seen from a few hundred km). Breaks the smooth bilinear look.
float hash2(float2 p) {
  p = frac(p * float2(123.34, 456.21));
  p += dot(p, p + 45.32);
  return frac(p.x * p.y);
}

float vnoise(float2 p) {
  float2 i = floor(p);
  float2 f = frac(p);
  float2 u = f * f * (3.0 - 2.0 * f);
  float a = hash2(i);
  float b = hash2(i + float2(1.0, 0.0));
  float c = hash2(i + float2(0.0, 1.0));
  float d = hash2(i + float2(1.0, 1.0));
  return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y);
}

// Detail around 1, faded with screen size so it never shimmers.
float groundDetail(float2 ll) {
  float2 p = float2(ll.y * cos(radians(ll.x)), ll.x) * 40.0;  // ~2.8 km cells
  float v = 0.0;
  float amp = 0.5;
  float total = 0.0;
  [unroll] for (int k = 0; k < 7; ++k) {
    float fw = length(fwidth(p));
    float keep = 1.0 - smoothstep(0.25, 0.6, fw);
    v += (vnoise(p) - 0.5) * amp * keep;
    total += amp;
    p = p * 2.03 + 17.0;
    amp *= 0.55;
  }
  return 1.0 + v / total * 0.55;
}

float3 gradeTheater(float3 c) {
  // Pull imagery toward the operational-map palette of the reference:
  // darker, browner sand, muted greens, slightly cool shadows.
  float l = dot(c, float3(0.3, 0.59, 0.11));
  // Bright sand loses most of its saturation; fields and forest keep it.
  c = lerp(float3(l, l, l), c, lerp(0.9, 0.6, smoothstep(0.25, 0.55, l)));
  c = pow(saturate(c), 1.35) * float3(0.77, 0.72, 0.63) + float3(0.035, 0.04, 0.045);
  return c;
}

float3 oceanColor(float depth) {
  float t = sqrt(saturate(depth / 5000.0));
  float3 shallow = float3(0.10, 0.30, 0.34);
  float3 deep = float3(0.015, 0.055, 0.12);
  return lerp(shallow, deep, t);
}

float4 shadeGround(VSOut i) {
  float3 n = normalize(i.world - center);
  float2 ll = latLonOf(n);
  float detail = terrainA.y;
  float3 v = normalize(eye - i.world);
  float3 l = normalize(lightDir);

  if (misc.w < 0.5) {
    // No terrain data: the original blue ball.
    float day = saturate(dot(n, l) * 0.5 + 0.5);
    float intensity = ambient + (1.0 - ambient) * (day * day);
    float ndotv = saturate(dot(n, v));
    intensity *= saturate(1.0 - limbStrength * (1.0 - ndotv));
    return float4(albedo * intensity, 1.0);
  }

  // Continuous derivatives across the dateline (pick the U without the jump).
  float2 uv = worldUV(ll);
  float2 uvAlt = float2(frac(uv.x + 0.5), uv.y);
  float2 dx = ddx(uv);
  float2 dy = ddy(uv);
  float2 dxa = ddx(uvAlt);
  float2 dya = ddy(uvAlt);
  if (abs(dxa.x) + abs(dya.x) < abs(dx.x) + abs(dy.x)) {
    dx = dxa;
    dy = dya;
  }
  float3 land = worldColor.SampleGrad(sampWrap, uv, dx, dy).rgb;
  {
    // Magnified (a texel wider than a pixel): blend to the smooth filter.
    float cw, ch;
    worldColor.GetDimensions(cw, ch);
    float px = max(length(dx * float2(cw, ch)), length(dy * float2(cw, ch)));
    land = lerp(land, sampleSmooth(worldColor, uv), smoothstep(0.7, 0.3, px));
  }
  float4 terr = worldTerrain.SampleGrad(sampWrap, uv, dx * 0.5, dy * 0.5);
  float water = smoothstep(0.30, 0.70, terr.g);
  float h = decodeElevation(terr.r);
  // Coastlines from the border outlines: the world imagery is ~10 km per
  // texel and a few km off in places, so small islands vanish and coasts
  // wander. Land the imagery paints as sea borrows nearby land colour;
  // lakes well inland stay.
  float lw = landWeight(ll) * smoothstep(0.06, 0.16, detail);
  {
    // Sampled outside any branch so the screen derivative stays defined.
    float4 lp = landPatch.SampleLevel(sampClamp, landUV(ll), 0.0);
    float sd = (lp.r * 255.0 - 128.0) / 8.0;  // patch pixels, + inland
    float aa = max(fwidth(sd), 0.05);
    float cov = saturate(0.5 + sd / aa);
    float lakes = water * smoothstep(3.0, 6.0, sd);
    land = lerp(land, lp.gba, saturate(water * 1.6) * cov * lw);
    water = lerp(water, lerp(1.0, lakes, cov), lw);
    h = lerp(h, max(h, 2.0), cov * lw);
  }

  // Relief at the resolution being viewed.
  float texels = max(length(dx * float2(4096.0, 2048.0)), length(dy * float2(4096.0, 2048.0)));
  float lod = max(0.0, log2(max(texels, 1e-4)));
  float stepDeg = 180.0 / 2048.0 * exp2(lod);
  float tw = theaterWeight(ll);
  float2 tuv = theaterUV(ll);
  float3 tc = gradeTheater(theaterColor.SampleGrad(sampClamp, tuv, ddx(tuv), ddy(tuv)).rgb);
  land = lerp(land, tc, tw);
  float tstep = (theaterRect.w - theaterRect.y) / 1024.0;
  stepDeg = lerp(stepDeg, max(tstep, stepDeg * 0.25), tw);
  // Rivers and lakes come from the imagery; open sea in a synthesized pack
  // (ground below sea level) is drawn as the same sea as around it.
  float tsea = 1.0 - smoothstep(-3.0, 1.0, theaterHeightLod(ll, 0.0));
  water = lerp(water, tsea, tw);
  // Fine ground variation where only coarse world data exists.
  land *= lerp(1.0, groundDetail(ll), smoothstep(0.2, 0.6, detail) * (1.0 - tw));
  // Same palette as the theater imagery up close, so the plate and the
  // world around it read as one map on the approach.
  land = lerp(land, gradeTheater(land), smoothstep(0.3, 0.6, detail) * (1.0 - tw));
  float3 nl = reliefNormal(ll, max(lod - 0.5, 0.0), stepDeg, terrainA.w);
  float3 east, north;
  enuFrame(n, east, north);
  float3 nWorld = normalize(east * nl.x + north * nl.y + n * nl.z);

  // Cartographic hillshade: fixed light from the north-west so relief always
  // reads, even on the night side.
  float3 mapL = normalize(float3(-0.55, 0.55, 0.65));
  float hill = dot(nl, mapL) / mapL.z;
  hill = clamp(lerp(1.0, hill, 0.85), 0.55, 1.4);

  // Day/night from the real sun on the smooth globe, faded out up close so
  // the operational map is always lit.
  float sunDay = saturate(dot(n, l) * 0.5 + 0.5);
  float dayLight = ambient + (1.0 - ambient) * sunDay * sunDay;
  dayLight = lerp(dayLight, 1.0, smoothstep(0.35, 0.8, detail));

  float3 col = land * hill;
  // Sun-direction shading on slopes adds depth up close.
  col *= lerp(1.0, saturate(0.65 + 0.45 * dot(nWorld, l)), 0.25 * (1.0 - detail));

  float3 sea = oceanColor(max(-h, 0.0));
  float3 hv = normalize(l + v);
  float spec = pow(saturate(dot(n, hv)), 90.0) * 0.45 * sunDay * (1.0 - detail * 0.7);
  float fres = pow(1.0 - saturate(dot(n, v)), 5.0);
  sea += spec + fres * float3(0.10, 0.16, 0.22);
  col = lerp(col, sea, water);
  col *= dayLight;

  // Operational plate: outside the sector frame of a theater, darken and
  // overlay a faint survey grid, like the reference map's surround.
  float2 plateC = float2((theaterRect.y + theaterRect.w) * 0.5, (theaterRect.x + theaterRect.z) * 0.5);
  float2 plateExt = max(float2(theaterRect.w - theaterRect.y, theaterRect.z - theaterRect.x) / 3.0, 1e-4);
  float2 gq = ll / (plateExt / 3.0);
  float2 gw = max(fwidth(gq), 1e-6);
  float2 g = abs(frac(gq) - 0.5) * 2.0;
  float grid = 1.0 - smoothstep(0.0, 1.2, min((1.0 - g.x) / gw.x, (1.0 - g.y) / gw.y) * 0.5);
  float plate = smoothstep(0.5, 0.75, detail) * step(0.5, misc.x) * (1.0 - regionMode);
  float2 q = abs(ll - plateC) / plateExt;
  float qm = max(q.x, q.y);
  float outside = smoothstep(1.0, 1.012, qm);
  // Thin shadow just outside the frame so the plate reads as raised.
  float lip = (1.0 - smoothstep(1.012, 1.05, qm)) * outside;
  float lumC = dot(col, float3(0.3, 0.59, 0.11));
  float3 dark = lerp(float3(lumC, lumC, lumC), col, 0.3) * 0.36 + float3(0.035, 0.075, 0.095);
  dark += grid * float3(0.07, 0.14, 0.17);
  dark *= 1.0 - 0.35 * lip;
  col = lerp(col, dark, outside * plate);

  // Limb atmosphere at globe scale.
  float ndv = saturate(dot(n, v));
  float rim = pow(1.0 - ndv, 3.0) * (1.0 - detail);
  col = lerp(col, float3(0.35, 0.58, 0.95) * (0.35 + 0.65 * sunDay), rim * 0.55);
  // Light aerial haze toward the horizon when tilted.
  float range = length(i.world - eye);
  float alt = max(length(eye - center) - 1.0, 1e-5);
  float haze = saturate((range / alt - 1.6) * 0.18) * detail * (1.0 - plate);
  col = lerp(col, float3(0.62, 0.66, 0.68), haze * 0.5);
  return float4(col, 1.0);
}

float4 PSSphere(VSOut i) : SV_TARGET {
  if (misc.y > 0.5) {
    // The close patch draws this area; trim a margin so the two overlap.
    float2 ll = latLonOf(i.world - center);
    float mLat = (patchRect.w - patchRect.y) * 0.03;
    float mLon = (patchRect.z - patchRect.x) * 0.03;
    if (ll.x > patchRect.y + mLat && ll.x < patchRect.w - mLat &&
        ll.y > patchRect.x + mLon && ll.y < patchRect.z - mLon) {
      discard;
    }
  }
  return shadeGround(i);
}

float4 PSPatch(VSOut i) : SV_TARGET {
  return shadeGround(i);
}

float4 PSLine(VSOutLineD i) : SV_TARGET {
  // Planar front half-space (same metric as CPU is_front_facing). Conical
  // silhouette alone is *looser* for interior chord samples than for on-sphere
  // points, so far-side chords that graze the limb still pass a cone test and
  // paint detached white dashes on the disk. Require a visible source end and
  // a front-facing sample along the chord.
  clip(i.segFrontMax - radiusSq + frontEps);
  clip(i.front - radiusSq + frontEps);

  float3 pc = i.world - center;
  float3 ec = eye - center;
  float lenP2 = dot(pc, pc);
  float lenE2 = dot(ec, ec);
  // Keep samples on the unit sphere — no outward float (void freckles) and no
  // deep bay shortcuts. Do not sink the uploaded radius below 1.0.
  clip(radiusSq * 1.0002 - lenP2);
  clip(lenP2 - radiusSq * 0.990);

  // Conical limb match; tiny inset only so real ADM0 coasts stay on the rim.
  float cosA = dot(pc, ec) * rsqrt(max(lenP2 * lenE2, 1e-20));
  float cosH = sqrt(radiusSq) * rsqrt(max(lenE2, 1e-20));
  clip(cosA - cosH - 1e-3);

  float3 dir = normalize(i.world - eye);
  float3 eyeToC = center - eye;
  float tca = dot(eyeToC, dir);
  float d2 = dot(eyeToC, eyeToC) - tca * tca;
  clip(radiusSq - d2);
  float thc = sqrt(max(radiusSq - d2, 0.0));
  float tFront = tca - thc;
  float tFrag = length(i.world - eye);
  clip(0.05 * min(1.0, sqrt(lenE2) - 1.0 + 0.02) - (tFrag - tFront));
  // Where the region view's land patch draws its own sharper state and
  // coast lines, the coarse country outline stands down (its slot carries
  // the patch rect only then), so small islands are not ringed twice.
  clip(0.5 - landWeight(latLonOf(pc)));
  return lineColor;
}

// Selection fill + outline ribbon. Not PSLine: that shader's
// `clip(radiusSq * 1.0002 - lenP2)` deleted the old 1.003/1.004 highlight
// shells, so a click updated the panel and left only the red marker.
// Constants match gsg::globe::k_highlight_min_r2 / k_highlight_max_r2.
// The tests use the undisplaced shell position; VSHighlight drapes it.
float4 PSHighlight(VSOut i) : SV_TARGET {
  float3 pc = i.shell - center;
  float3 ec = eye - center;
  float lenP2 = dot(pc, pc);
  clip(lenP2 - radiusSq * 1.0004);
  clip(radiusSq * 1.04 - lenP2);
  float lenP = sqrt(max(lenP2, 1e-20));
  // Front hemisphere of the unit globe (same horizon as is_front_facing).
  // Keeps a depth-biased back-face shell from tinting the near side.
  clip(dot(pc, ec) - lenP * sqrt(radiusSq));
  return lineColor;
}

// Screen-width ribbons for sector borders. POSITION = this end (unit
// sphere), NORMAL = other end, COLOR.x = side (+/-1), COLOR.y = +1 at the
// segment start, -1 at its end.
struct VSInThick {
  float3 pos : POSITION;
  float3 nrm : NORMAL;
  float3 color : COLOR;
};

struct VSOutThick {
  float4 clip : SV_POSITION;
  float side : TEXCOORD0;
};

VSOutThick VSThick(VSInThick i) {
  VSOutThick o;
  float3 a = displaceUnit(normalize(i.pos - center), 0.0);
  float3 b = displaceUnit(normalize(i.nrm - center), 0.0);
  // Lift a hair above the ground so the ribbon wins against the terrain.
  float alt = max(length(eye - center) - 1.0, 1e-5);
  a += normalize(a - center) * alt * 0.004;
  b += normalize(b - center) * alt * 0.004;
  float4 ca = mul(viewProj, float4(a, 1.0));
  float4 cb = mul(viewProj, float4(b, 1.0));
  float2 sa = ca.xy / max(ca.w, 1e-6) * screen.xy;
  float2 sb = cb.xy / max(cb.w, 1e-6) * screen.xy;
  float2 d = normalize(sb - sa + 1e-6) * i.color.y;
  float2 perp = float2(-d.y, d.x) * i.color.x * misc.z;
  ca.xy += perp * screen.zw * ca.w;
  o.clip = ca;
  o.side = i.color.x;
  return o;
}

float4 PSThick(VSOutThick i) : SV_TARGET {
  float edge = 1.0 - abs(i.side);
  float a = saturate(edge * 3.2);
  return float4(lineColor.rgb, lineColor.a * a);
}

struct VSInColor {
  float3 pos : POSITION;
  float3 nrm : NORMAL;
  float3 color : COLOR;
};

struct VSOutColor {
  float4 clip : SV_POSITION;
  float3 world : TEXCOORD0;
  float3 nrm : TEXCOORD1;
  float3 color : TEXCOORD2;
  float3 bodyCenter : TEXCOORD3;
};

struct PSOutDepth {
  float4 color : SV_TARGET;
  float depth : SV_DEPTH;
};

// Billboard: pos = center, nrm.xy = corner (±1), nrm.z = world radius.
VSOutColor VSSpaceBillboard(VSInColor i) {
  VSOutColor o;
  float3 body = i.pos;
  float2 corner = i.nrm.xy;
  float radius = max(i.nrm.z, 1e-4);
  float3 toEye = normalize(eye - body);
  float3 up = float3(0.0, 1.0, 0.0);
  float3 right = cross(up, toEye);
  float rlen = length(right);
  if (rlen < 1e-4) {
    right = float3(1.0, 0.0, 0.0);
  } else {
    right /= rlen;
  }
  up = cross(toEye, right);
  float3 world = body + (right * corner.x + up * corner.y) * radius;
  o.world = world;
  o.nrm = float3(corner, radius);
  o.color = i.color;
  o.bodyCenter = body;
  o.clip = mul(viewProj, float4(world, 1.0));
  return o;
}

VSOutColor VSColor(VSInColor i) {
  VSOutColor o;
  o.world = i.pos;
  o.nrm = normalize(i.nrm);
  o.color = i.color;
  o.bodyCenter = i.pos;
  o.clip = mul(viewProj, float4(i.pos, 1.0));
  return o;
}

PSOutDepth PSSpaceBody(VSOutColor i) {
  float2 c = i.nrm.xy;
  float rr = dot(c, c);
  clip(1.0 - rr);
  float z = sqrt(saturate(1.0 - rr));
  float radius = max(i.nrm.z, 1e-4);
  float3 toEye = normalize(eye - i.bodyCenter);
  float3 up = float3(0.0, 1.0, 0.0);
  float3 right = cross(up, toEye);
  float rlen = length(right);
  if (rlen < 1e-4) {
    right = float3(1.0, 0.0, 0.0);
  } else {
    right /= rlen;
  }
  up = cross(toEye, right);
  float3 n = normalize(right * c.x + up * (-c.y) + toEye * z);
  float3 surface = i.bodyCenter + n * radius;
  float3 l = normalize(sunPos - i.bodyCenter);
  // Half-Lambert wrap: round lit spheres, not flat/half disks.
  float day = saturate(dot(n, l) * 0.5 + 0.5);
  float intensity = 0.48 + 0.52 * (day * day);
  float ndotv = saturate(dot(n, toEye));
  intensity *= saturate(1.0 - 0.22 * (1.0 - ndotv));
  float4 clipPos = mul(viewProj, float4(surface, 1.0));
  PSOutDepth o;
  o.color = float4(i.color * intensity, 1.0);
  o.depth = clipPos.z / clipPos.w;
  return o;
}

float4 PSSpaceRing(VSOutColor i) : SV_TARGET {
  float3 n = normalize(i.nrm);
  float3 l = normalize(sunPos - i.world);
  float ndotl = saturate(abs(dot(n, l)));
  float intensity = 0.58 + 0.42 * ndotl;
  return float4(i.color * intensity, 1.0);
}

// Emissive sun core — never lit from sunPos (avoids dark shell). Writes
// sphere-impostor depth so the disk wins limb fights against the Earth mesh.
PSOutDepth PSSpaceEmissive(VSOutColor i) {
  float2 c = i.nrm.xy;
  float rr = dot(c, c);
  clip(1.0 - rr);
  float z = sqrt(saturate(1.0 - rr));
  float radius = max(i.nrm.z, 1e-4);
  float3 toEye = normalize(eye - i.bodyCenter);
  float3 surface = i.bodyCenter + toEye * (z * radius);
  float4 clipPos = mul(viewProj, float4(surface, 1.0));
  float soft = saturate(1.0 - rr);
  float core = soft * soft;
  // Hot bright core with warm falloff — reads as a star, not pale cream.
  float3 col = i.color * (0.95 + 0.60 * core);
  PSOutDepth o;
  o.color = float4(saturate(col), 1.0);
  o.depth = clipPos.z / clipPos.w;
  return o;
}

float4 PSSpaceGlow(VSOutColor i) : SV_TARGET {
  float2 c = i.nrm.xy;
  float rr = dot(c, c);
  clip(1.0 - rr);
  float d = sqrt(rr);
  float a = saturate(1.0 - d);
  a = a * a * 0.55;
  return float4(i.color * a, a);
}

float4 PSSpaceLine(VSOutColor i) : SV_TARGET {
  return float4(i.color, 1.0);
}

float4 PSSpacePoint(VSOutColor i) : SV_TARGET {
  return float4(i.color, 1.0);
}

// ---- map props: buildings and trees on the sector map ----------------------
// Unit mesh (x across the width, y across the depth, z up 0..1) placed per
// instance at a lat/lon on the relief. Heights use the map's vertical
// exaggeration so props stand in step with the hills; they grow out of the
// ground as the camera comes down to the closest zoom.

struct VSInProp {
  float3 pos : POSITION;
  float3 nrm : NORMAL;
  float4 place : TEXCOORD4;  // lat, lon, yaw, kind
  float4 size : TEXCOORD5;   // width, depth, height (m), -
  float4 tint : TEXCOORD6;   // rgb, -
};

struct VSOutProp {
  float4 clip : SV_POSITION;
  float3 col : TEXCOORD0;
  float3 nl : TEXCOORD1;  // normal in the local east/north/up frame
  float up : TEXCOORD2;   // 0 at the foot, 1 at the top
};

// Sun from the south-west: the tilted camera looks north, so the walls it
// sees are lit and the shadows fall to the north-east beside each prop
// (from the hill-shade's north-west, the camera saw only shaded walls and
// the town read as dark specks).
static const float3 k_propSun = float3(-0.5179, -0.4661, 0.7173);
// Props stand at part of the map's vertical exaggeration: at the full 3x a
// two-storey house was a dark tower.
static const float k_propStand = 0.55;
static const float k_earthM = 6371000.0;

float propGrow() {
  return smoothstep(0.70, 0.86, terrainA.y);
}

float2 propOffsetLL(float2 ll0, float2 en) {
  float lat = ll0.x + degrees(en.y / k_earthM);
  float lon = ll0.y + degrees(en.x / (k_earthM * max(cos(radians(ll0.x)), 0.05)));
  return float2(lat, lon);
}

bool propVisible(float2 ll0) {
  return misc.x > 0.5 && misc.w > 0.5 && theaterWeight(ll0) > 0.5 && propGrow() > 0.001;
}

VSOutProp propHidden() {
  VSOutProp o;
  o.clip = float4(0.0, 0.0, -1.0, 1.0);
  o.col = float3(0.0, 0.0, 0.0);
  o.nl = float3(0.0, 0.0, 1.0);
  o.up = 0.0;
  return o;
}

// Lift in globe units for `m` metres of standing height.
float propLift(float m) {
  return m * terrainA.x;
}

VSOutProp VSProp(VSInProp i) {
  float2 ll0 = i.place.xy;
  if (!propVisible(ll0)) {
    return propHidden();
  }
  float c = cos(i.place.z);
  float s = sin(i.place.z);
  float2 xy = i.pos.xy * i.size.xy;
  float2 en = float2(c * xy.x - s * xy.y, s * xy.x + c * xy.y);
  float2 ll = propOffsetLL(ll0, en);
  float grow = propGrow();
  float g0 = max(groundHeight(ll0, 0.0), 0.0);
  float gv = max(groundHeight(ll, 0.0), 0.0);
  // Roofs are flat at the anchor's ground; feet follow the ground under
  // each corner and sink a little so no slope shows a gap.
  float top = g0 + i.pos.z * i.size.z * grow * k_propStand;
  float h = i.pos.z > 0.001 ? top : gv - 3.0;
  float3 n = unitOf(ll.x, ll.y);
  float3 p = center + n * (1.0 + max(h, -50.0) * terrainA.x);
  VSOutProp o;
  o.clip = mul(viewProj, float4(p, 1.0));
  float2 nxy = float2(c * i.nrm.x - s * i.nrm.y, s * i.nrm.x + c * i.nrm.y);
  o.nl = normalize(float3(nxy, i.nrm.z));
  o.col = gradeTheater(i.tint.rgb);
  o.up = i.pos.z;
  return o;
}

float4 PSProp(VSOutProp i) : SV_TARGET {
  float3 nl = normalize(i.nl);
  float sun = saturate(dot(nl, k_propSun));
  float3 col = i.col;
  if (nl.z > 0.6) {
    // Roofs and crown tops catch the light: brighter than the ground.
    col *= 1.16;
  } else {
    // Walls: a little darker at the foot (ambient occlusion).
    col *= lerp(0.80, 1.0, saturate(i.up * 2.5));
  }
  float lit = 0.70 + 0.40 * sun;
  return float4(saturate(col * lit), 1.0);
}

// Shadow: the same mesh squashed onto the ground along the light. Stencil
// lets each pixel darken once, so overlapping faces and props do not stack.
VSOutProp VSPropShadow(VSInProp i) {
  float2 ll0 = i.place.xy;
  if (!propVisible(ll0)) {
    return propHidden();
  }
  float c = cos(i.place.z);
  float s = sin(i.place.z);
  float2 xy = i.pos.xy * i.size.xy;
  float2 en = float2(c * xy.x - s * xy.y, s * xy.x + c * xy.y);
  // Standing height as drawn (with the map's exaggeration), cast away from
  // the sun.
  float exag = terrainA.x * k_earthM;
  float hm = i.pos.z * i.size.z * propGrow() * k_propStand * exag;
  en -= k_propSun.xy / k_propSun.z * hm;
  float2 ll = propOffsetLL(ll0, en);
  float gv = max(groundHeight(ll, 0.0), 0.0);
  float3 n = unitOf(ll.x, ll.y);
  float3 p = center + n * (1.0 + gv * terrainA.x + 1.5 / k_earthM);
  VSOutProp o;
  o.clip = mul(viewProj, float4(p, 1.0));
  o.col = float3(0.0, 0.0, 0.0);
  o.nl = float3(0.0, 0.0, 1.0);
  o.up = 0.0;
  return o;
}

float4 PSPropShadow(VSOutProp i) : SV_TARGET {
  return float4(0.03, 0.035, 0.06, 0.26 * propGrow());
}
)HLSL";

using Microsoft::WRL::ComPtr;

bool compile(const char* entry, const char* target, ID3DBlob** blob,
             std::string& err) {
  ComPtr<ID3DBlob> errors;
  const UINT flags =
#if defined(_DEBUG)
      D3DCOMPILE_DEBUG | D3DCOMPILE_SKIP_OPTIMIZATION;
#else
      D3DCOMPILE_OPTIMIZATION_LEVEL3;
#endif
  const HRESULT hr =
      D3DCompile(k_hlsl, std::strlen(k_hlsl), "globe_gpu.hlsl", nullptr,
                 nullptr, entry, target, flags, 0, blob, &errors);
  if (FAILED(hr)) {
    if (errors) {
      err.assign(static_cast<const char*>(errors->GetBufferPointer()),
                 static_cast<std::size_t>(errors->GetBufferSize()));
    } else {
      err = "D3DCompile failed";
    }
    return false;
  }
  return true;
}

}  // namespace

GlobeGpu::~GlobeGpu() {
  if (cb_upload_ && cb_mapped_) {
    cb_upload_->Unmap(0, nullptr);
    cb_mapped_ = nullptr;
  }
}

bool GlobeGpu::try_init(ID3D12Device* device) {
  if (!device) {
    return false;
  }
  ready_ = false;
  if (!create_root_signature(device)) {
    return false;
  }
  if (!create_psos(device)) {
    return false;
  }

  D3D12_HEAP_PROPERTIES upload{};
  upload.Type = D3D12_HEAP_TYPE_UPLOAD;
  D3D12_RESOURCE_DESC cb_desc{};
  cb_desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
  // Six 256-byte slots: ADM0, ADM1, country outline, region outline,
  // country fill, region fill.
  cb_desc.Width = 256u * static_cast<UINT>(k_cb_slots);
  cb_desc.Height = 1;
  cb_desc.DepthOrArraySize = 1;
  cb_desc.MipLevels = 1;
  cb_desc.SampleDesc.Count = 1;
  cb_desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  if (FAILED(device->CreateCommittedResource(
          &upload, D3D12_HEAP_FLAG_NONE, &cb_desc,
          D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
          IID_PPV_ARGS(&cb_upload_)))) {
    return false;
  }
  if (FAILED(cb_upload_->Map(0, nullptr, &cb_mapped_))) {
    return false;
  }

  D3D12_DESCRIPTOR_HEAP_DESC srv{};
  srv.NumDescriptors = k_texture_slots;
  srv.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
  srv.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
  if (FAILED(device->CreateDescriptorHeap(&srv, IID_PPV_ARGS(&srv_heap_)))) {
    last_error_ = "SRV heap";
    return false;
  }
  srv_stride_ = device->GetDescriptorHandleIncrementSize(
      D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
  for (int slot = 0; slot < k_texture_slots; ++slot) {
    write_null_srv(device, slot);
  }

  D3D12_DESCRIPTOR_HEAP_DESC dsv{};
  dsv.NumDescriptors = 1;
  dsv.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
  dsv.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
  if (FAILED(device->CreateDescriptorHeap(&dsv, IID_PPV_ARGS(&dsv_heap_)))) {
    return false;
  }

  ready_ = true;
  return true;
}

bool GlobeGpu::create_root_signature(ID3D12Device* device) {
  D3D12_DESCRIPTOR_RANGE range{};
  range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
  range.NumDescriptors = k_texture_slots;
  range.BaseShaderRegister = 0;
  range.RegisterSpace = 0;
  range.OffsetInDescriptorsFromTableStart = 0;

  D3D12_ROOT_PARAMETER params[2]{};
  params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
  params[0].Descriptor.ShaderRegister = 0;
  params[0].Descriptor.RegisterSpace = 0;
  params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
  params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
  params[1].DescriptorTable.NumDescriptorRanges = 1;
  params[1].DescriptorTable.pDescriptorRanges = &range;
  params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

  D3D12_STATIC_SAMPLER_DESC samplers[2]{};
  samplers[0].Filter = D3D12_FILTER_ANISOTROPIC;
  samplers[0].MaxAnisotropy = 8;
  samplers[0].AddressU = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
  samplers[0].AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
  samplers[0].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
  samplers[0].MaxLOD = D3D12_FLOAT32_MAX;
  samplers[0].ShaderRegister = 0;
  samplers[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
  samplers[1] = samplers[0];
  samplers[1].AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
  samplers[1].ShaderRegister = 1;

  D3D12_ROOT_SIGNATURE_DESC desc{};
  desc.NumParameters = 2;
  desc.pParameters = params;
  desc.NumStaticSamplers = 2;
  desc.pStaticSamplers = samplers;
  desc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

  ComPtr<ID3DBlob> sig;
  ComPtr<ID3DBlob> err;
  if (FAILED(D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1,
                                         &sig, &err))) {
    if (err) {
      last_error_.assign(static_cast<const char*>(err->GetBufferPointer()),
                         err->GetBufferSize());
    }
    return false;
  }
  return SUCCEEDED(device->CreateRootSignature(
      0, sig->GetBufferPointer(), sig->GetBufferSize(), IID_PPV_ARGS(&root_)));
}

bool GlobeGpu::create_psos(ID3D12Device* device) {
  std::string err;
  ComPtr<ID3DBlob> vs;
  ComPtr<ID3DBlob> vs_line;
  ComPtr<ID3DBlob> ps_sphere;
  ComPtr<ID3DBlob> ps_line;
  ComPtr<ID3DBlob> ps_highlight;
  ComPtr<ID3DBlob> vs_color;
  ComPtr<ID3DBlob> vs_billboard;
  ComPtr<ID3DBlob> ps_space_body;
  ComPtr<ID3DBlob> ps_space_emissive;
  ComPtr<ID3DBlob> ps_space_glow;
  ComPtr<ID3DBlob> ps_space_line;
  ComPtr<ID3DBlob> ps_space_ring;
  ComPtr<ID3DBlob> ps_space_point;
  ComPtr<ID3DBlob> vs_patch;
  ComPtr<ID3DBlob> vs_highlight;
  ComPtr<ID3DBlob> ps_patch;
  ComPtr<ID3DBlob> vs_thick;
  ComPtr<ID3DBlob> ps_thick;
  auto fail = [&](const char* entry) {
    last_error_ = std::string(entry) + ": " + err;
    return false;
  };
  if (!compile("VSMain", "vs_5_0", &vs, err)) {
    return fail("VSMain");
  }
  if (!compile("VSPatch", "vs_5_0", &vs_patch, err)) {
    return fail("VSPatch");
  }
  if (!compile("VSHighlight", "vs_5_0", &vs_highlight, err)) {
    return fail("VSHighlight");
  }
  if (!compile("PSPatch", "ps_5_0", &ps_patch, err)) {
    return fail("PSPatch");
  }
  if (!compile("VSThick", "vs_5_0", &vs_thick, err)) {
    return fail("VSThick");
  }
  if (!compile("PSThick", "ps_5_0", &ps_thick, err)) {
    return fail("PSThick");
  }
  if (!compile("VSLine", "vs_5_0", &vs_line, err)) {
    return fail("VSLine");
  }
  if (!compile("PSSphere", "ps_5_0", &ps_sphere, err)) {
    return fail("PSSphere");
  }
  if (!compile("PSLine", "ps_5_0", &ps_line, err)) {
    return fail("PSLine");
  }
  if (!compile("PSHighlight", "ps_5_0", &ps_highlight, err)) {
    return fail("PSHighlight");
  }
  if (!compile("VSColor", "vs_5_0", &vs_color, err)) {
    return fail("VSColor");
  }
  if (!compile("VSSpaceBillboard", "vs_5_0", &vs_billboard, err)) {
    return fail("VSSpaceBillboard");
  }
  if (!compile("PSSpaceBody", "ps_5_0", &ps_space_body, err)) {
    return fail("PSSpaceBody");
  }
  if (!compile("PSSpaceEmissive", "ps_5_0", &ps_space_emissive, err)) {
    return fail("PSSpaceEmissive");
  }
  if (!compile("PSSpaceGlow", "ps_5_0", &ps_space_glow, err)) {
    return fail("PSSpaceGlow");
  }
  if (!compile("PSSpaceLine", "ps_5_0", &ps_space_line, err)) {
    return fail("PSSpaceLine");
  }
  if (!compile("PSSpaceRing", "ps_5_0", &ps_space_ring, err)) {
    return fail("PSSpaceRing");
  }
  if (!compile("PSSpacePoint", "ps_5_0", &ps_space_point, err)) {
    return fail("PSSpacePoint");
  }

  D3D12_INPUT_ELEMENT_DESC layout[] = {
      {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0,
       D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
      {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12,
       D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
  };
  D3D12_INPUT_ELEMENT_DESC layout_color[] = {
      {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0,
       D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
      {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12,
       D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
      {"COLOR", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 24,
       D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
  };

  auto fill_base = [&](D3D12_GRAPHICS_PIPELINE_STATE_DESC& pso) {
    std::memset(&pso, 0, sizeof(pso));
    pso.pRootSignature = root_.Get();
    pso.BlendState.RenderTarget[0].RenderTargetWriteMask =
        D3D12_COLOR_WRITE_ENABLE_ALL;
    pso.SampleMask = UINT_MAX;
    pso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    pso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    pso.RasterizerState.DepthClipEnable = TRUE;
    pso.RasterizerState.FrontCounterClockwise = FALSE;
    pso.DepthStencilState.DepthEnable = TRUE;
    pso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
    pso.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
    pso.InputLayout = {layout, 2};
    pso.NumRenderTargets = 1;
    pso.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
    pso.DSVFormat = DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
    pso.SampleDesc.Count = 1;
  };

  D3D12_GRAPHICS_PIPELINE_STATE_DESC sphere{};
  fill_base(sphere);
  sphere.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
  sphere.PS = {ps_sphere->GetBufferPointer(), ps_sphere->GetBufferSize()};
  sphere.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
  // Mark Earth pixels in stencil so border lines cannot draw in the void.
  sphere.DepthStencilState.StencilEnable = TRUE;
  sphere.DepthStencilState.StencilReadMask = 0xff;
  sphere.DepthStencilState.StencilWriteMask = 0xff;
  sphere.DepthStencilState.FrontFace.StencilFunc = D3D12_COMPARISON_FUNC_ALWAYS;
  sphere.DepthStencilState.FrontFace.StencilDepthFailOp =
      D3D12_STENCIL_OP_KEEP;
  sphere.DepthStencilState.FrontFace.StencilPassOp = D3D12_STENCIL_OP_REPLACE;
  sphere.DepthStencilState.FrontFace.StencilFailOp = D3D12_STENCIL_OP_KEEP;
  sphere.DepthStencilState.BackFace = sphere.DepthStencilState.FrontFace;
  if (FAILED(device->CreateGraphicsPipelineState(&sphere,
                                                 IID_PPV_ARGS(&pso_sphere_)))) {
    last_error_ = "sphere PSO";
    return false;
  }

  D3D12_GRAPHICS_PIPELINE_STATE_DESC patch = sphere;
  patch.VS = {vs_patch->GetBufferPointer(), vs_patch->GetBufferSize()};
  patch.PS = {ps_patch->GetBufferPointer(), ps_patch->GetBufferSize()};
  if (FAILED(device->CreateGraphicsPipelineState(&patch,
                                                 IID_PPV_ARGS(&pso_patch_)))) {
    last_error_ = "patch PSO";
    return false;
  }

  D3D12_GRAPHICS_PIPELINE_STATE_DESC lines{};
  fill_base(lines);
  lines.VS = {vs_line->GetBufferPointer(), vs_line->GetBufferSize()};
  lines.PS = {ps_line->GetBufferPointer(), ps_line->GetBufferSize()};
  lines.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE;
  lines.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
  // Depth off: chords sit inside the sphere and would lose face borders to the
  // mesh. Stencil keeps strokes on the Earth disk; PSLine rejects far-side
  // source segments that freckle the silhouette.
  lines.DepthStencilState.DepthEnable = FALSE;
  lines.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
  lines.DepthStencilState.StencilEnable = TRUE;
  // Only the Earth bit: prop shadows set bit 2 (see the shadow PSO).
  lines.DepthStencilState.StencilReadMask = 0x01;
  lines.DepthStencilState.StencilWriteMask = 0;
  lines.DepthStencilState.FrontFace.StencilFunc = D3D12_COMPARISON_FUNC_EQUAL;
  lines.DepthStencilState.FrontFace.StencilDepthFailOp = D3D12_STENCIL_OP_KEEP;
  lines.DepthStencilState.FrontFace.StencilPassOp = D3D12_STENCIL_OP_KEEP;
  lines.DepthStencilState.FrontFace.StencilFailOp = D3D12_STENCIL_OP_KEEP;
  lines.DepthStencilState.BackFace = lines.DepthStencilState.FrontFace;
  lines.RasterizerState.DepthBias = 0;
  lines.RasterizerState.SlopeScaledDepthBias = 0.f;
  if (FAILED(device->CreateGraphicsPipelineState(&lines,
                                                 IID_PPV_ARGS(&pso_lines_)))) {
    return false;
  }

  // Selection shell: translucent fill and opaque ribbon. Depth less-equal
  // with a small bias so the shell (r ~ 1.004..1.012) wins against the Earth
  // mesh and still loses to the sun, which is far closer. Stencil keeps the
  // larger shell from painting a halo past the limb. Depth write stays off so
  // fill and outline don't occlude each other — draw order does.
  D3D12_GRAPHICS_PIPELINE_STATE_DESC highlight = lines;
  highlight.VS = {vs_highlight->GetBufferPointer(), vs_highlight->GetBufferSize()};
  highlight.PS = {ps_highlight->GetBufferPointer(), ps_highlight->GetBufferSize()};
  highlight.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
  // Shells are draped on the relief by VSHighlight and lifted toward the
  // camera; stencil keeps them on the Earth disk and PSHighlight drops the
  // far hemisphere, so no depth test (relief would chop the fill up close).
  highlight.DepthStencilState.DepthEnable = FALSE;
  highlight.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
  highlight.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
  highlight.RasterizerState.DepthBias = -10000;
  highlight.RasterizerState.SlopeScaledDepthBias = -3.f;
  highlight.RasterizerState.DepthBiasClamp = 0.f;
  highlight.BlendState.RenderTarget[0].BlendEnable = TRUE;
  highlight.BlendState.RenderTarget[0].SrcBlend = D3D12_BLEND_SRC_ALPHA;
  highlight.BlendState.RenderTarget[0].DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
  highlight.BlendState.RenderTarget[0].BlendOp = D3D12_BLEND_OP_ADD;
  highlight.BlendState.RenderTarget[0].SrcBlendAlpha = D3D12_BLEND_ONE;
  highlight.BlendState.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
  highlight.BlendState.RenderTarget[0].BlendOpAlpha = D3D12_BLEND_OP_ADD;
  highlight.BlendState.RenderTarget[0].RenderTargetWriteMask =
      D3D12_COLOR_WRITE_ENABLE_ALL;
  if (FAILED(device->CreateGraphicsPipelineState(
          &highlight, IID_PPV_ARGS(&pso_highlight_)))) {
    last_error_ = "highlight PSO";
    return false;
  }

  D3D12_GRAPHICS_PIPELINE_STATE_DESC thick = highlight;
  thick.VS = {vs_thick->GetBufferPointer(), vs_thick->GetBufferSize()};
  thick.PS = {ps_thick->GetBufferPointer(), ps_thick->GetBufferSize()};
  thick.InputLayout = {layout_color, 3};
  thick.RasterizerState.DepthBias = 0;
  thick.RasterizerState.SlopeScaledDepthBias = 0.f;
  if (FAILED(device->CreateGraphicsPipelineState(&thick,
                                                 IID_PPV_ARGS(&pso_thick_)))) {
    last_error_ = "thick line PSO";
    return false;
  }

  D3D12_GRAPHICS_PIPELINE_STATE_DESC space_body{};
  fill_base(space_body);
  space_body.VS = {vs_billboard->GetBufferPointer(),
                   vs_billboard->GetBufferSize()};
  space_body.PS = {ps_space_body->GetBufferPointer(),
                   ps_space_body->GetBufferSize()};
  space_body.InputLayout = {layout_color, 3};
  space_body.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
  if (FAILED(device->CreateGraphicsPipelineState(
          &space_body, IID_PPV_ARGS(&pso_space_body_)))) {
    return false;
  }

  D3D12_GRAPHICS_PIPELINE_STATE_DESC space_emissive = space_body;
  space_emissive.PS = {ps_space_emissive->GetBufferPointer(),
                       ps_space_emissive->GetBufferSize()};
  if (FAILED(device->CreateGraphicsPipelineState(
          &space_emissive, IID_PPV_ARGS(&pso_space_emissive_)))) {
    return false;
  }

  D3D12_GRAPHICS_PIPELINE_STATE_DESC space_glow = space_body;
  space_glow.PS = {ps_space_glow->GetBufferPointer(),
                   ps_space_glow->GetBufferSize()};
  space_glow.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
  space_glow.BlendState.RenderTarget[0].BlendEnable = TRUE;
  space_glow.BlendState.RenderTarget[0].SrcBlend = D3D12_BLEND_ONE;
  space_glow.BlendState.RenderTarget[0].DestBlend = D3D12_BLEND_ONE;
  space_glow.BlendState.RenderTarget[0].BlendOp = D3D12_BLEND_OP_ADD;
  space_glow.BlendState.RenderTarget[0].SrcBlendAlpha = D3D12_BLEND_ONE;
  space_glow.BlendState.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_ONE;
  space_glow.BlendState.RenderTarget[0].BlendOpAlpha = D3D12_BLEND_OP_ADD;
  space_glow.BlendState.RenderTarget[0].RenderTargetWriteMask =
      D3D12_COLOR_WRITE_ENABLE_ALL;
  if (FAILED(device->CreateGraphicsPipelineState(
          &space_glow, IID_PPV_ARGS(&pso_space_glow_)))) {
    return false;
  }

  D3D12_GRAPHICS_PIPELINE_STATE_DESC space_line{};
  fill_base(space_line);
  space_line.VS = {vs_color->GetBufferPointer(), vs_color->GetBufferSize()};
  space_line.PS = {ps_space_line->GetBufferPointer(),
                   ps_space_line->GetBufferSize()};
  space_line.InputLayout = {layout_color, 3};
  space_line.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE;
  space_line.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
  if (FAILED(device->CreateGraphicsPipelineState(
          &space_line, IID_PPV_ARGS(&pso_space_line_)))) {
    return false;
  }

  // Saturn ring annulus: real 3D triangles depth-tested against sphere impostors.
  D3D12_GRAPHICS_PIPELINE_STATE_DESC space_ring{};
  fill_base(space_ring);
  space_ring.VS = {vs_color->GetBufferPointer(), vs_color->GetBufferSize()};
  space_ring.PS = {ps_space_ring->GetBufferPointer(),
                   ps_space_ring->GetBufferSize()};
  space_ring.InputLayout = {layout_color, 3};
  space_ring.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
  space_ring.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
  if (FAILED(device->CreateGraphicsPipelineState(
          &space_ring, IID_PPV_ARGS(&pso_space_ring_)))) {
    return false;
  }

  D3D12_GRAPHICS_PIPELINE_STATE_DESC space_point{};
  fill_base(space_point);
  space_point.VS = {vs_color->GetBufferPointer(), vs_color->GetBufferSize()};
  space_point.PS = {ps_space_point->GetBufferPointer(),
                    ps_space_point->GetBufferSize()};
  space_point.InputLayout = {layout_color, 3};
  space_point.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT;
  space_point.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
  if (FAILED(device->CreateGraphicsPipelineState(
          &space_point, IID_PPV_ARGS(&pso_space_point_)))) {
    return false;
  }

  // Map props (buildings, trees): a unit mesh in slot 0 and one instance per
  // prop in slot 1. Optional: without them the map is drawn as before.
  ComPtr<ID3DBlob> vs_prop;
  ComPtr<ID3DBlob> ps_prop;
  ComPtr<ID3DBlob> vs_prop_shadow;
  ComPtr<ID3DBlob> ps_prop_shadow;
  if (!compile("VSProp", "vs_5_0", &vs_prop, err) || !compile("PSProp", "ps_5_0", &ps_prop, err) ||
      !compile("VSPropShadow", "vs_5_0", &vs_prop_shadow, err) ||
      !compile("PSPropShadow", "ps_5_0", &ps_prop_shadow, err)) {
    last_error_ = "props: " + err;
    return true;
  }
  D3D12_INPUT_ELEMENT_DESC layout_prop[] = {
      {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0,
       D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
      {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12,
       D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
      {"TEXCOORD", 4, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 0,
       D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
      {"TEXCOORD", 5, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 16,
       D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
      {"TEXCOORD", 6, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 32,
       D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
  };
  D3D12_GRAPHICS_PIPELINE_STATE_DESC prop{};
  fill_base(prop);
  prop.VS = {vs_prop->GetBufferPointer(), vs_prop->GetBufferSize()};
  prop.PS = {ps_prop->GetBufferPointer(), ps_prop->GetBufferSize()};
  prop.InputLayout = {layout_prop, 5};
  prop.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
  prop.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
  if (FAILED(device->CreateGraphicsPipelineState(&prop, IID_PPV_ARGS(&pso_prop_)))) {
    last_error_ = "prop PSO";
    pso_prop_.Reset();
    return true;
  }
  // Shadows: blended onto the ground, depth tested but not written, pulled
  // toward the camera so the relief does not chop them. Stencil bit 2 marks
  // a pixel as shadowed once (the Earth bit 1 stays for the line passes,
  // which only read bit 1).
  D3D12_GRAPHICS_PIPELINE_STATE_DESC shadow = prop;
  shadow.VS = {vs_prop_shadow->GetBufferPointer(), vs_prop_shadow->GetBufferSize()};
  shadow.PS = {ps_prop_shadow->GetBufferPointer(), ps_prop_shadow->GetBufferSize()};
  shadow.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
  shadow.RasterizerState.DepthBias = -2000;
  shadow.RasterizerState.SlopeScaledDepthBias = -2.f;
  shadow.RasterizerState.DepthBiasClamp = 0.f;
  shadow.DepthStencilState.StencilEnable = TRUE;
  shadow.DepthStencilState.StencilReadMask = 0x02;
  shadow.DepthStencilState.StencilWriteMask = 0x02;
  shadow.DepthStencilState.FrontFace.StencilFunc = D3D12_COMPARISON_FUNC_EQUAL;
  shadow.DepthStencilState.FrontFace.StencilPassOp = D3D12_STENCIL_OP_INVERT;
  shadow.DepthStencilState.FrontFace.StencilFailOp = D3D12_STENCIL_OP_KEEP;
  shadow.DepthStencilState.FrontFace.StencilDepthFailOp = D3D12_STENCIL_OP_KEEP;
  shadow.DepthStencilState.BackFace = shadow.DepthStencilState.FrontFace;
  shadow.BlendState.RenderTarget[0].BlendEnable = TRUE;
  shadow.BlendState.RenderTarget[0].SrcBlend = D3D12_BLEND_SRC_ALPHA;
  shadow.BlendState.RenderTarget[0].DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
  shadow.BlendState.RenderTarget[0].BlendOp = D3D12_BLEND_OP_ADD;
  shadow.BlendState.RenderTarget[0].SrcBlendAlpha = D3D12_BLEND_ZERO;
  shadow.BlendState.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_ONE;
  shadow.BlendState.RenderTarget[0].BlendOpAlpha = D3D12_BLEND_OP_ADD;
  if (FAILED(device->CreateGraphicsPipelineState(&shadow,
                                                 IID_PPV_ARGS(&pso_prop_shadow_)))) {
    last_error_ = "prop shadow PSO";
    pso_prop_.Reset();
    pso_prop_shadow_.Reset();
  }
  return true;
}

bool GlobeGpu::create_depth(ID3D12Device* device, int width, int height) {
  if (width <= 0 || height <= 0) {
    return false;
  }
  if (depth_ && depth_w_ == width && depth_h_ == height) {
    return true;
  }
  depth_.Reset();
  depth_w_ = width;
  depth_h_ = height;

  // Typeless resource + typed DSV: required for D32S8 on many D3D12 devices.
  D3D12_CLEAR_VALUE clear{};
  clear.Format = DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
  clear.DepthStencil.Depth = 1.f;
  clear.DepthStencil.Stencil = 0;

  D3D12_HEAP_PROPERTIES heap{};
  heap.Type = D3D12_HEAP_TYPE_DEFAULT;
  D3D12_RESOURCE_DESC desc{};
  desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
  desc.Width = static_cast<UINT64>(width);
  desc.Height = static_cast<UINT>(height);
  desc.DepthOrArraySize = 1;
  desc.MipLevels = 1;
  desc.Format = DXGI_FORMAT_R32G8X24_TYPELESS;
  desc.SampleDesc.Count = 1;
  desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;

  if (FAILED(device->CreateCommittedResource(
          &heap, D3D12_HEAP_FLAG_NONE, &desc,
          D3D12_RESOURCE_STATE_DEPTH_WRITE, &clear, IID_PPV_ARGS(&depth_)))) {
    return false;
  }
  D3D12_DEPTH_STENCIL_VIEW_DESC dsv{};
  dsv.Format = DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
  dsv.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
  device->CreateDepthStencilView(
      depth_.Get(), &dsv, dsv_heap_->GetCPUDescriptorHandleForHeapStart());
  return true;
}

void GlobeGpu::resize(ID3D12Device* device, int width, int height) {
  if (!ready_ || !device) {
    return;
  }
  (void)create_depth(device, width, height);
}

bool GlobeGpu::upload_mesh(ID3D12Device* device,
                           ID3D12GraphicsCommandList* list,
                           ID3D12CommandQueue* queue, GpuMesh& mesh,
                           const void* vb_data, UINT vb_bytes,
                           const void* ib_data, UINT ib_bytes,
                           UINT index_count, UINT stride) {
  (void)queue;
  if (!device || !list || vb_bytes == 0 || ib_bytes == 0 || index_count == 0 ||
      stride == 0) {
    mesh = {};
    return false;
  }

  mesh = {};
  mesh.vb_bytes = vb_bytes;
  mesh.ib_bytes = ib_bytes;
  mesh.index_count = index_count;
  mesh.stride = stride;

  D3D12_HEAP_PROPERTIES upload_heap{};
  upload_heap.Type = D3D12_HEAP_TYPE_UPLOAD;
  D3D12_HEAP_PROPERTIES default_heap{};
  default_heap.Type = D3D12_HEAP_TYPE_DEFAULT;

  D3D12_RESOURCE_DESC vb_desc{};
  vb_desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
  vb_desc.Width = vb_bytes;
  vb_desc.Height = 1;
  vb_desc.DepthOrArraySize = 1;
  vb_desc.MipLevels = 1;
  vb_desc.SampleDesc.Count = 1;
  vb_desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

  D3D12_RESOURCE_DESC ib_desc = vb_desc;
  ib_desc.Width = ib_bytes;

  if (FAILED(device->CreateCommittedResource(
          &default_heap, D3D12_HEAP_FLAG_NONE, &vb_desc,
          D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&mesh.vb)))) {
    return false;
  }
  if (FAILED(device->CreateCommittedResource(
          &default_heap, D3D12_HEAP_FLAG_NONE, &ib_desc,
          D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&mesh.ib)))) {
    return false;
  }

  const UINT64 upload_bytes =
      static_cast<UINT64>(vb_bytes) + static_cast<UINT64>(ib_bytes);
  D3D12_RESOURCE_DESC up_desc = vb_desc;
  up_desc.Width = upload_bytes;
  if (FAILED(device->CreateCommittedResource(
          &upload_heap, D3D12_HEAP_FLAG_NONE, &up_desc,
          D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
          IID_PPV_ARGS(&mesh.upload)))) {
    return false;
  }

  void* mapped = nullptr;
  if (FAILED(mesh.upload->Map(0, nullptr, &mapped))) {
    return false;
  }
  auto* bytes = static_cast<std::uint8_t*>(mapped);
  std::memcpy(bytes, vb_data, vb_bytes);
  std::memcpy(bytes + vb_bytes, ib_data, ib_bytes);
  mesh.upload->Unmap(0, nullptr);

  list->CopyBufferRegion(mesh.vb.Get(), 0, mesh.upload.Get(), 0, vb_bytes);
  list->CopyBufferRegion(mesh.ib.Get(), 0, mesh.upload.Get(), vb_bytes,
                         ib_bytes);

  D3D12_RESOURCE_BARRIER barriers[2]{};
  barriers[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
  barriers[0].Transition.pResource = mesh.vb.Get();
  barriers[0].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
  barriers[0].Transition.StateAfter =
      D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER;
  barriers[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
  barriers[1] = barriers[0];
  barriers[1].Transition.pResource = mesh.ib.Get();
  barriers[1].Transition.StateAfter = D3D12_RESOURCE_STATE_INDEX_BUFFER;
  list->ResourceBarrier(2, barriers);

  mesh.vbv.BufferLocation = mesh.vb->GetGPUVirtualAddress();
  mesh.vbv.StrideInBytes = stride;
  mesh.vbv.SizeInBytes = vb_bytes;
  mesh.ibv.BufferLocation = mesh.ib->GetGPUVirtualAddress();
  mesh.ibv.Format = DXGI_FORMAT_R32_UINT;
  mesh.ibv.SizeInBytes = ib_bytes;
  return true;
}

bool GlobeGpu::upload_points(ID3D12Device* device,
                             ID3D12GraphicsCommandList* list,
                             ID3D12CommandQueue* queue, GpuMesh& mesh,
                             const void* vb_data, UINT vb_bytes,
                             UINT vertex_count, UINT stride) {
  (void)queue;
  if (!device || !list || vb_bytes == 0 || vertex_count == 0 || stride == 0) {
    mesh = {};
    return false;
  }
  mesh = {};
  mesh.vb_bytes = vb_bytes;
  mesh.vertex_count = vertex_count;
  mesh.stride = stride;

  D3D12_HEAP_PROPERTIES upload_heap{};
  upload_heap.Type = D3D12_HEAP_TYPE_UPLOAD;
  D3D12_HEAP_PROPERTIES default_heap{};
  default_heap.Type = D3D12_HEAP_TYPE_DEFAULT;

  D3D12_RESOURCE_DESC vb_desc{};
  vb_desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
  vb_desc.Width = vb_bytes;
  vb_desc.Height = 1;
  vb_desc.DepthOrArraySize = 1;
  vb_desc.MipLevels = 1;
  vb_desc.SampleDesc.Count = 1;
  vb_desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

  if (FAILED(device->CreateCommittedResource(
          &default_heap, D3D12_HEAP_FLAG_NONE, &vb_desc,
          D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&mesh.vb)))) {
    return false;
  }
  if (FAILED(device->CreateCommittedResource(
          &upload_heap, D3D12_HEAP_FLAG_NONE, &vb_desc,
          D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
          IID_PPV_ARGS(&mesh.upload)))) {
    return false;
  }
  void* mapped = nullptr;
  if (FAILED(mesh.upload->Map(0, nullptr, &mapped))) {
    return false;
  }
  std::memcpy(mapped, vb_data, vb_bytes);
  mesh.upload->Unmap(0, nullptr);
  list->CopyBufferRegion(mesh.vb.Get(), 0, mesh.upload.Get(), 0, vb_bytes);

  D3D12_RESOURCE_BARRIER barrier{};
  barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
  barrier.Transition.pResource = mesh.vb.Get();
  barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
  barrier.Transition.StateAfter =
      D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER;
  barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
  list->ResourceBarrier(1, &barrier);

  mesh.vbv.BufferLocation = mesh.vb->GetGPUVirtualAddress();
  mesh.vbv.StrideInBytes = stride;
  mesh.vbv.SizeInBytes = vb_bytes;
  return true;
}

void GlobeGpu::set_sphere(ID3D12Device* device,
                          ID3D12GraphicsCommandList* upload_list,
                          ID3D12CommandQueue* queue,
                          std::span<const GlobeGpuVertex> vertices,
                          std::span<const std::uint32_t> indices) {
  upload_mesh(device, upload_list, queue, sphere_, vertices.data(),
              static_cast<UINT>(vertices.size() * sizeof(GlobeGpuVertex)),
              indices.data(),
              static_cast<UINT>(indices.size() * sizeof(std::uint32_t)),
              static_cast<UINT>(indices.size()), sizeof(GlobeGpuVertex));
}

void GlobeGpu::set_border_lines(ID3D12Device* device,
                                ID3D12GraphicsCommandList* upload_list,
                                ID3D12CommandQueue* queue,
                                std::span<const GlobeGpuVertex> positions,
                                std::span<const std::uint32_t> indices) {
  upload_mesh(device, upload_list, queue, borders_, positions.data(),
              static_cast<UINT>(positions.size() * sizeof(GlobeGpuVertex)),
              indices.data(),
              static_cast<UINT>(indices.size() * sizeof(std::uint32_t)),
              static_cast<UINT>(indices.size()), sizeof(GlobeGpuVertex));
}

void GlobeGpu::set_adm1_lines(ID3D12Device* device,
                              ID3D12GraphicsCommandList* upload_list,
                              ID3D12CommandQueue* queue,
                              std::span<const GlobeGpuVertex> positions,
                              std::span<const std::uint32_t> indices) {
  upload_mesh(device, upload_list, queue, adm1_, positions.data(),
              static_cast<UINT>(positions.size() * sizeof(GlobeGpuVertex)),
              indices.data(),
              static_cast<UINT>(indices.size() * sizeof(std::uint32_t)),
              static_cast<UINT>(indices.size()), sizeof(GlobeGpuVertex));
}

void GlobeGpu::set_country_hl_lines(ID3D12Device* device,
                                    ID3D12GraphicsCommandList* upload_list,
                                    ID3D12CommandQueue* queue,
                                    std::span<const GlobeGpuColorVertex> positions,
                                    std::span<const std::uint32_t> indices) {
  // Screen-width ribbon (see VSThick).
  upload_mesh(device, upload_list, queue, country_hl_, positions.data(),
              static_cast<UINT>(positions.size() * sizeof(GlobeGpuColorVertex)),
              indices.data(),
              static_cast<UINT>(indices.size() * sizeof(std::uint32_t)),
              static_cast<UINT>(indices.size()), sizeof(GlobeGpuColorVertex));
}

void GlobeGpu::set_region_hl_lines(ID3D12Device* device,
                                   ID3D12GraphicsCommandList* upload_list,
                                   ID3D12CommandQueue* queue,
                                   std::span<const GlobeGpuColorVertex> positions,
                                   std::span<const std::uint32_t> indices) {
  upload_mesh(device, upload_list, queue, region_hl_, positions.data(),
              static_cast<UINT>(positions.size() * sizeof(GlobeGpuColorVertex)),
              indices.data(),
              static_cast<UINT>(indices.size() * sizeof(std::uint32_t)),
              static_cast<UINT>(indices.size()), sizeof(GlobeGpuColorVertex));
}

void GlobeGpu::set_country_fill(ID3D12Device* device,
                                ID3D12GraphicsCommandList* upload_list,
                                ID3D12CommandQueue* queue,
                                std::span<const GlobeGpuVertex> positions,
                                std::span<const std::uint32_t> indices) {
  upload_mesh(device, upload_list, queue, country_fill_, positions.data(),
              static_cast<UINT>(positions.size() * sizeof(GlobeGpuVertex)),
              indices.data(),
              static_cast<UINT>(indices.size() * sizeof(std::uint32_t)),
              static_cast<UINT>(indices.size()), sizeof(GlobeGpuVertex));
}

void GlobeGpu::set_region_fill(ID3D12Device* device,
                               ID3D12GraphicsCommandList* upload_list,
                               ID3D12CommandQueue* queue,
                               std::span<const GlobeGpuVertex> positions,
                               std::span<const std::uint32_t> indices) {
  upload_mesh(device, upload_list, queue, region_fill_, positions.data(),
              static_cast<UINT>(positions.size() * sizeof(GlobeGpuVertex)),
              indices.data(),
              static_cast<UINT>(indices.size() * sizeof(std::uint32_t)),
              static_cast<UINT>(indices.size()), sizeof(GlobeGpuVertex));
}

void GlobeGpu::set_player_hl_lines(ID3D12Device* device,
                                   ID3D12GraphicsCommandList* upload_list,
                                   ID3D12CommandQueue* queue,
                                   std::span<const GlobeGpuColorVertex> positions,
                                   std::span<const std::uint32_t> indices) {
  upload_mesh(device, upload_list, queue, player_hl_, positions.data(),
              static_cast<UINT>(positions.size() * sizeof(GlobeGpuColorVertex)),
              indices.data(),
              static_cast<UINT>(indices.size() * sizeof(std::uint32_t)),
              static_cast<UINT>(indices.size()), sizeof(GlobeGpuColorVertex));
}

void GlobeGpu::set_player_fill(ID3D12Device* device,
                               ID3D12GraphicsCommandList* upload_list,
                               ID3D12CommandQueue* queue,
                               std::span<const GlobeGpuVertex> positions,
                               std::span<const std::uint32_t> indices) {
  upload_mesh(device, upload_list, queue, player_fill_, positions.data(),
              static_cast<UINT>(positions.size() * sizeof(GlobeGpuVertex)),
              indices.data(),
              static_cast<UINT>(indices.size() * sizeof(std::uint32_t)),
              static_cast<UINT>(indices.size()), sizeof(GlobeGpuVertex));
}

void GlobeGpu::clear_player_hl() { player_hl_.index_count = 0; }
void GlobeGpu::clear_player_fill() { player_fill_.index_count = 0; }

void GlobeGpu::clear_country_hl() { country_hl_.index_count = 0; }
void GlobeGpu::clear_region_hl() { region_hl_.index_count = 0; }
void GlobeGpu::clear_country_fill() { country_fill_.index_count = 0; }
void GlobeGpu::clear_region_fill() { region_fill_.index_count = 0; }

void GlobeGpu::set_space_stars(ID3D12Device* device,
                               ID3D12GraphicsCommandList* upload_list,
                               ID3D12CommandQueue* queue,
                               std::span<const GlobeGpuColorVertex> points) {
  upload_points(device, upload_list, queue, space_stars_, points.data(),
                static_cast<UINT>(points.size() * sizeof(GlobeGpuColorVertex)),
                static_cast<UINT>(points.size()), sizeof(GlobeGpuColorVertex));
}

void GlobeGpu::set_space_orbits(ID3D12Device* device,
                                ID3D12GraphicsCommandList* upload_list,
                                ID3D12CommandQueue* queue,
                                std::span<const GlobeGpuColorVertex> vertices,
                                std::span<const std::uint32_t> indices) {
  upload_mesh(device, upload_list, queue, space_orbits_, vertices.data(),
              static_cast<UINT>(vertices.size() * sizeof(GlobeGpuColorVertex)),
              indices.data(),
              static_cast<UINT>(indices.size() * sizeof(std::uint32_t)),
              static_cast<UINT>(indices.size()), sizeof(GlobeGpuColorVertex));
}

void GlobeGpu::clear_space_orbits() { space_orbits_.index_count = 0; }

void GlobeGpu::write_null_srv(ID3D12Device* device, int slot) {
  D3D12_SHADER_RESOURCE_VIEW_DESC desc{};
  desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
  desc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
  desc.Texture2D.MipLevels = 1;
  D3D12_CPU_DESCRIPTOR_HANDLE h = srv_heap_->GetCPUDescriptorHandleForHeapStart();
  h.ptr += static_cast<SIZE_T>(slot) * srv_stride_;
  device->CreateShaderResourceView(nullptr, &desc, h);
}

bool GlobeGpu::set_texture(ID3D12Device* device,
                           ID3D12GraphicsCommandList* upload_list,
                           GlobeTextureSlot slot, DXGI_FORMAT format, int width,
                           int height, std::span<const GlobeGpuTextureMip> mips) {
  const int index = static_cast<int>(slot);
  if (!ready_ || !device || !upload_list || index < 0 ||
      index >= k_texture_slots || width <= 0 || height <= 0 || mips.empty()) {
    return false;
  }
  Texture& tex = textures_[index];
  tex = {};

  D3D12_RESOURCE_DESC desc{};
  desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
  desc.Width = static_cast<UINT64>(width);
  desc.Height = static_cast<UINT>(height);
  desc.DepthOrArraySize = 1;
  desc.MipLevels = static_cast<UINT16>(mips.size());
  desc.Format = format;
  desc.SampleDesc.Count = 1;
  desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
  D3D12_HEAP_PROPERTIES def{};
  def.Type = D3D12_HEAP_TYPE_DEFAULT;
  if (FAILED(device->CreateCommittedResource(&def, D3D12_HEAP_FLAG_NONE, &desc,
                                             D3D12_RESOURCE_STATE_COPY_DEST,
                                             nullptr, IID_PPV_ARGS(&tex.resource)))) {
    last_error_ = "create terrain texture";
    return false;
  }

  const UINT count = static_cast<UINT>(mips.size());
  std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> layouts(count);
  std::vector<UINT> rows(count);
  std::vector<UINT64> row_bytes(count);
  UINT64 total = 0;
  device->GetCopyableFootprints(&desc, 0, count, 0, layouts.data(), rows.data(),
                                row_bytes.data(), &total);
  D3D12_HEAP_PROPERTIES up{};
  up.Type = D3D12_HEAP_TYPE_UPLOAD;
  D3D12_RESOURCE_DESC buf{};
  buf.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
  buf.Width = total;
  buf.Height = 1;
  buf.DepthOrArraySize = 1;
  buf.MipLevels = 1;
  buf.SampleDesc.Count = 1;
  buf.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  if (FAILED(device->CreateCommittedResource(&up, D3D12_HEAP_FLAG_NONE, &buf,
                                             D3D12_RESOURCE_STATE_GENERIC_READ,
                                             nullptr, IID_PPV_ARGS(&tex.upload)))) {
    last_error_ = "terrain texture upload buffer";
    tex = {};
    return false;
  }
  std::uint8_t* mapped = nullptr;
  if (FAILED(tex.upload->Map(0, nullptr, reinterpret_cast<void**>(&mapped)))) {
    tex = {};
    return false;
  }
  for (UINT m = 0; m < count; ++m) {
    const GlobeGpuTextureMip& src = mips[m];
    const std::size_t copy = std::min<std::size_t>(src.row_pitch,
                                                   static_cast<std::size_t>(row_bytes[m]));
    const UINT n_rows = std::min<UINT>(rows[m], static_cast<UINT>(src.rows));
    for (UINT r = 0; r < n_rows; ++r) {
      std::memcpy(mapped + layouts[m].Offset +
                      static_cast<std::size_t>(r) * layouts[m].Footprint.RowPitch,
                  static_cast<const std::uint8_t*>(src.data) +
                      static_cast<std::size_t>(r) * src.row_pitch,
                  copy);
    }
  }
  tex.upload->Unmap(0, nullptr);
  for (UINT m = 0; m < count; ++m) {
    D3D12_TEXTURE_COPY_LOCATION dst{};
    dst.pResource = tex.resource.Get();
    dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    dst.SubresourceIndex = m;
    D3D12_TEXTURE_COPY_LOCATION srcl{};
    srcl.pResource = tex.upload.Get();
    srcl.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    srcl.PlacedFootprint = layouts[m];
    upload_list->CopyTextureRegion(&dst, 0, 0, 0, &srcl, nullptr);
  }
  D3D12_RESOURCE_BARRIER barrier{};
  barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
  barrier.Transition.pResource = tex.resource.Get();
  barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
  barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE |
                                  D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
  barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
  upload_list->ResourceBarrier(1, &barrier);

  D3D12_SHADER_RESOURCE_VIEW_DESC view{};
  view.Format = format;
  view.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
  view.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
  view.Texture2D.MipLevels = count;
  D3D12_CPU_DESCRIPTOR_HANDLE h = srv_heap_->GetCPUDescriptorHandleForHeapStart();
  h.ptr += static_cast<SIZE_T>(index) * srv_stride_;
  device->CreateShaderResourceView(tex.resource.Get(), &view, h);
  return true;
}

bool GlobeGpu::has_texture(GlobeTextureSlot slot) const noexcept {
  const int index = static_cast<int>(slot);
  return index >= 0 && index < k_texture_slots && textures_[index].resource;
}

namespace {

// Unit box (x, y in -0.5..0.5, z in 0..1), walls and roof, flat normals.
void add_prop_box(std::vector<GlobeGpuVertex>& v, std::vector<std::uint32_t>& idx) {
  const auto quad = [&](const float (&p)[4][3], float nx, float ny, float nz) {
    const auto base = static_cast<std::uint32_t>(v.size());
    for (const auto& q : p) {
      v.push_back({q[0], q[1], q[2], nx, ny, nz});
    }
    idx.insert(idx.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
  };
  constexpr float h = 0.5f;
  quad({{-h, -h, 1}, {h, -h, 1}, {h, h, 1}, {-h, h, 1}}, 0, 0, 1);     // roof
  quad({{-h, -h, 0}, {h, -h, 0}, {h, -h, 1}, {-h, -h, 1}}, 0, -1, 0);  // south
  quad({{h, h, 0}, {-h, h, 0}, {-h, h, 1}, {h, h, 1}}, 0, 1, 0);       // north
  quad({{h, -h, 0}, {h, h, 0}, {h, h, 1}, {h, -h, 1}}, 1, 0, 0);       // east
  quad({{-h, h, 0}, {-h, -h, 0}, {-h, -h, 1}, {-h, h, 1}}, -1, 0, 0);  // west
}

// Unit tree crown (diameter 1, height 1): a faceted hexagonal bud on a
// short trunk line, flat shaded.
void add_prop_tree(std::vector<GlobeGpuVertex>& v, std::vector<std::uint32_t>& idx) {
  constexpr int k = 6;
  constexpr float pi = 3.14159265f;
  struct P {
    float x, y, z;
  };
  auto ring = [&](int i, float r, float z, float turn) {
    const float a = (static_cast<float>(i) + turn) / k * 2.f * pi;
    return P{r * std::cos(a), r * std::sin(a), z};
  };
  const auto tri = [&](P a, P b, P c) {
    const float ux = b.x - a.x, uy = b.y - a.y, uz = b.z - a.z;
    const float vx = c.x - a.x, vy = c.y - a.y, vz = c.z - a.z;
    float nx = uy * vz - uz * vy;
    float ny = uz * vx - ux * vz;
    float nz = ux * vy - uy * vx;
    const float len = std::sqrt(nx * nx + ny * ny + nz * nz);
    if (len > 0.f) {
      nx /= len;
      ny /= len;
      nz /= len;
    }
    // Face outward (away from the crown's axis, or up).
    const float cx = (a.x + b.x + c.x) / 3.f;
    const float cy = (a.y + b.y + c.y) / 3.f;
    const float cz = (a.z + b.z + c.z) / 3.f;
    if (nx * cx + ny * cy + nz * (cz - 0.55f) < 0.f) {
      nx = -nx;
      ny = -ny;
      nz = -nz;
    }
    const auto base = static_cast<std::uint32_t>(v.size());
    for (const P& p : {a, b, c}) {
      v.push_back({p.x, p.y, p.z, nx, ny, nz});
    }
    idx.insert(idx.end(), {base, base + 1, base + 2});
  };
  const P foot{0.f, 0.f, 0.f};
  const P top{0.f, 0.f, 1.f};
  for (int i = 0; i < k; ++i) {
    const P a0 = ring(i, 0.30f, 0.18f, 0.f);
    const P a1 = ring(i + 1, 0.30f, 0.18f, 0.f);
    const P b0 = ring(i, 0.50f, 0.45f, 0.5f);
    const P b1 = ring(i + 1, 0.50f, 0.45f, 0.5f);
    const P c0 = ring(i, 0.38f, 0.78f, 0.f);
    const P c1 = ring(i + 1, 0.38f, 0.78f, 0.f);
    tri(foot, a1, a0);
    tri(a0, a1, b0);
    tri(a1, b1, b0);
    tri(b0, b1, c1);
    tri(b0, c1, c0);
    tri(c0, c1, top);
  }
}

}  // namespace

void GlobeGpu::set_props(ID3D12Device* device, ID3D12GraphicsCommandList* upload_list,
                         ID3D12CommandQueue* queue,
                         std::span<const GlobeGpuPropInstance> props,
                         std::uint32_t building_count) {
  if (!pso_prop_ || !pso_prop_shadow_ || props.empty()) {
    clear_props();
    return;
  }
  if (prop_mesh_.index_count == 0) {
    std::vector<GlobeGpuVertex> verts;
    std::vector<std::uint32_t> indices;
    add_prop_box(verts, indices);
    prop_box_indices_ = static_cast<UINT>(indices.size());
    prop_tree_first_vertex_ = static_cast<UINT>(verts.size());
    std::vector<std::uint32_t> tree_idx;
    add_prop_tree(verts, tree_idx);
    for (auto& i : tree_idx) {
      i -= prop_tree_first_vertex_;  // drawn with a base vertex
    }
    prop_tree_indices_ = static_cast<UINT>(tree_idx.size());
    indices.insert(indices.end(), tree_idx.begin(), tree_idx.end());
    if (!upload_mesh(device, upload_list, queue, prop_mesh_, verts.data(),
                     static_cast<UINT>(verts.size() * sizeof(GlobeGpuVertex)), indices.data(),
                     static_cast<UINT>(indices.size() * sizeof(std::uint32_t)),
                     static_cast<UINT>(indices.size()), sizeof(GlobeGpuVertex))) {
      prop_mesh_ = {};
      return;
    }
  }
  if (!upload_points(device, upload_list, queue, props_, props.data(),
                     static_cast<UINT>(props.size_bytes()), static_cast<UINT>(props.size()),
                     sizeof(GlobeGpuPropInstance))) {
    props_ = {};
    return;
  }
  prop_buildings_ = std::min<UINT>(building_count, static_cast<UINT>(props.size()));
}

void GlobeGpu::clear_props() {
  props_.vertex_count = 0;
  prop_buildings_ = 0;
}

void GlobeGpu::set_patch_grid(ID3D12Device* device,
                              ID3D12GraphicsCommandList* upload_list,
                              ID3D12CommandQueue* queue, int cells) {
  cells = std::max(2, cells);
  std::vector<GlobeGpuVertex> verts;
  std::vector<std::uint32_t> indices;
  verts.reserve(static_cast<std::size_t>(cells + 1) * (cells + 1));
  for (int y = 0; y <= cells; ++y) {
    for (int x = 0; x <= cells; ++x) {
      verts.push_back({static_cast<float>(x) / cells,
                       static_cast<float>(y) / cells, 0.f, 0.f, 0.f, 1.f});
    }
  }
  const auto at = [cells](int x, int y) {
    return static_cast<std::uint32_t>(y * (cells + 1) + x);
  };
  for (int y = 0; y < cells; ++y) {
    for (int x = 0; x < cells; ++x) {
      indices.insert(indices.end(), {at(x, y), at(x + 1, y), at(x, y + 1),
                                     at(x + 1, y), at(x + 1, y + 1), at(x, y + 1)});
    }
  }
  upload_mesh(device, upload_list, queue, patch_, verts.data(),
              static_cast<UINT>(verts.size() * sizeof(GlobeGpuVertex)),
              indices.data(),
              static_cast<UINT>(indices.size() * sizeof(std::uint32_t)),
              static_cast<UINT>(indices.size()), sizeof(GlobeGpuVertex));
}

void GlobeGpu::set_sector_lines(ID3D12Device* device,
                                ID3D12GraphicsCommandList* upload_list,
                                ID3D12CommandQueue* queue,
                                std::span<const GlobeGpuColorVertex> vertices,
                                std::span<const std::uint32_t> indices) {
  upload_mesh(device, upload_list, queue, sector_lines_, vertices.data(),
              static_cast<UINT>(vertices.size() * sizeof(GlobeGpuColorVertex)),
              indices.data(),
              static_cast<UINT>(indices.size() * sizeof(std::uint32_t)),
              static_cast<UINT>(indices.size()), sizeof(GlobeGpuColorVertex));
}

void GlobeGpu::clear_sector_lines() { sector_lines_.index_count = 0; }

void GlobeGpu::set_admin_lines(ID3D12Device* device,
                               ID3D12GraphicsCommandList* upload_list,
                               ID3D12CommandQueue* queue,
                               std::span<const GlobeGpuColorVertex> vertices,
                               std::span<const std::uint32_t> indices) {
  if (vertices.empty() || indices.empty()) {
    admin_lines_.index_count = 0;
    return;
  }
  upload_mesh(device, upload_list, queue, admin_lines_, vertices.data(),
              static_cast<UINT>(vertices.size() * sizeof(GlobeGpuColorVertex)),
              indices.data(),
              static_cast<UINT>(indices.size() * sizeof(std::uint32_t)),
              static_cast<UINT>(indices.size()), sizeof(GlobeGpuColorVertex));
}

void GlobeGpu::clear_admin_lines() { admin_lines_.index_count = 0; }

void GlobeGpu::set_state_lines(ID3D12Device* device,
                               ID3D12GraphicsCommandList* upload_list,
                               ID3D12CommandQueue* queue,
                               std::span<const GlobeGpuColorVertex> vertices,
                               std::span<const std::uint32_t> indices) {
  if (vertices.empty() || indices.empty()) {
    state_lines_.index_count = 0;
    return;
  }
  upload_mesh(device, upload_list, queue, state_lines_, vertices.data(),
              static_cast<UINT>(vertices.size() * sizeof(GlobeGpuColorVertex)),
              indices.data(),
              static_cast<UINT>(indices.size() * sizeof(std::uint32_t)),
              static_cast<UINT>(indices.size()), sizeof(GlobeGpuColorVertex));
}

void GlobeGpu::release_staging() {
  for (GpuMesh* mesh :
       {&sphere_, &borders_, &adm1_, &country_hl_, &region_hl_, &country_fill_,
        &region_fill_, &player_hl_, &player_fill_, &space_stars_, &space_orbits_, &space_sun_,
        &space_sun_glow_, &space_bodies_, &space_rings_, &patch_, &sector_lines_,
        &admin_lines_, &state_lines_}) {
    mesh->upload.Reset();
  }
  for (Texture& tex : textures_) {
    tex.upload.Reset();
  }
}

void GlobeGpu::set_space_sun(ID3D12Device* device,
                             ID3D12GraphicsCommandList* upload_list,
                             ID3D12CommandQueue* queue,
                             std::span<const GlobeGpuColorVertex> vertices,
                             std::span<const std::uint32_t> indices) {
  upload_mesh(device, upload_list, queue, space_sun_, vertices.data(),
              static_cast<UINT>(vertices.size() * sizeof(GlobeGpuColorVertex)),
              indices.data(),
              static_cast<UINT>(indices.size() * sizeof(std::uint32_t)),
              static_cast<UINT>(indices.size()), sizeof(GlobeGpuColorVertex));
}

void GlobeGpu::set_space_sun_glow(ID3D12Device* device,
                                  ID3D12GraphicsCommandList* upload_list,
                                  ID3D12CommandQueue* queue,
                                  std::span<const GlobeGpuColorVertex> vertices,
                                  std::span<const std::uint32_t> indices) {
  upload_mesh(device, upload_list, queue, space_sun_glow_, vertices.data(),
              static_cast<UINT>(vertices.size() * sizeof(GlobeGpuColorVertex)),
              indices.data(),
              static_cast<UINT>(indices.size() * sizeof(std::uint32_t)),
              static_cast<UINT>(indices.size()), sizeof(GlobeGpuColorVertex));
}

void GlobeGpu::set_space_bodies(ID3D12Device* device,
                                ID3D12GraphicsCommandList* upload_list,
                                ID3D12CommandQueue* queue,
                                std::span<const GlobeGpuColorVertex> vertices,
                                std::span<const std::uint32_t> indices) {
  upload_mesh(device, upload_list, queue, space_bodies_, vertices.data(),
              static_cast<UINT>(vertices.size() * sizeof(GlobeGpuColorVertex)),
              indices.data(),
              static_cast<UINT>(indices.size() * sizeof(std::uint32_t)),
              static_cast<UINT>(indices.size()), sizeof(GlobeGpuColorVertex));
}

void GlobeGpu::set_space_rings(ID3D12Device* device,
                               ID3D12GraphicsCommandList* upload_list,
                               ID3D12CommandQueue* queue,
                               std::span<const GlobeGpuColorVertex> vertices,
                               std::span<const std::uint32_t> indices) {
  upload_mesh(device, upload_list, queue, space_rings_, vertices.data(),
              static_cast<UINT>(vertices.size() * sizeof(GlobeGpuColorVertex)),
              indices.data(),
              static_cast<UINT>(indices.size() * sizeof(std::uint32_t)),
              static_cast<UINT>(indices.size()), sizeof(GlobeGpuColorVertex));
}

void GlobeGpu::record(ID3D12GraphicsCommandList* cmd,
                      D3D12_CPU_DESCRIPTOR_HANDLE rtv, int width, int height,
                      const GlobeGpuConstants& constants, bool draw_adm1,
                      bool clear_color) {
  if (!ready_ || !cmd || !depth_ || width <= 0 || height <= 0 || !cb_mapped_) {
    return;
  }

  struct alignas(256) Packed {
    float view_proj[16];
    float eye[3];
    float radius_sq;
    float light[3];
    float ambient;
    float albedo[3];
    float limb;
    float line_color[4];
    float center[3];
    float front_eps;
    float sun_pos[3];
    float pad_sun;
    float terrain_a[4];
    float theater_rect[4];
    float patch_rect[4];
    float misc[4];
    float screen[4];
    float land_rect[4];
  } packed{};
  static_assert(sizeof(Packed) == 256, "globe constants must fit one CB slot");
  std::memcpy(packed.view_proj, constants.view_proj, sizeof(packed.view_proj));
  std::memcpy(packed.eye, constants.eye, sizeof(packed.eye));
  packed.radius_sq = constants.radius_sq;
  std::memcpy(packed.light, constants.light_dir, sizeof(packed.light));
  packed.ambient = constants.ambient;
  std::memcpy(packed.albedo, constants.albedo, sizeof(packed.albedo));
  packed.limb = constants.limb_strength;
  std::memcpy(packed.line_color, constants.line_color,
              sizeof(packed.line_color));
  std::memcpy(packed.center, constants.center, sizeof(packed.center));
  packed.front_eps = constants.front_eps;
  std::memcpy(packed.sun_pos, constants.sun_pos, sizeof(packed.sun_pos));
  const bool terrain_on = constants.terrain_on && has_texture(GlobeTextureSlot::WorldColor) &&
                          has_texture(GlobeTextureSlot::WorldTerrain);
  const bool theater_on = terrain_on && constants.theater_on &&
                          has_texture(GlobeTextureSlot::TheaterColor) &&
                          has_texture(GlobeTextureSlot::TheaterHeight);
  const bool patch_on = terrain_on && constants.patch_on && patch_.index_count > 0;
  packed.pad_sun = constants.region_mode ? 1.f : 0.f;
  packed.terrain_a[0] = constants.lift_per_metre;
  packed.terrain_a[1] = constants.detail;
  packed.terrain_a[2] = constants.highlight_lift;
  packed.terrain_a[3] = constants.relief_exaggeration;
  std::memcpy(packed.theater_rect, constants.theater_rect, sizeof(packed.theater_rect));
  std::memcpy(packed.patch_rect, constants.patch_rect, sizeof(packed.patch_rect));
  packed.misc[0] = theater_on ? 1.f : 0.f;
  packed.misc[1] = patch_on ? 1.f : 0.f;
  packed.misc[2] = constants.sector_line_px;
  packed.misc[3] = terrain_on ? 1.f : 0.f;
  packed.screen[0] = static_cast<float>(width);
  packed.screen[1] = static_cast<float>(height);
  packed.screen[2] = 1.f / static_cast<float>(width);
  packed.screen[3] = 1.f / static_cast<float>(height);
  if (terrain_on && constants.land_on && has_texture(GlobeTextureSlot::LandPatch)) {
    std::memcpy(packed.land_rect, constants.land_rect, sizeof(packed.land_rect));
  }
  std::memcpy(cb_mapped_, &packed, sizeof(packed));

  D3D12_CPU_DESCRIPTOR_HANDLE dsv =
      dsv_heap_->GetCPUDescriptorHandleForHeapStart();
  cmd->OMSetRenderTargets(1, &rtv, FALSE, &dsv);
  if (clear_color) {
    const float clear[4] = {0.024f, 0.031f, 0.055f, 1.f};  // deep space
    cmd->ClearRenderTargetView(rtv, clear, 0, nullptr);
  }
  cmd->ClearDepthStencilView(
      dsv, D3D12_CLEAR_FLAG_DEPTH | D3D12_CLEAR_FLAG_STENCIL, 1.f, 0, 0,
      nullptr);

  D3D12_VIEWPORT vp{};
  vp.Width = static_cast<float>(width);
  vp.Height = static_cast<float>(height);
  vp.MinDepth = 0.f;
  vp.MaxDepth = 1.f;
  cmd->RSSetViewports(1, &vp);
  D3D12_RECT scissor{0, 0, width, height};
  cmd->RSSetScissorRects(1, &scissor);

  cmd->SetGraphicsRootSignature(root_.Get());
  cmd->SetGraphicsRootConstantBufferView(0, cb_upload_->GetGPUVirtualAddress());
  ID3D12DescriptorHeap* heaps[] = {srv_heap_.Get()};
  cmd->SetDescriptorHeaps(1, heaps);
  cmd->SetGraphicsRootDescriptorTable(
      1, srv_heap_->GetGPUDescriptorHandleForHeapStart());

  // World-space backdrop first (depth-tested against Earth afterward).
  // Orbit path lines are intentionally never drawn.
  if (space_stars_.vertex_count > 0 && pso_space_point_) {
    cmd->SetPipelineState(pso_space_point_.Get());
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_POINTLIST);
    cmd->IASetVertexBuffers(0, 1, &space_stars_.vbv);
    cmd->DrawInstanced(space_stars_.vertex_count, 1, 0, 0);
  }
  // Bodies first so sphere-impostor depth is in the Z-buffer before rings.
  if (space_bodies_.index_count > 0 && pso_space_body_) {
    cmd->SetPipelineState(pso_space_body_.Get());
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cmd->IASetVertexBuffers(0, 1, &space_bodies_.vbv);
    cmd->IASetIndexBuffer(&space_bodies_.ibv);
    cmd->DrawIndexedInstanced(space_bodies_.index_count, 1, 0, 0, 0);
  }
  if (space_rings_.index_count > 0 && pso_space_ring_) {
    cmd->SetPipelineState(pso_space_ring_.Get());
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cmd->IASetVertexBuffers(0, 1, &space_rings_.vbv);
    cmd->IASetIndexBuffer(&space_rings_.ibv);
    cmd->DrawIndexedInstanced(space_rings_.index_count, 1, 0, 0, 0);
  }

  const float adm0[4] = {230.f / 255.f, 235.f / 255.f, 245.f / 255.f, 1.f};
  const float adm1c[4] = {130.f / 255.f, 145.f / 255.f, 160.f / 255.f, 1.f};
  // Match gsg::globe::k_country_outline_color / k_region_outline_color.
  const float country[4] = {1.f, 196.f / 255.f, 64.f / 255.f, 1.f};
  const float region[4] = {64.f / 255.f, 210.f / 255.f, 230.f / 255.f, 1.f};
  // Match gsg::globe::k_country_fill_tint / k_region_fill_tint.
  const float country_fill[4] = {1.f, 148.f / 255.f, 40.f / 255.f,
                                 60.f / 255.f};
  const float region_fill[4] = {64.f / 255.f, 210.f / 255.f, 230.f / 255.f,
                                50.f / 255.f};

  auto* slots = static_cast<std::uint8_t*>(cb_mapped_);
  auto write_slot = [&](int slot, const float color[4], float line_px = -1.f) {
    Packed local = packed;
    std::memcpy(local.line_color, color, sizeof(float) * 4);
    if (line_px > 0.f) {
      local.misc[2] = line_px;
    }
    std::memcpy(slots + static_cast<std::size_t>(slot) * 256u, &local,
                sizeof(Packed));
  };
  // In the region view the state lines are the region borders: brighter.
  const float adm1_region[4] = {205.f / 255.f, 214.f / 255.f, 222.f / 255.f, 1.f};
  write_slot(0, adm0);
  write_slot(1, constants.region_mode ? adm1_region : adm1c);
  // ADM1 lines (PSLine) never clip against the land patch; they only draw
  // while its state lines are off.
  std::memset(slots + 256u + offsetof(Packed, land_rect), 0, sizeof(float) * 4);
  // Selection outlines are thin screen-width lines (VSThick), so they never
  // swamp a country when zoomed in.
  write_slot(2, country, 2.2f);
  write_slot(3, region, 1.6f);
  // Up close the tints would wash over the imagery: keep outlines, fade fills.
  // Fill fades from country zoom on; outlines thin out toward sector zoom.
  // (The ribbon is ~50 km wide, right for the globe and too heavy below.)
  const float fd = std::clamp((constants.detail - 0.05f) / 0.3f, 0.f, 1.f);
  const float fd_s = fd * fd * (3.f - 2.f * fd);
  const float fill_keep = 1.f - 0.9f * fd_s;
  // Screen-width outlines stay readable at every zoom.
  const float line_keep = 1.f - 0.25f * fd_s;
  float country_fill_k[4] = {country_fill[0], country_fill[1], country_fill[2],
                             country_fill[3] * fill_keep};
  float region_fill_k[4] = {region_fill[0], region_fill[1], region_fill[2],
                            region_fill[3] * fill_keep};
  write_slot(4, country_fill_k);
  write_slot(5, region_fill_k);
  // The player's country keeps its own teal tint, so it stays marked while a
  // target is selected in the amber click tint.
  const float player_fill[4] = {64.f / 255.f, 240.f / 255.f, 180.f / 255.f,
                                50.f / 255.f * fill_keep};
  const float player_line[4] = {120.f / 255.f, 255.f / 255.f, 200.f / 255.f,
                                line_keep};
  write_slot(6, player_fill);
  write_slot(7, player_line, 2.2f);
  // Sector borders: pale glassy white, fading in with zoom.
  const float sector_alpha = constants.sector_alpha;
  const float sector_line[4] = {0.84f, 0.86f, 0.85f, 0.9f * sector_alpha};
  write_slot(8, sector_line);
  // State / province borders on the sector map: warm and a little heavier
  // than the sector lines, so each area reads as one block of sectors.
  const float admin_line[4] = {1.f, 0.80f, 0.45f, 0.95f * sector_alpha};
  write_slot(9, admin_line, constants.sector_line_px * 1.25f);
  // Region view: state / province lines, pale and thin.
  const float state_line[4] = {0.93f, 0.93f, 0.88f, 0.8f * constants.state_lines_alpha};
  write_slot(10, state_line, 1.4f);
  // Country borders (PSLine): clipped inside the land patch only while its
  // state lines are showing, since those already trace every border there.
  {
    Packed local = packed;
    std::memcpy(local.line_color, adm0, sizeof(float) * 4);
    if (constants.state_lines_alpha < 0.5f) {
      std::memset(local.land_rect, 0, sizeof(local.land_rect));
    }
    std::memcpy(slots + 11u * 256u, &local, sizeof(Packed));
  }

  cmd->SetGraphicsRootConstantBufferView(0, cb_upload_->GetGPUVirtualAddress());
  cmd->OMSetStencilRef(1);
  if (patch_on && pso_patch_) {
    cmd->SetPipelineState(pso_patch_.Get());
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cmd->IASetVertexBuffers(0, 1, &patch_.vbv);
    cmd->IASetIndexBuffer(&patch_.ibv);
    cmd->DrawIndexedInstanced(patch_.index_count, 1, 0, 0, 0);
  }
  if (sphere_.index_count > 0) {
    cmd->SetPipelineState(pso_sphere_.Get());
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cmd->IASetVertexBuffers(0, 1, &sphere_.vbv);
    cmd->IASetIndexBuffer(&sphere_.ibv);
    cmd->DrawIndexedInstanced(sphere_.index_count, 1, 0, 0, 0);
  }
  // Buildings and trees on the sector map, then their ground shadows.
  if (theater_on && props_.vertex_count > 0 && prop_mesh_.index_count > 0 && pso_prop_ &&
      pso_prop_shadow_ && constants.detail > 0.7f) {
    const UINT trees = props_.vertex_count - prop_buildings_;
    const D3D12_VERTEX_BUFFER_VIEW views[2] = {prop_mesh_.vbv, props_.vbv};
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cmd->IASetVertexBuffers(0, 2, views);
    cmd->IASetIndexBuffer(&prop_mesh_.ibv);
    for (ID3D12PipelineState* pso : {pso_prop_.Get(), pso_prop_shadow_.Get()}) {
      cmd->SetPipelineState(pso);
      cmd->OMSetStencilRef(1);
      if (prop_buildings_ > 0) {
        cmd->DrawIndexedInstanced(prop_box_indices_, prop_buildings_, 0, 0, 0);
      }
      if (trees > 0) {
        cmd->DrawIndexedInstanced(prop_tree_indices_, trees, prop_box_indices_,
                                  static_cast<INT>(prop_tree_first_vertex_), prop_buildings_);
      }
    }
  }

  // Sun after Earth: billboard is cleared of the limb, and sphere-impostor
  // depth keeps the warm disk from losing z-fights to globe mesh overdraw.
  if (space_sun_glow_.index_count > 0 && pso_space_glow_) {
    cmd->SetPipelineState(pso_space_glow_.Get());
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cmd->IASetVertexBuffers(0, 1, &space_sun_glow_.vbv);
    cmd->IASetIndexBuffer(&space_sun_glow_.ibv);
    cmd->DrawIndexedInstanced(space_sun_glow_.index_count, 1, 0, 0, 0);
  }
  if (space_sun_.index_count > 0 && pso_space_emissive_) {
    cmd->SetPipelineState(pso_space_emissive_.Get());
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cmd->IASetVertexBuffers(0, 1, &space_sun_.vbv);
    cmd->IASetIndexBuffer(&space_sun_.ibv);
    cmd->DrawIndexedInstanced(space_sun_.index_count, 1, 0, 0, 0);
  }

  auto draw_slot = [&](GpuMesh& mesh, int slot) {
    if (mesh.index_count == 0) {
      return;
    }
    cmd->SetGraphicsRootConstantBufferView(
        0, cb_upload_->GetGPUVirtualAddress() +
               static_cast<UINT64>(slot) * 256ull);
    cmd->SetPipelineState(pso_lines_.Get());
    cmd->OMSetStencilRef(1);
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_LINELIST);
    cmd->IASetVertexBuffers(0, 1, &mesh.vbv);
    cmd->IASetIndexBuffer(&mesh.ibv);
    cmd->DrawIndexedInstanced(mesh.index_count, 1, 0, 0, 0);
  };

  auto draw_hl_tris = [&](GpuMesh& mesh, int slot) {
    if (mesh.index_count == 0 || !pso_highlight_) {
      return;
    }
    cmd->SetGraphicsRootConstantBufferView(
        0, cb_upload_->GetGPUVirtualAddress() +
               static_cast<UINT64>(slot) * 256ull);
    cmd->SetPipelineState(pso_highlight_.Get());
    cmd->OMSetStencilRef(1);
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cmd->IASetVertexBuffers(0, 1, &mesh.vbv);
    cmd->IASetIndexBuffer(&mesh.ibv);
    cmd->DrawIndexedInstanced(mesh.index_count, 1, 0, 0, 0);
  };

  // Pale borders stay on PSLine (unit sphere). Selection is a shell drawn
  // after them: warm fill, then the thicker outline on top. Region follows
  // country so a selected first-level region still reads inside the tint.
  // Country borders show in the region view too, until the sector map's
  // own state and coast lines take over up close.
  const bool far_lines = constants.sector_alpha < 0.5f;
  if (far_lines) {
    draw_slot(borders_, 11);
    if (draw_adm1 && constants.state_lines_alpha <= 0.f) {
      draw_slot(adm1_, 1);
    }
  }
  if (state_lines_.index_count > 0 && pso_thick_ && constants.state_lines_alpha > 0.f) {
    cmd->SetGraphicsRootConstantBufferView(
        0, cb_upload_->GetGPUVirtualAddress() + 10ull * 256ull);
    cmd->SetPipelineState(pso_thick_.Get());
    cmd->OMSetStencilRef(1);
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cmd->IASetVertexBuffers(0, 1, &state_lines_.vbv);
    cmd->IASetIndexBuffer(&state_lines_.ibv);
    cmd->DrawIndexedInstanced(state_lines_.index_count, 1, 0, 0, 0);
  }
  if (theater_on && sector_lines_.index_count > 0 && pso_thick_ &&
      constants.sector_alpha > 0.f) {
    cmd->SetGraphicsRootConstantBufferView(
        0, cb_upload_->GetGPUVirtualAddress() + 8ull * 256ull);
    cmd->SetPipelineState(pso_thick_.Get());
    cmd->OMSetStencilRef(1);
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cmd->IASetVertexBuffers(0, 1, &sector_lines_.vbv);
    cmd->IASetIndexBuffer(&sector_lines_.ibv);
    cmd->DrawIndexedInstanced(sector_lines_.index_count, 1, 0, 0, 0);
  }
  if (theater_on && admin_lines_.index_count > 0 && pso_thick_ &&
      constants.sector_alpha > 0.f) {
    cmd->SetGraphicsRootConstantBufferView(
        0, cb_upload_->GetGPUVirtualAddress() + 9ull * 256ull);
    cmd->SetPipelineState(pso_thick_.Get());
    cmd->OMSetStencilRef(1);
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cmd->IASetVertexBuffers(0, 1, &admin_lines_.vbv);
    cmd->IASetIndexBuffer(&admin_lines_.ibv);
    cmd->DrawIndexedInstanced(admin_lines_.index_count, 1, 0, 0, 0);
  }
  draw_hl_tris(player_fill_, 6);
  draw_hl_tris(country_fill_, 4);
  draw_hl_tris(region_fill_, 5);
  auto draw_hl_lines = [&](GpuMesh& mesh, int slot) {
    if (mesh.index_count == 0 || !pso_thick_) {
      return;
    }
    cmd->SetGraphicsRootConstantBufferView(
        0, cb_upload_->GetGPUVirtualAddress() + static_cast<UINT64>(slot) * 256ull);
    cmd->SetPipelineState(pso_thick_.Get());
    cmd->OMSetStencilRef(1);
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cmd->IASetVertexBuffers(0, 1, &mesh.vbv);
    cmd->IASetIndexBuffer(&mesh.ibv);
    cmd->DrawIndexedInstanced(mesh.index_count, 1, 0, 0, 0);
  };
  // Outlines also show in the region view, so the country keeps its shape.
  draw_hl_lines(player_hl_, 7);
  draw_hl_lines(country_hl_, 2);
  draw_hl_lines(region_hl_, 3);
}

}  // namespace gsg::render
