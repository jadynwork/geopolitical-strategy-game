#include "gsg/draw/image.hpp"

#include <algorithm>
#include <cstring>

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

void Image::clear(Rgba color) { fill_rect(0, 0, width_, height_, color); }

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
  if (x0 >= x1 || y0 >= y1) {
    return;
  }
  for (int px = x0; px < x1; ++px) {
    set(px, y0, color);
  }
  // The other rows are copies of the first, which is much faster than setting
  // them pixel by pixel. The window clears a whole image on every frame.
  const std::size_t pitch = static_cast<std::size_t>(width_) * 4u;
  const std::size_t from = static_cast<std::size_t>(x0) * 4u;
  const std::size_t bytes = static_cast<std::size_t>(x1 - x0) * 4u;
  const std::uint8_t* const first = bytes_.data() + static_cast<std::size_t>(y0) * pitch + from;
  for (int py = y0 + 1; py < y1; ++py) {
    std::memcpy(bytes_.data() + static_cast<std::size_t>(py) * pitch + from, first, bytes);
  }
}

void Image::blit_coverage(int dest_x, int dest_y, int cov_w, int cov_h,
                          const std::uint8_t* coverage, Rgba color) noexcept {
  if (!coverage || cov_w <= 0 || cov_h <= 0 || width_ <= 0 || height_ <= 0) {
    return;
  }
  // The part of it that is on the image.
  const int row0 = std::max(0, -dest_y);
  const int row1 = std::min(cov_h, height_ - dest_y);
  const int col0 = std::max(0, -dest_x);
  const int col1 = std::min(cov_w, width_ - dest_x);
  for (int row = row0; row < row1; ++row) {
    const std::uint8_t* const cover =
        coverage + static_cast<std::size_t>(row) * static_cast<std::size_t>(cov_w);
    std::uint8_t* const to =
        bytes_.data() +
        static_cast<std::size_t>(dest_y + row) * static_cast<std::size_t>(width_) * 4u;
    for (int col = col0; col < col1; ++col) {
      const std::uint8_t c = cover[col];
      if (c == 0) {
        continue;
      }
      std::uint8_t* const p = to + static_cast<std::size_t>(dest_x + col) * 4u;
      p[0] = blend_channel(p[0], color.r, c);
      p[1] = blend_channel(p[1], color.g, c);
      p[2] = blend_channel(p[2], color.b, c);
      p[3] = 255;
    }
  }
}

}  // namespace gsg::draw
