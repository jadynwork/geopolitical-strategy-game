#include "gsg/text/icons.hpp"

#include "truetype.hpp"

#include <cmath>

namespace gsg::text {

bool load_icon_font_file(const char* path) noexcept {
  return detail::tt_load(path, detail::FaceSlot::Icon);
}

bool icon_font_enabled() noexcept {
  return detail::tt_loaded(detail::FaceSlot::Icon);
}

TextMetrics measure_icon(Icon icon, int size) noexcept {
  TextMetrics m{};
  m.height = size;
  if (!icon_font_enabled()) {
    m.width = size;
    return m;
  }
  detail::TtGlyph glyph;
  if (detail::tt_render_icon(static_cast<char32_t>(icon),
                             static_cast<float>(size), glyph)) {
    m.width = static_cast<int>(std::lround(glyph.advance));
  }
  detail::tt_free_glyph(glyph);
  return m;
}

void rasterize_icon(Icon icon, int size, CoverageBuffer& buffer, int origin_x,
                    int origin_y, std::uint8_t coverage) noexcept {
  if (!icon_font_enabled() || buffer.width <= 0 || buffer.height <= 0 ||
      buffer.pixels.empty() || size <= 0) {
    return;
  }
  detail::TtGlyph glyph;
  const int baseline =
      origin_y + detail::tt_icon_ascent(static_cast<float>(size));
  if (detail::tt_render_icon(static_cast<char32_t>(icon),
                             static_cast<float>(size), glyph)) {
    for (int row = 0; row < glyph.h; ++row) {
      const int py = baseline + glyph.y0 + row;
      if (py < 0 || py >= buffer.height) {
        continue;
      }
      for (int col = 0; col < glyph.w; ++col) {
        const int px = origin_x + glyph.x0 + col;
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
  detail::tt_free_glyph(glyph);
}

}  // namespace gsg::text
