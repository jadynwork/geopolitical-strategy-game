#include "truetype.hpp"

#include "gsg/text/utf8.hpp"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>

// stb_truetype v1.28, public domain (see third_party/stb_truetype.h).
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4018 4100 4127 4189 4244 4245 4267 4456 4457 4458 4459 4505 4701 4702 4706)
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wall"
#pragma GCC diagnostic ignored "-Wextra"
#pragma GCC diagnostic ignored "-Wpedantic"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"
#if defined(_MSC_VER)
#pragma warning(pop)
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace gsg::text::detail {
namespace {

struct Face {
  bool ready = false;
  std::vector<unsigned char> data;
  stbtt_fontinfo info{};
  float scale = 0.f;
  TrueTypeMetrics metrics{};
};

Face& face(FaceSlot slot) noexcept {
  static Face faces[4];
  return faces[static_cast<std::size_t>(slot)];
}

FaceSlot g_active_text = FaceSlot::Text;

// Rasterizes one glyph at `scale` pixels per font unit. Shared by the text and
// icon faces, so both report offsets and advances the same way.
bool render_glyph(const Face& f, char32_t cp, float scale,
                  TtGlyph& out) noexcept {
  out = TtGlyph{};
  if (!f.ready) {
    return false;
  }
  int advance = 0;
  int lsb = 0;
  stbtt_GetCodepointHMetrics(&f.info, static_cast<int>(cp), &advance, &lsb);
  out.advance = static_cast<float>(advance) * scale;
  int x0 = 0;
  int y0 = 0;
  int x1 = 0;
  int y1 = 0;
  stbtt_GetCodepointBitmapBox(&f.info, static_cast<int>(cp), scale, scale,
                              &x0, &y0, &x1, &y1);
  const int w = x1 - x0;
  const int h = y1 - y0;
  if (w <= 0 || h <= 0) {
    return true;  // space and other ink-free glyphs
  }
  out.x0 = x0;
  out.y0 = y0;
  out.w = w;
  out.h = h;
  out.pixels = static_cast<std::uint8_t*>(
      std::malloc(static_cast<std::size_t>(w) * static_cast<std::size_t>(h)));
  if (!out.pixels) {
    out.pixels = nullptr;
    out.w = 0;
    out.h = 0;
    return false;
  }
  stbtt_MakeCodepointBitmap(&f.info, out.pixels, w, h, w, scale, scale,
                            static_cast<int>(cp));
  return true;
}

}  // namespace

FaceSlot active_text_slot() noexcept { return g_active_text; }
void set_active_text_slot(FaceSlot slot) noexcept { g_active_text = slot; }

bool tt_load(const char* path, FaceSlot slot) noexcept {
  Face next;
  try {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
      return false;
    }
    next.data.assign(std::istreambuf_iterator<char>(in),
                     std::istreambuf_iterator<char>());
  } catch (...) {
    return false;
  }
  if (next.data.empty() ||
      !stbtt_InitFont(&next.info, next.data.data(),
                      stbtt_GetFontOffsetForIndex(next.data.data(), 0))) {
    return false;
  }
  next.scale = stbtt_ScaleForPixelHeight(&next.info, k_tt_pixel_size);
  int ascent = 0;
  int descent = 0;
  int line_gap = 0;
  stbtt_GetFontVMetrics(&next.info, &ascent, &descent, &line_gap);
  int x0 = 0;
  int y0 = 0;
  int x1 = 0;
  int y1 = 0;
  // Capital H sets cap height; fall back to 0.7em if the face has no H.
  if (stbtt_GetCodepointBox(&next.info, 'H', &x0, &y0, &x1, &y1) != 0) {
    next.metrics.cap_height =
        static_cast<int>(std::lround(-y0 * next.scale));
  } else {
    next.metrics.cap_height =
        static_cast<int>(std::lround(k_tt_pixel_size * 0.7f));
  }
  next.metrics.ascent = static_cast<int>(std::lround(ascent * next.scale));
  next.metrics.descent = static_cast<int>(std::lround(-descent * next.scale));
  next.metrics.avg_advance =
      static_cast<int>(std::lround(k_tt_pixel_size * 0.56f));
  next.ready = true;
  face(slot) = std::move(next);
  return true;
}

