#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace gsg::draw {

struct Rgba {
  std::uint8_t r = 0;
  std::uint8_t g = 0;
  std::uint8_t b = 0;
  std::uint8_t a = 255;
};

[[nodiscard]] constexpr bool operator==(Rgba a, Rgba b) noexcept {
  return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

[[nodiscard]] constexpr bool operator!=(Rgba a, Rgba b) noexcept {
  return !(a == b);
}

/// Row-major RGBA8 image buffer (CPU framebuffer).
class Image {
public:
  Image() = default;
  Image(int width, int height, Rgba fill = {});

  [[nodiscard]] int width() const noexcept { return width_; }
  [[nodiscard]] int height() const noexcept { return height_; }
  [[nodiscard]] const std::vector<std::uint8_t>& bytes() const noexcept {
    return bytes_;
  }
  [[nodiscard]] std::vector<std::uint8_t>& bytes() noexcept { return bytes_; }

  void clear(Rgba color);

  [[nodiscard]] Rgba get(int x, int y) const noexcept;
  void set(int x, int y, Rgba color) noexcept;

  /// Opaque fill; clipped to image bounds. Writes nothing outside.
  void fill_rect(int x, int y, int w, int h, Rgba color) noexcept;

  /// Blend coverage (0..255) as opacity of `color` over existing pixels.
  /// Coverage buffer is row-major `cov_w * cov_h`. Clipped to the image.
  void blit_coverage(int dest_x, int dest_y, int cov_w, int cov_h,
                     const std::uint8_t* coverage, Rgba color) noexcept;

private:
  int width_ = 0;
  int height_ = 0;
  std::vector<std::uint8_t> bytes_;
};

}  // namespace gsg::draw
