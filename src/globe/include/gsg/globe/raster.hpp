#pragma once

#include "gsg/draw/image.hpp"
#include "gsg/globe/camera.hpp"
#include "gsg/globe/mesh.hpp"

namespace gsg::globe {

struct WireframeStyle {
  gsg::draw::Rgba background{18, 20, 24, 255};
  gsg::draw::Rgba line{180, 200, 220, 255};
  /// When false, lines are drawn over the existing image (e.g. shaded fill).
  bool clear_background = true;
};

/// Bresenham line into `image` (clips via `Image::set`).
void draw_image_line(gsg::draw::Image& image, int x0, int y0, int x1, int y1,
                     gsg::draw::Rgba color) noexcept;

/// Bresenham line with integer stroke thickness (`width` ≥ 1).
void draw_image_line_thick(gsg::draw::Image& image, int x0, int y0, int x1,
                           int y1, gsg::draw::Rgba color,
                           int width) noexcept;

/// Draw the mesh as a CPU wireframe into `image` using the orbit camera.
void draw_wireframe(gsg::draw::Image& image, const Mesh& mesh,
                    const OrbitCamera& camera,
                    const WireframeStyle& style = {}) noexcept;

}  // namespace gsg::globe