bool tt_loaded(FaceSlot slot) noexcept { return face(slot).ready; }

TrueTypeMetrics tt_metrics() noexcept { return face(FaceSlot::Text).metrics; }

float tt_advance_width(std::string_view text) noexcept {
  const Face& f = face(FaceSlot::Text);
  if (!f.ready) {
    return 0.f;
  }
  float total = 0.f;
  std::size_t pos = 0;
  while (pos < text.size()) {
    const char32_t cp = next_codepoint(text, pos);
    int advance = 0;
    int lsb = 0;
    stbtt_GetCodepointHMetrics(&f.info, static_cast<int>(cp), &advance, &lsb);
    total += static_cast<float>(advance) * f.scale;
  }
  return total;
}

bool tt_render_codepoint(char32_t cp, TtGlyph& out) noexcept {
  const Face& f = face(FaceSlot::Text);
  return render_glyph(f, cp, f.scale, out);
}

bool tt_render_icon(char32_t cp, float pixel_height, TtGlyph& out) noexcept {
  const Face& f = face(FaceSlot::Icon);
  if (!f.ready) {
    out = TtGlyph{};
    return false;
  }
  return render_glyph(f, cp, stbtt_ScaleForPixelHeight(&f.info, pixel_height),
                      out);
}

int tt_icon_ascent(float pixel_height) noexcept {
  const Face& f = face(FaceSlot::Icon);
  if (!f.ready) {
    return 0;
  }
  int ascent = 0;
  int descent = 0;
  int line_gap = 0;
  stbtt_GetFontVMetrics(&f.info, &ascent, &descent, &line_gap);
  const float scale = stbtt_ScaleForPixelHeight(&f.info, pixel_height);
  return static_cast<int>(std::lround(ascent * scale));
}

TrueTypeMetrics tt_metrics_at(float pixel_height) noexcept {
  const Face& f = face(active_text_slot());
  TrueTypeMetrics m{};
  if (!f.ready || pixel_height <= 0.f) {
    return m;
  }
  const float scale = stbtt_ScaleForPixelHeight(&f.info, pixel_height);
  int ascent = 0;
  int descent = 0;
  int line_gap = 0;
  stbtt_GetFontVMetrics(&f.info, &ascent, &descent, &line_gap);
  m.ascent = static_cast<int>(std::lround(ascent * scale));
  m.descent = static_cast<int>(std::lround(-descent * scale));
  m.cap_height = static_cast<int>(
      std::lround(f.metrics.cap_height * pixel_height / k_tt_pixel_size));
  m.avg_advance = static_cast<int>(std::lround(pixel_height * 0.56f));
  return m;
}

float tt_advance_width_at(std::string_view text, float pixel_height) noexcept {
  const Face& f = face(active_text_slot());
  if (!f.ready || pixel_height <= 0.f) {
    return 0.f;
  }
  const float scale = stbtt_ScaleForPixelHeight(&f.info, pixel_height);
  float total = 0.f;
  std::size_t pos = 0;
  while (pos < text.size()) {
    const char32_t cp = next_codepoint(text, pos);
    int advance = 0;
    int lsb = 0;
    stbtt_GetCodepointHMetrics(&f.info, static_cast<int>(cp), &advance, &lsb);
    total += static_cast<float>(advance) * scale;
  }
  return total;
}

bool tt_render_text_codepoint(char32_t cp, float pixel_height, TtGlyph& out) noexcept {
  const Face& f = face(active_text_slot());
  if (!f.ready || pixel_height <= 0.f) {
    out = TtGlyph{};
    return false;
  }
  return render_glyph(f, cp, stbtt_ScaleForPixelHeight(&f.info, pixel_height),
                      out);
}

void tt_free_glyph(TtGlyph& glyph) noexcept {
  std::free(glyph.pixels);
  glyph = TtGlyph{};
}

}  // namespace gsg::text::detail
