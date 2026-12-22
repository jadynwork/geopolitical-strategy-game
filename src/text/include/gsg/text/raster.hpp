#pragma once

#include "gsg/text/font.hpp"

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace gsg::text {

struct TextMetrics {
  int width = 0;   ///< Advance width of the string in pixels
  int height = 0;  ///< Glyph cell height (0 if empty)
};

/// Load a TrueType (or OpenType) font file for all text drawn after this call.
/// Returns false and keeps the built-in 5x7 bitmap face when the file cannot
/// be read or parsed. Safe to call again to switch files.
[[nodiscard]] bool load_font_file(const char* path) noexcept;

/// Extra text faces. Ui is the face load_font_file loads; Mono and MonoBold
/// are the monospaced faces of the military map (JetBrains Mono, OFL).
enum class Face : int { Ui = 0, Mono = 2, MonoBold = 3 };

/// Load a face from a file. Ui is the same as load_font_file.
[[nodiscard]] bool load_face_file(Face face, const char* path) noexcept;
[[nodiscard]] bool face_loaded(Face face) noexcept;

/// Makes measure / rasterize / cell_height use `face` until destroyed, when
/// that face is loaded (else the current face stays). Not thread-safe: text
/// state is global, like load_font_file.
class ScopedFace {
public:
  explicit ScopedFace(Face face) noexcept;
  ~ScopedFace();
  ScopedFace(const ScopedFace&) = delete;
  ScopedFace& operator=(const ScopedFace&) = delete;

private:
  int previous_;
};

/// True when a TrueType face is active (see load_font_file).
[[nodiscard]] bool truetype_enabled() noexcept;

/// Pixel height of text drawn at the default size.
[[nodiscard]] int default_pixel_size() noexcept;

/// Line box height for layout: ascent plus descent of the active face. Text
/// starts at the top of this box. Bitmap face: glyph height.
[[nodiscard]] int cell_height() noexcept;
/// Same for a pixel height (TrueType face). pixel_size <= 0 is the default.
[[nodiscard]] int cell_height(int pixel_size) noexcept;

/// Typical advance for slot-based layout (average lowercase advance). Use for
/// reserving space; `measure` gives the exact width of a real string.
[[nodiscard]] int cell_advance() noexcept;

/// Measure a single-line UTF-8 string with the active face.
/// Unsupported code points draw as missing glyphs.
[[nodiscard]] TextMetrics measure(std::string_view text) noexcept;
/// Measure at a pixel height (TrueType face; ignored by the bitmap face).
/// pixel_size <= 0 is the default size.
[[nodiscard]] TextMetrics measure(std::string_view text, int pixel_size) noexcept;

/// Row-major 8-bit coverage buffer (0 = empty, 255 = full coverage).
struct CoverageBuffer {
  int width = 0;
  int height = 0;
  std::vector<std::uint8_t> pixels;

  CoverageBuffer() = default;
  CoverageBuffer(int w, int h, std::uint8_t fill = 0)
      : width(w), height(h), pixels(static_cast<std::size_t>(w * h), fill) {}

  [[nodiscard]] std::uint8_t& at(int x, int y) {
    return pixels[static_cast<std::size_t>(y * width + x)];
  }
  [[nodiscard]] std::uint8_t at(int x, int y) const {
    return pixels[static_cast<std::size_t>(y * width + x)];
  }
};

/// Rasterize a single-line string into `buffer` with the top-left of the first
/// glyph cell at (`origin_x`, `origin_y`). Writes are clipped to the buffer;
/// nothing is written outside `[0, width) × [0, height)`.
/// Coverage values are max-blended with existing pixels.
void rasterize(std::string_view text, CoverageBuffer& buffer, int origin_x,
               int origin_y, std::uint8_t coverage = 255) noexcept;
/// Same, at a pixel height (TrueType face). pixel_size <= 0 is the default.
void rasterize(std::string_view text, CoverageBuffer& buffer, int origin_x,
               int origin_y, std::uint8_t coverage, int pixel_size) noexcept;

}  // namespace gsg::text
