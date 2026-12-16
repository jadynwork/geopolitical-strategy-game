#include "gsg/draw/image.hpp"

#include <algorithm>

namespace gsg::draw {
namespace {

std::uint8_t blend_channel(std::uint8_t dst, std::uint8_t src,
                           std::uint8_t cover) noexcept {
  // out = (src * cover + dst * (255 - cover)) / 255
  const unsigned c = cover;
  return static_cast<std::uint8_t>(
      (static_cast<unsigned>(src) * c + static_cast<unsigned>(dst) * (255u - c)) /
      255u);
}

}  // namespace

Image::Image(int width, int height, Rgba fill)
    : width_(width), height_(height) {
  if (width_ < 0) {
    width_ = 0;
  }
  if (height_ < 0) {
    height_ = 0;
  }
  bytes_.assign(static_cast<std::size_t>(width_) *
                    static_cast<std::size_t>(height_) * 4u,
                0);
  clear(fill);
}

void Image::clear(Rgba color) {
  for (int y = 0; y < height_; ++y) {
    for (int x = 0; x < width_; ++x) {
      set(x, y, color);
    }
  }
}

Rgba Image::get(int x, int y) const noexcept {
  if (x < 0 || y < 0 || x >= width_ || y >= height_) {
    return {};
  }
  const std::size_t i =
      static_cast<std::size_t>(y * width_ + x) * 4u;
  return Rgba{bytes_[i], bytes_[i + 1], bytes_[i + 2], bytes_[i + 3]};
}

void Image::set(int x, int y, Rgba color) noexcept {
  if (x < 0 || y < 0 || x >= width_ || y >= height_) {
    return;
  }
  const std::size_t i =
      static_cast<std::size_t>(y * width_ + x) * 4u;
  bytes_[i] = color.r;
  bytes_[i + 1] = color.g;
  bytes_[i + 2] = color.b;
  bytes_[i + 3] = color.a;
}

void Image::fill_rect(int x, int y, int w, int h, Rgba color) noexcept {
  if (w <= 0 || h <= 0 || width_ <= 0 || height_ <= 0) {
    return;
  }
  const int x0 = std::max(0, x);
  const int y0 = std::max(0, y);
  const int x1 = std::min(width_, x + w);
  const int y1 = std::min(height_, y + h);
  for (int py = y0; py < y1; ++py) {
    for (int px = x0; px < x1; ++px) {
      set(px, py, color);
    }
  }
}

void Image::blit_coverage(int dest_x, int dest_y, int cov_w, int cov_h,
                          const std::uint8_t* coverage, Rgba color) noexcept {
  if (!coverage || cov_w <= 0 || cov_h <= 0 || width_ <= 0 || height_ <= 0) {
    return;
  }
  for (int row = 0; row < cov_h; ++row) {
    const int py = dest_y + row;
    if (py < 0 || py >= height_) {
      continue;
    }
    for (int col = 0; col < cov_w; ++col) {
      const int px = dest_x + col;
      if (px < 0 || px >= width_) {
        continue;
      }
      const std::uint8_t cover =
          coverage[static_cast<std::size_t>(row * cov_w + col)];
      if (cover == 0) {
        continue;
      }
      const Rgba dst = get(px, py);
      Rgba out{};
      out.r = blend_channel(dst.r, color.r, cover);
      out.g = blend_channel(dst.g, color.g, cover);
      out.b = blend_channel(dst.b, color.b, cover);
      out.a = 255;
      set(px, py, out);
    }
  }
}

}  // namespace gsg::draw
