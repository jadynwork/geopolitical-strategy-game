#include "hud.hpp"

#include "gsg/text/raster.hpp"
#include "gsg/text/utf8.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <vector>

// stb_truetype is compiled into gsg_text; only its declarations here.
#include "stb_truetype.h"

namespace gsg::tactical::hud {
namespace {

struct MonoFace {
  bool ready = false;
  std::vector<unsigned char> data;
  stbtt_fontinfo info{};
};

MonoFace& mono_face(bool bold) {
  static MonoFace faces[2];
  return faces[bold ? 1 : 0];
}

bool load_face(MonoFace& f, const char* path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    return false;
  }
  f.data.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  if (f.data.empty() ||
      !stbtt_InitFont(&f.info, f.data.data(), stbtt_GetFontOffsetForIndex(f.data.data(), 0))) {
    f.ready = false;
    return false;
  }
  f.ready = true;
  return true;
}

// Rasterize a line with a mono face into a coverage buffer.
void mono_raster(const MonoFace& f, std::string_view text, int px, int& w, int& h,
                 std::vector<std::uint8_t>& cov) {
  const float scale = stbtt_ScaleForPixelHeight(&f.info, static_cast<float>(px));
  int ascent = 0, descent = 0, gap = 0;
  stbtt_GetFontVMetrics(&f.info, &ascent, &descent, &gap);
  const int base = static_cast<int>(std::lround(static_cast<float>(ascent) * scale));
  h = static_cast<int>(std::lround(static_cast<float>(ascent - descent) * scale));
  // Measure.
  std::vector<char32_t> cps;
  std::size_t pos = 0;
  while (pos < text.size()) {
    cps.push_back(gsg::text::next_codepoint(text, pos));
  }
  float pen = 0.f;
  for (char32_t cp : cps) {
    int adv = 0, lsb = 0;
    stbtt_GetCodepointHMetrics(&f.info, static_cast<int>(cp), &adv, &lsb);
    pen += static_cast<float>(adv) * scale;
  }
  w = static_cast<int>(std::ceil(pen)) + 2;
  cov.assign(static_cast<std::size_t>(w * h), 0);
  pen = 0.f;
  std::vector<unsigned char> glyph;
  for (char32_t cp : cps) {
    int adv = 0, lsb = 0;
    stbtt_GetCodepointHMetrics(&f.info, static_cast<int>(cp), &adv, &lsb);
    const float shift = pen - std::floor(pen);
    int x0, y0, x1, y1;
    stbtt_GetCodepointBitmapBoxSubpixel(&f.info, static_cast<int>(cp), scale, scale, shift, 0.f, &x0, &y0, &x1, &y1);
    const int gw = x1 - x0;
    const int gh = y1 - y0;
    if (gw > 0 && gh > 0) {
      glyph.assign(static_cast<std::size_t>(gw * gh), 0);
      stbtt_MakeCodepointBitmapSubpixel(&f.info, glyph.data(), gw, gh, gw, scale, scale, shift, 0.f,
                                        static_cast<int>(cp));
      const int ox = static_cast<int>(std::floor(pen)) + x0;
      const int oy = base + y0;
      for (int yy = 0; yy < gh; ++yy) {
        const int ty = oy + yy;
        if (ty < 0 || ty >= h) continue;
        for (int xx = 0; xx < gw; ++xx) {
          const int tx = ox + xx;
          if (tx < 0 || tx >= w) continue;
          auto& d = cov[static_cast<std::size_t>(ty * w + tx)];
          d = std::max<std::uint8_t>(d, glyph[static_cast<std::size_t>(yy * gw + xx)]);
        }
      }
    }
    pen += static_cast<float>(adv) * scale;
  }
}

inline void blend_px(Image& img, int x, int y, Rgba c, int cover) {
  if (x < 0 || y < 0 || x >= img.width() || y >= img.height() || cover <= 0) {
    return;
  }
  auto& b = img.bytes();
  const std::size_t i = static_cast<std::size_t>(y * img.width() + x) * 4u;
  const int a = c.a * std::min(cover, 255) / 255;
  b[i] = static_cast<std::uint8_t>((c.r * a + b[i] * (255 - a)) / 255);
  b[i + 1] = static_cast<std::uint8_t>((c.g * a + b[i + 1] * (255 - a)) / 255);
  b[i + 2] = static_cast<std::uint8_t>((c.b * a + b[i + 2] * (255 - a)) / 255);
}

}  // namespace

