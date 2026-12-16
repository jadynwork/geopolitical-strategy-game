#include "gsg/globe/raster.hpp"

#include <cmath>
#include <cstdlib>

namespace gsg::globe {

void draw_image_line(gsg::draw::Image& image, int x0, int y0, int x1, int y1,
                     gsg::draw::Rgba color) noexcept {
  int dx = std::abs(x1 - x0);
  int sx = x0 < x1 ? 1 : -1;
  int dy = -std::abs(y1 - y0);
  int sy = y0 < y1 ? 1 : -1;
  int err = dx + dy;
  int x = x0;
  int y = y0;
  while (true) {
    image.set(x, y, color);
    if (x == x1 && y == y1) {
      break;
    }
    const int e2 = 2 * err;
    if (e2 >= dy) {
      err += dy;
      x += sx;
    }
    if (e2 <= dx) {
      err += dx;
      y += sy;
    }
  }
}

void draw_image_line_thick(gsg::draw::Image& image, int x0, int y0, int x1,
                           int y1, gsg::draw::Rgba color,
                           int width) noexcept {
  if (width <= 1) {
    draw_image_line(image, x0, y0, x1, y1, color);
    return;
  }
  // Axis-aligned fattening: enough for country borders to read over ADM1.
  const int r = width / 2;
  for (int oy = -r; oy <= r; ++oy) {
    for (int ox = -r; ox <= r; ++ox) {
      if (ox * ox + oy * oy > r * r + r) {
        continue;
      }
      draw_image_line(image, x0 + ox, y0 + oy, x1 + ox, y1 + oy, color);
    }
  }
}

void draw_wireframe(gsg::draw::Image& image, const Mesh& mesh,
                    const OrbitCamera& camera,
                    const WireframeStyle& style) noexcept {
  if (style.clear_background) {
    image.clear(style.background);
  }
  if (mesh.indices.size() < 3 || mesh.positions.empty()) {
    return;
  }

  const float aspect = static_cast<float>(image.width()) /
                       static_cast<float>(image.height());
  const Mat4 vp = camera.view_projection_matrix(aspect);

  auto edge = [&](std::uint32_t ia, std::uint32_t ib) {
    if (ia >= mesh.positions.size() || ib >= mesh.positions.size()) {
      return;
    }
    float ax = 0.f;
    float ay = 0.f;
    float bx = 0.f;
    float by = 0.f;
    if (!project_to_pixel(vp, mesh.positions[ia], image.width(),
                          image.height(), ax, ay)) {
      return;
    }
    if (!project_to_pixel(vp, mesh.positions[ib], image.width(),
                          image.height(), bx, by)) {
      return;
    }
    draw_image_line(image, static_cast<int>(std::lround(ax)),
                    static_cast<int>(std::lround(ay)),
                    static_cast<int>(std::lround(bx)),
                    static_cast<int>(std::lround(by)), style.line);
  };

  for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
    const auto i0 = mesh.indices[i];
    const auto i1 = mesh.indices[i + 1];
    const auto i2 = mesh.indices[i + 2];
    edge(i0, i1);
    edge(i1, i2);
    edge(i2, i0);
  }
}

}  // namespace gsg::globe
