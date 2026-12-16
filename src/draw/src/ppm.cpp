#include "gsg/draw/ppm.hpp"

#include <fstream>
#include <string>

namespace gsg::draw {

bool write_ppm(const Image& image, std::string_view path) {
  if (image.width() <= 0 || image.height() <= 0) {
    return false;
  }
  std::ofstream out{std::string(path), std::ios::binary};
  if (!out) {
    return false;
  }
  out << "P6\n" << image.width() << ' ' << image.height() << "\n255\n";
  const auto& bytes = image.bytes();
  for (int y = 0; y < image.height(); ++y) {
    for (int x = 0; x < image.width(); ++x) {
      const std::size_t i =
          static_cast<std::size_t>(y * image.width() + x) * 4u;
      out.put(static_cast<char>(bytes[i]));
      out.put(static_cast<char>(bytes[i + 1]));
      out.put(static_cast<char>(bytes[i + 2]));
    }
  }
  return static_cast<bool>(out);
}

bool read_ppm(std::string_view path, Image& out_image) {
  std::ifstream in{std::string(path), std::ios::binary};
  if (!in) {
    return false;
  }

  std::string magic;
  in >> magic;
  if (magic != "P6") {
    return false;
  }

  auto skip_comments = [&] {
    while (true) {
      in >> std::ws;
      if (in.peek() == '#') {
        std::string line;
        std::getline(in, line);
        continue;
      }
      break;
    }
  };

  int width = 0;
  int height = 0;
  int maxv = 0;
  skip_comments();
  in >> width;
  skip_comments();
  in >> height;
  skip_comments();
  in >> maxv;
  if (!in || width <= 0 || height <= 0 || maxv != 255) {
    return false;
  }
  in.get();  // single whitespace after maxval

  out_image = Image(width, height);
  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x) {
      const int r = in.get();
      const int g = in.get();
      const int b = in.get();
      if (r < 0 || g < 0 || b < 0) {
        return false;
      }
      out_image.set(x, y,
                    Rgba{static_cast<std::uint8_t>(r),
                         static_cast<std::uint8_t>(g),
                         static_cast<std::uint8_t>(b), 255});
    }
  }
  return true;
}

}  // namespace gsg::draw