void fill(Image& img, RectI r, Rgba c) {
  const int x0 = std::max(0, r.x);
  const int y0 = std::max(0, r.y);
  const int x1 = std::min(img.width(), r.x + r.w);
  const int y1 = std::min(img.height(), r.y + r.h);
  for (int y = y0; y < y1; ++y) {
    for (int x = x0; x < x1; ++x) {
      blend_px(img, x, y, c, 255);
    }
  }
}

void frame(Image& img, RectI r, Rgba c, int t) {
  fill(img, {r.x, r.y, r.w, t}, c);
  fill(img, {r.x, r.y + r.h - t, r.w, t}, c);
  fill(img, {r.x, r.y + t, t, r.h - 2 * t}, c);
  fill(img, {r.x + r.w - t, r.y + t, t, r.h - 2 * t}, c);
}

void panel(Image& img, RectI r, Rgba fill_c, Rgba edge_c) {
  fill(img, r, fill_c);
  frame(img, r, edge_c, 1);
}

void line(Image& img, float x0, float y0, float x1, float y1, Rgba c, float w) {
  const float minx = std::min(x0, x1) - w - 1.f;
  const float maxx = std::max(x0, x1) + w + 1.f;
  const float miny = std::min(y0, y1) - w - 1.f;
  const float maxy = std::max(y0, y1) + w + 1.f;
  const float dx = x1 - x0;
  const float dy = y1 - y0;
  const float len2 = std::max(1e-6f, dx * dx + dy * dy);
  const float hw = w * 0.5f;
  for (int y = std::max(0, static_cast<int>(miny)); y <= std::min(img.height() - 1, static_cast<int>(maxy)); ++y) {
    for (int x = std::max(0, static_cast<int>(minx)); x <= std::min(img.width() - 1, static_cast<int>(maxx)); ++x) {
      const float px = static_cast<float>(x) + 0.5f;
      const float py = static_cast<float>(y) + 0.5f;
      float t = ((px - x0) * dx + (py - y0) * dy) / len2;
      t = std::clamp(t, 0.f, 1.f);
      const float qx = x0 + dx * t - px;
      const float qy = y0 + dy * t - py;
      const float d = std::sqrt(qx * qx + qy * qy);
      const float cov = std::clamp(hw + 0.5f - d, 0.f, 1.f);
      if (cov > 0.f) {
        blend_px(img, x, y, c, static_cast<int>(cov * 255.f));
      }
    }
  }
}

void polygon(Image& img, const float* xy, int n, Rgba c) {
  float minx = 1e9f, maxx = -1e9f, miny = 1e9f, maxy = -1e9f;
  for (int i = 0; i < n; ++i) {
    minx = std::min(minx, xy[2 * i]);
    maxx = std::max(maxx, xy[2 * i]);
    miny = std::min(miny, xy[2 * i + 1]);
    maxy = std::max(maxy, xy[2 * i + 1]);
  }
  // 4x4 supersampled coverage with an even-odd test.
  for (int y = std::max(0, static_cast<int>(miny)); y <= std::min(img.height() - 1, static_cast<int>(maxy)); ++y) {
    for (int x = std::max(0, static_cast<int>(minx)); x <= std::min(img.width() - 1, static_cast<int>(maxx)); ++x) {
      int inside = 0;
      for (int sy = 0; sy < 4; ++sy) {
        for (int sx = 0; sx < 4; ++sx) {
          const float px = static_cast<float>(x) + (static_cast<float>(sx) + 0.5f) / 4.f;
          const float py = static_cast<float>(y) + (static_cast<float>(sy) + 0.5f) / 4.f;
          bool in = false;
          for (int i = 0, j = n - 1; i < n; j = i++) {
            const float xi = xy[2 * i], yi = xy[2 * i + 1];
            const float xj = xy[2 * j], yj = xy[2 * j + 1];
            if (((yi > py) != (yj > py)) &&
                (px < (xj - xi) * (py - yi) / (yj - yi) + xi)) {
              in = !in;
            }
          }
          inside += in ? 1 : 0;
        }
      }
      if (inside > 0) {
        blend_px(img, x, y, c, inside * 255 / 16);
      }
    }
  }
}

