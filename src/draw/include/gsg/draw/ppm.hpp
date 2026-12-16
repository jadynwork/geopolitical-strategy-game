#pragma once

#include "gsg/draw/image.hpp"

#include <string>
#include <string_view>

namespace gsg::draw {

/// Write a binary PPM (P6). Alpha is ignored; RGB only. No image library.
[[nodiscard]] bool write_ppm(const Image& image, std::string_view path);

/// Read a binary PPM (P6) into an opaque RGBA image (alpha = 255).
[[nodiscard]] bool read_ppm(std::string_view path, Image& out);

}  // namespace gsg::draw
