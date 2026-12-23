#include "hud.hpp"

#include "gsg/text/raster.hpp"
#include "gsg/text/utf8.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace gsg::tactical::hud {
namespace {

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
  // Coverage accumulates in alpha, so a HUD drawn on a transparent image is
  // premultiplied and composites over the GPU battle view (fix log item 23).
  // Over an opaque image alpha stays 255 and nothing changes.
  b[i + 3] = static_cast<std::uint8_t>(a + b[i + 3] * (255 - a) / 255);
}

// Text coverage, blended like blend_px.
void blit_text(Image& img, int x0, int y0, int w, int h, const std::uint8_t* cov, Rgba c) {
  for (int row = 0; row < h; ++row) {
    for (int col = 0; col < w; ++col) {
      const std::uint8_t k = cov[static_cast<std::size_t>(row * w + col)];
      if (k != 0) {
        blend_px(img, x0 + col, y0 + row, c, k);
      }
    }
  }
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

const TextCache::Entry& TextCache::get(std::string_view text, int px) {
  std::string key = std::to_string(px);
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
  const gsg::text::ScopedFace face(gsg::text::Face::Ui);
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
  const Entry& e = get(text, px);
  blit_text(img, x, y, e.w, e.h, e.cov.data(), c);
  const int strike = bold ? std::max(1, px / 24) : 0;
  for (int i = 1; i <= strike; ++i) {
    blit_text(img, x + i, y, e.w, e.h, e.cov.data(), c);
  }
  return e.w - 2 + strike;
}

int TextCache::width(std::string_view text, int px) { return get(text, px).w - 2; }

int TextCache::height(int px) {
  const gsg::text::ScopedFace face(gsg::text::Face::Ui);
  return gsg::text::cell_height(px);
}

// --- pictures ----------------------------------------------------------------

void picture(Image& img, RectI r, const Image& p, float light, bool grey) {
  if (r.w <= 0 || r.h <= 0 || p.width() <= 0 || p.height() <= 0) {
    return;
  }
  for (int y = 0; y < r.h; ++y) {
    const float v = (static_cast<float>(y) + 0.5f) * static_cast<float>(p.height()) / static_cast<float>(r.h) - 0.5f;
    const int y0 = std::clamp(static_cast<int>(std::floor(v)), 0, p.height() - 1);
    const int y1 = std::min(y0 + 1, p.height() - 1);
    const float fy = std::clamp(v - static_cast<float>(y0), 0.f, 1.f);
    for (int x = 0; x < r.w; ++x) {
      const float u = (static_cast<float>(x) + 0.5f) * static_cast<float>(p.width()) / static_cast<float>(r.w) - 0.5f;
      const int x0 = std::clamp(static_cast<int>(std::floor(u)), 0, p.width() - 1);
      const int x1 = std::min(x0 + 1, p.width() - 1);
      const float fx = std::clamp(u - static_cast<float>(x0), 0.f, 1.f);
      const Rgba a = p.get(x0, y0), b = p.get(x1, y0), c = p.get(x0, y1), d = p.get(x1, y1);
      const auto blend = [&](std::uint8_t q00, std::uint8_t q10, std::uint8_t q01, std::uint8_t q11) {
        const float top = static_cast<float>(q00) + (static_cast<float>(q10) - static_cast<float>(q00)) * fx;
        const float low = static_cast<float>(q01) + (static_cast<float>(q11) - static_cast<float>(q01)) * fx;
        return top + (low - top) * fy;
      };
      float red = blend(a.r, b.r, c.r, d.r);
      float green = blend(a.g, b.g, c.g, d.g);
      float blue = blend(a.b, b.b, c.b, d.b);
      if (grey) {
        red = green = blue = 0.3f * red + 0.59f * green + 0.11f * blue;
      }
      const auto lit = [light](float k) { return static_cast<std::uint8_t>(std::clamp(k * light, 0.f, 255.f)); };
      blend_px(img, r.x + x, r.y + y, {lit(red), lit(green), lit(blue), 255}, 255);
    }
  }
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
    case Icon::Arrow:
      poly({0.08f, 0.36f, 0.5f, 0.36f, 0.5f, 0.12f, 0.94f, 0.5f, 0.5f, 0.88f, 0.5f, 0.64f, 0.08f, 0.64f});
      break;
    case Icon::Crosshair:
      ring(img, fx + 0.5f * s, fy + 0.5f * s, 0.32f * s, std::max(1.2f, 0.08f * s), c);
      L(0.5f, 0.06f, 0.5f, 0.32f, 0.08f);
      L(0.5f, 0.68f, 0.5f, 0.94f, 0.08f);
      L(0.06f, 0.5f, 0.32f, 0.5f, 0.08f);
      L(0.68f, 0.5f, 0.94f, 0.5f, 0.08f);
      disc(img, fx + 0.5f * s, fy + 0.5f * s, 0.06f * s, c);
      break;
    case Icon::Burst:
      // Three bullets in flight.
      for (int i = 0; i < 3; ++i) {
        const float v = 0.2f + 0.3f * static_cast<float>(i);
        const float u = i == 1 ? 0.18f : 0.f;
        poly({0.42f + u, v - 0.075f, 0.64f + u, v - 0.075f, 0.76f + u, v, 0.64f + u, v + 0.075f, 0.42f + u, v + 0.075f});
        L(0.06f + u, v, 0.3f + u, v, 0.06f);
      }
      break;
    case Icon::Eye: {
      // Two arcs that meet at the corners, and the pupil.
      constexpr int k_steps = 10;
      for (int i = 0; i < k_steps; ++i) {
        const float a0 = static_cast<float>(i) / k_steps, a1 = static_cast<float>(i + 1) / k_steps;
        const float h0 = 0.27f * std::sin(a0 * 3.14159f), h1 = 0.27f * std::sin(a1 * 3.14159f);
        L(0.05f + 0.9f * a0, 0.5f - h0, 0.05f + 0.9f * a1, 0.5f - h1, 0.08f);
        L(0.05f + 0.9f * a0, 0.5f + h0, 0.05f + 0.9f * a1, 0.5f + h1, 0.08f);
      }
      disc(img, fx + 0.5f * s, fy + 0.5f * s, 0.14f * s, c);
      break;
    }
    case Icon::Grenade:
      disc(img, fx + 0.45f * s, fy + 0.63f * s, 0.3f * s, c);
      poly({0.34f, 0.16f, 0.56f, 0.16f, 0.56f, 0.36f, 0.34f, 0.36f});
      L(0.56f, 0.2f, 0.76f, 0.24f, 0.08f);
      L(0.76f, 0.24f, 0.8f, 0.5f, 0.08f);
      break;
    case Icon::Medkit:
      poly({0.36f, 0.08f, 0.64f, 0.08f, 0.64f, 0.36f, 0.92f, 0.36f, 0.92f, 0.64f, 0.64f, 0.64f,
            0.64f, 0.92f, 0.36f, 0.92f, 0.36f, 0.64f, 0.08f, 0.64f, 0.08f, 0.36f, 0.36f, 0.36f});
      break;
    case Icon::Reload: {
      const int steps = 14;
      for (int i = 0; i < steps; ++i) {
        const float a0 = 0.35f + 4.9f * static_cast<float>(i) / steps;
        const float a1 = 0.35f + 4.9f * static_cast<float>(i + 1) / steps;
        L(0.5f + std::cos(a0) * 0.34f, 0.5f + std::sin(a0) * 0.34f,
          0.5f + std::cos(a1) * 0.34f, 0.5f + std::sin(a1) * 0.34f, 0.1f);
      }
      poly({0.6f, 0.02f, 0.92f, 0.2f, 0.62f, 0.42f});
      break;
    }
    case Icon::Skip:
      poly({0.08f, 0.16f, 0.44f, 0.5f, 0.08f, 0.84f});
      poly({0.44f, 0.16f, 0.8f, 0.5f, 0.44f, 0.84f});
      poly({0.82f, 0.16f, 0.93f, 0.16f, 0.93f, 0.84f, 0.82f, 0.84f});
      break;
    case Icon::Shield:
      poly({0.5f, 0.05f, 0.9f, 0.2f, 0.85f, 0.55f, 0.5f, 0.95f, 0.15f, 0.55f, 0.1f, 0.2f});
      break;
    case Icon::Star: {
      std::vector<float> pts;
      for (int i = 0; i < 10; ++i) {
        const float a = 3.14159f * (static_cast<float>(i) / 5.f - 0.5f);
        const float r = i % 2 == 0 ? 0.48f : 0.2f;
        pts.push_back(fx + (0.5f + std::cos(a) * r) * s);
        pts.push_back(fy + (0.52f + std::sin(a) * r) * s);
      }
      polygon(img, pts.data(), 10, c);
      break;
    }
    case Icon::Rocket:
      L(0.1f, 0.9f, 0.62f, 0.38f, 0.14f);
      poly({0.5f, 0.3f, 0.92f, 0.08f, 0.7f, 0.5f});
      poly({0.02f, 0.7f, 0.2f, 0.66f, 0.34f, 0.8f, 0.3f, 0.98f});
      break;
    case Icon::Flag:
      L(0.2f, 0.06f, 0.2f, 0.96f, 0.08f);
      poly({0.22f, 0.08f, 0.92f, 0.08f, 0.74f, 0.32f, 0.92f, 0.56f, 0.22f, 0.56f});
      break;
  }
}

}  // namespace gsg::tactical::hud