void disc(Image& img, float cx, float cy, float r, Rgba c) {
  for (int y = std::max(0, static_cast<int>(cy - r - 1)); y <= std::min(img.height() - 1, static_cast<int>(cy + r + 1)); ++y) {
    for (int x = std::max(0, static_cast<int>(cx - r - 1)); x <= std::min(img.width() - 1, static_cast<int>(cx + r + 1)); ++x) {
      const float d = std::hypot(static_cast<float>(x) + 0.5f - cx, static_cast<float>(y) + 0.5f - cy);
      const float cov = std::clamp(r + 0.5f - d, 0.f, 1.f);
      blend_px(img, x, y, c, static_cast<int>(cov * 255.f));
    }
  }
}

void ring(Image& img, float cx, float cy, float r, float w, Rgba c) {
  for (int y = std::max(0, static_cast<int>(cy - r - w)); y <= std::min(img.height() - 1, static_cast<int>(cy + r + w)); ++y) {
    for (int x = std::max(0, static_cast<int>(cx - r - w)); x <= std::min(img.width() - 1, static_cast<int>(cx + r + w)); ++x) {
      const float d = std::hypot(static_cast<float>(x) + 0.5f - cx, static_cast<float>(y) + 0.5f - cy);
      const float cov = std::clamp(w * 0.5f + 0.5f - std::fabs(d - r), 0.f, 1.f);
      blend_px(img, x, y, c, static_cast<int>(cov * 255.f));
    }
  }
}

// --- text --------------------------------------------------------------------

bool load_battle_fonts(const char* regular_path, const char* bold_path) {
  const bool a = load_face(mono_face(false), regular_path);
  const bool b = load_face(mono_face(true), bold_path);
  return a && b;
}

const TextCache::Entry& TextCache::get(std::string_view text, int px, bool bold) {
  std::string key = std::to_string(px) + (bold ? "b" : "r");
  key.push_back('|');
  key.append(text);
  auto it = cache_.find(key);
  if (it != cache_.end()) {
    return it->second;
  }
  if (cache_.size() > 4000) {
    cache_.clear();
  }
  Entry e;
  const MonoFace& f = mono_face(bold);
  if (f.ready) {
    mono_raster(f, text, px, e.w, e.h, e.cov);
    return cache_.emplace(std::move(key), std::move(e)).first->second;
  }
  const auto m = gsg::text::measure(text, px);
  e.w = m.width + 2;
  e.h = std::max(1, gsg::text::cell_height(px));
  gsg::text::CoverageBuffer buf(e.w, e.h, 0);
  gsg::text::rasterize(text, buf, 0, 0, 255, px);
  e.cov = std::move(buf.pixels);
  return cache_.emplace(std::move(key), std::move(e)).first->second;
}

int TextCache::draw(Image& img, int x, int y, std::string_view text, int px, Rgba c,
                    bool bold) {
  const bool mono_bold = bold && mono_face(true).ready;
  const Entry& e = get(text, px, mono_bold);
  img.blit_coverage(x, y, e.w, e.h, e.cov.data(), c);
  if (bold && !mono_bold) {
    img.blit_coverage(x + 1, y, e.w, e.h, e.cov.data(), c);
  }
  return e.w - 2 + (bold && !mono_bold ? 1 : 0);
}

int TextCache::width(std::string_view text, int px) { return get(text, px, false).w - 2; }

int TextCache::height(int px) {
  const MonoFace& f = mono_face(false);
  if (f.ready) {
    const float scale = stbtt_ScaleForPixelHeight(&f.info, static_cast<float>(px));
    int ascent = 0, descent = 0, gap = 0;
    stbtt_GetFontVMetrics(&f.info, &ascent, &descent, &gap);
    return static_cast<int>(std::lround(static_cast<float>(ascent - descent) * scale));
  }
  return gsg::text::cell_height(px);
}

// --- icons -------------------------------------------------------------------

