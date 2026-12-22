#include "gsg/text/raster.hpp"

#include "gsg/text/utf8.hpp"
#include "truetype.hpp"

#include <cmath>

namespace gsg::text {
namespace {

// Bitmap face: one 5x7 cell per code point.
void rasterize_bitmap(std::string_view text, CoverageBuffer& buffer,
                      int origin_x, int origin_y,
                      std::uint8_t coverage) noexcept {
  int cursor_x = origin_x;
  std::size_t pos = 0;
  while (pos < text.size()) {
    // UTF-8: one cell per code point, never one per byte.
    const Glyph glyph = glyph_for_codepoint(next_codepoint(text, pos));
    for (int row = 0; row < k_glyph_height; ++row) {
      const int py = origin_y + row;
      if (py < 0 || py >= buffer.height) {
        continue;
      }
      const std::uint8_t bits = glyph.rows[static_cast<std::size_t>(row)];
      for (int col = 0; col < k_glyph_width; ++col) {
        const int px = cursor_x + col;
        if (px < 0 || px >= buffer.width) {
          continue;
        }
        const int bit = 4 - col;
        if ((bits & (1u << bit)) == 0) {
          continue;
        }
        auto& dest = buffer.pixels[static_cast<std::size_t>(
            py * buffer.width + px)];
        if (coverage > dest) {
          dest = coverage;
        }
      }
    }
    cursor_x += k_glyph_advance;
  }
}

// Pixel height used by the no-size overloads; <= 0 in the sized overloads
// means the same.
float text_pixels(int pixel_size) noexcept {
  return pixel_size > 0 ? static_cast<float>(pixel_size)
                        : detail::k_tt_pixel_size;
}

void rasterize_tt(std::string_view text, CoverageBuffer& buffer, int origin_x,
                  int origin_y, std::uint8_t coverage, float pixels) noexcept {
  const auto metrics = detail::tt_metrics_at(pixels);
  const int baseline = origin_y + metrics.ascent;
  float pen = 0.f;
  std::size_t pos = 0;
  while (pos < text.size()) {
    detail::TtGlyph glyph;
    const char32_t cp = next_codepoint(text, pos);
    const int pen_x = origin_x + static_cast<int>(std::floor(pen));
    if (detail::tt_render_text_codepoint(cp, pixels, glyph)) {
      for (int row = 0; row < glyph.h; ++row) {
        const int py = baseline + glyph.y0 + row;
        if (py < 0 || py >= buffer.height) {
          continue;
        }
        for (int col = 0; col < glyph.w; ++col) {
          const int px = pen_x + glyph.x0 + col;
          if (px < 0 || px >= buffer.width) {
            continue;
          }
          const std::uint8_t ink = glyph.pixels[static_cast<std::size_t>(
              row * glyph.w + col)];
          const auto value = static_cast<std::uint8_t>(
              (static_cast<unsigned>(ink) * coverage + 127u) / 255u);
          auto& dest = buffer.pixels[static_cast<std::size_t>(
              py * buffer.width + px)];
          if (value > dest) {
            dest = value;
          }
        }
      }
    }
    pen += glyph.advance;
    detail::tt_free_glyph(glyph);
  }
}

}  // namespace

bool load_face_file(Face f, const char* path) noexcept {
  return detail::tt_load(path, static_cast<detail::FaceSlot>(static_cast<int>(f)));
}

bool face_loaded(Face f) noexcept {
  return detail::tt_loaded(static_cast<detail::FaceSlot>(static_cast<int>(f)));
}

ScopedFace::ScopedFace(Face f) noexcept
    : previous_(static_cast<int>(detail::active_text_slot())) {
  if (face_loaded(f)) {
    detail::set_active_text_slot(static_cast<detail::FaceSlot>(static_cast<int>(f)));
  }
}

ScopedFace::~ScopedFace() {
  detail::set_active_text_slot(static_cast<detail::FaceSlot>(previous_));
}

bool load_font_file(const char* path) noexcept {
  return detail::tt_load(path);
}

bool truetype_enabled() noexcept { return detail::tt_loaded(detail::active_text_slot()); }

int cell_height() noexcept { return cell_height(0); }

int default_pixel_size() noexcept {
  return static_cast<int>(std::lround(detail::k_tt_pixel_size));
}

int cell_height(int pixel_size) noexcept {
  if (!detail::tt_loaded(detail::active_text_slot())) {
    return k_glyph_height;
  }
  const auto m = detail::tt_metrics_at(text_pixels(pixel_size));
  return m.ascent + m.descent;
}

int cell_advance() noexcept {
  if (!detail::tt_loaded(detail::active_text_slot())) {
    return k_glyph_advance;
  }
  return detail::tt_metrics().avg_advance;
}

TextMetrics measure(std::string_view text) noexcept { return measure(text, 0); }

TextMetrics measure(std::string_view text, int pixel_size) noexcept {
  TextMetrics m{};
  if (text.empty()) {
    return m;
  }
  if (detail::tt_loaded(detail::active_text_slot())) {
    const float pixels = text_pixels(pixel_size);
    m.width = static_cast<int>(
        std::ceil(detail::tt_advance_width_at(text, pixels)));
    m.height = cell_height(pixel_size);
    return m;
  }
  // The bitmap face has one size; pixel_size does not apply to it.
  m.width = static_cast<int>(codepoint_count(text)) * k_glyph_advance;
  m.height = k_glyph_height;
  return m;
}

void rasterize(std::string_view text, CoverageBuffer& buffer, int origin_x,
               int origin_y, std::uint8_t coverage) noexcept {
  rasterize(text, buffer, origin_x, origin_y, coverage, 0);
}

void rasterize(std::string_view text, CoverageBuffer& buffer, int origin_x,
               int origin_y, std::uint8_t coverage, int pixel_size) noexcept {
  if (buffer.width <= 0 || buffer.height <= 0 || buffer.pixels.empty()) {
    return;
  }
  if (static_cast<std::size_t>(buffer.width) *
          static_cast<std::size_t>(buffer.height) >
      buffer.pixels.size()) {
    return;
  }
  if (!detail::tt_loaded(detail::active_text_slot())) {
    rasterize_bitmap(text, buffer, origin_x, origin_y, coverage);
    return;
  }
  rasterize_tt(text, buffer, origin_x, origin_y, coverage,
               text_pixels(pixel_size));
}

}  // namespace gsg::text
