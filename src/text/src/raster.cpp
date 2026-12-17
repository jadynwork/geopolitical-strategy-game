#include "gsg/text/raster.hpp"

#include "gsg/text/utf8.hpp"

namespace gsg::text {

TextMetrics measure(std::string_view text) noexcept {
  TextMetrics m{};
  if (text.empty()) {
    return m;
  }
  m.width = static_cast<int>(codepoint_count(text)) * k_glyph_advance;
  m.height = k_glyph_height;
  return m;
}

void rasterize(std::string_view text, CoverageBuffer& buffer, int origin_x,
               int origin_y, std::uint8_t coverage) noexcept {
  if (buffer.width <= 0 || buffer.height <= 0 || buffer.pixels.empty()) {
    return;
  }
  if (static_cast<std::size_t>(buffer.width) *
          static_cast<std::size_t>(buffer.height) >
      buffer.pixels.size()) {
    return;
  }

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

}  // namespace gsg::text