void icon(Image& img, Icon which, int x, int y, int size, Rgba c) {
  const float s = static_cast<float>(size);
  const float fx = static_cast<float>(x);
  const float fy = static_cast<float>(y);
  auto P = [&](float u, float v) { return std::pair<float, float>{fx + u * s, fy + v * s}; };
  auto L = [&](float u0, float v0, float u1, float v1, float w) {
    const auto a = P(u0, v0);
    const auto b = P(u1, v1);
    line(img, a.first, a.second, b.first, b.second, c, std::max(1.f, w * s));
  };
  auto poly = [&](std::initializer_list<float> uv) {
    std::vector<float> pts;
    for (auto it = uv.begin(); it != uv.end(); it += 2) {
      pts.push_back(fx + *it * s);
      pts.push_back(fy + *(it + 1) * s);
    }
    polygon(img, pts.data(), static_cast<int>(pts.size() / 2), c);
  };
  switch (which) {
    case Icon::Shield:
      poly({0.5f, 0.05f, 0.9f, 0.2f, 0.85f, 0.55f, 0.5f, 0.95f, 0.15f, 0.55f, 0.1f, 0.2f});
      break;
    case Icon::Warning:
      poly({0.5f, 0.06f, 0.96f, 0.9f, 0.04f, 0.9f});
      L(0.5f, 0.36f, 0.5f, 0.62f, 0.1f);
      disc(img, fx + 0.5f * s, fy + 0.76f * s, 0.06f * s, Rgba{20, 10, 10, 255});
      break;
    case Icon::Crosshair:
      ring(img, fx + 0.5f * s, fy + 0.5f * s, 0.32f * s, std::max(1.2f, 0.08f * s), c);
      L(0.5f, 0.05f, 0.5f, 0.3f, 0.08f);
      L(0.5f, 0.7f, 0.5f, 0.95f, 0.08f);
      L(0.05f, 0.5f, 0.3f, 0.5f, 0.08f);
      L(0.7f, 0.5f, 0.95f, 0.5f, 0.08f);
      break;
    case Icon::Medic:
    case Icon::Plus:
      poly({0.38f, 0.1f, 0.62f, 0.1f, 0.62f, 0.38f, 0.9f, 0.38f, 0.9f, 0.62f, 0.62f, 0.62f,
            0.62f, 0.9f, 0.38f, 0.9f, 0.38f, 0.62f, 0.1f, 0.62f, 0.1f, 0.38f, 0.38f, 0.38f});
      break;
    case Icon::Eye:
      ring(img, fx + 0.5f * s, fy + 0.5f * s, 0.14f * s, std::max(1.2f, 0.1f * s), c);
      L(0.05f, 0.5f, 0.3f, 0.28f, 0.07f);
      L(0.3f, 0.28f, 0.7f, 0.28f, 0.07f);
      L(0.7f, 0.28f, 0.95f, 0.5f, 0.07f);
      L(0.05f, 0.5f, 0.3f, 0.72f, 0.07f);
      L(0.3f, 0.72f, 0.7f, 0.72f, 0.07f);
      L(0.7f, 0.72f, 0.95f, 0.5f, 0.07f);
      break;
    case Icon::Burst:
      for (int i = 0; i < 8; ++i) {
        const float a = 6.2831853f * static_cast<float>(i) / 8.f;
        L(0.5f + std::cos(a) * 0.15f, 0.5f + std::sin(a) * 0.15f,
          0.5f + std::cos(a) * 0.45f, 0.5f + std::sin(a) * 0.45f, 0.08f);
      }
      break;
    case Icon::Grenade:
      disc(img, fx + 0.5f * s, fy + 0.6f * s, 0.3f * s, c);
      poly({0.38f, 0.12f, 0.62f, 0.12f, 0.62f, 0.32f, 0.38f, 0.32f});
      L(0.62f, 0.18f, 0.85f, 0.3f, 0.07f);
      break;
    case Icon::Medkit:
      poly({0.08f, 0.28f, 0.92f, 0.28f, 0.92f, 0.88f, 0.08f, 0.88f});
      L(0.35f, 0.28f, 0.35f, 0.14f, 0.08f);
      L(0.35f, 0.14f, 0.65f, 0.14f, 0.08f);
      L(0.65f, 0.14f, 0.65f, 0.28f, 0.08f);
      {
        const Rgba k{12, 22, 32, 255};
        line(img, fx + 0.5f * s, fy + 0.4f * s, fx + 0.5f * s, fy + 0.76f * s, k, 0.12f * s);
        line(img, fx + 0.32f * s, fy + 0.58f * s, fx + 0.68f * s, fy + 0.58f * s, k, 0.12f * s);
      }
      break;
    case Icon::Reload: {
      const int steps = 12;
      for (int i = 0; i < steps; ++i) {
        const float a0 = 0.6f + 5.f * static_cast<float>(i) / steps;
        const float a1 = 0.6f + 5.f * static_cast<float>(i + 1) / steps;
        L(0.5f + std::cos(a0) * 0.35f, 0.5f + std::sin(a0) * 0.35f,
          0.5f + std::cos(a1) * 0.35f, 0.5f + std::sin(a1) * 0.35f, 0.09f);
      }
      poly({0.62f, 0.05f, 0.9f, 0.22f, 0.6f, 0.36f});
      break;
    }
    case Icon::Clock:
      ring(img, fx + 0.5f * s, fy + 0.5f * s, 0.38f * s, std::max(1.2f, 0.09f * s), c);
      L(0.5f, 0.5f, 0.5f, 0.25f, 0.08f);
      L(0.5f, 0.5f, 0.7f, 0.6f, 0.08f);
      break;
    case Icon::Arrow:
      L(0.1f, 0.5f, 0.7f, 0.5f, 0.14f);
      poly({0.55f, 0.22f, 0.95f, 0.5f, 0.55f, 0.78f});
      break;
    case Icon::Boot:
      // Two footprints.
      for (int k = 0; k < 2; ++k) {
        const float ox = k == 0 ? 0.12f : 0.52f;
        const float oy = k == 0 ? 0.32f : 0.05f;
        poly({ox + 0.08f, oy + 0.0f, ox + 0.26f, oy + 0.02f, ox + 0.3f, oy + 0.3f, ox + 0.24f, oy + 0.42f,
              ox + 0.08f, oy + 0.42f, ox + 0.02f, oy + 0.24f});
        disc(img, fx + (ox + 0.16f) * s, fy + (oy + 0.55f) * s, 0.09f * s, c);
      }
      break;
    case Icon::Chevrons:
      L(0.2f, 0.3f, 0.5f, 0.12f, 0.1f);
      L(0.5f, 0.12f, 0.8f, 0.3f, 0.1f);
      L(0.2f, 0.55f, 0.5f, 0.37f, 0.1f);
      L(0.5f, 0.37f, 0.8f, 0.55f, 0.1f);
      L(0.2f, 0.8f, 0.5f, 0.62f, 0.1f);
      L(0.5f, 0.62f, 0.8f, 0.8f, 0.1f);
      break;
    case Icon::Swords:
      L(0.12f, 0.12f, 0.88f, 0.88f, 0.12f);
      L(0.88f, 0.12f, 0.12f, 0.88f, 0.12f);
      L(0.62f, 0.86f, 0.86f, 0.62f, 0.1f);
      L(0.14f, 0.62f, 0.38f, 0.86f, 0.1f);
      break;
    case Icon::Ammo:
      for (int i = 0; i < 3; ++i) {
        const float u = 0.18f + 0.26f * static_cast<float>(i);
        poly({u, 0.35f, u + 0.08f, 0.12f, u + 0.16f, 0.35f, u + 0.16f, 0.9f, u, 0.9f});
      }
      break;
    case Icon::Truck:
      poly({0.05f, 0.3f, 0.62f, 0.3f, 0.62f, 0.72f, 0.05f, 0.72f});
      poly({0.62f, 0.42f, 0.82f, 0.42f, 0.95f, 0.58f, 0.95f, 0.72f, 0.62f, 0.72f});
      disc(img, fx + 0.25f * s, fy + 0.78f * s, 0.11f * s, c);
      disc(img, fx + 0.78f * s, fy + 0.78f * s, 0.11f * s, c);
      break;
  }
}

}  // namespace gsg::tactical::hud
