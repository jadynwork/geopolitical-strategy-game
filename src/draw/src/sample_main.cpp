#include "gsg/draw/paint.hpp"
#include "gsg/draw/ppm.hpp"

#include <cstdlib>
#include <iostream>
#include <string>

int main(int argc, char** argv) {
  const std::string path =
      (argc > 1) ? argv[1] : std::string("src/draw/samples/ui_demo.ppm");

  gsg::draw::Image image(220, 120);
  gsg::ui::PointerInput pointer{};
  pointer.x = 40;
  pointer.y = 50;
  pointer.primary_down = false;  // hovered Start button
  gsg::draw::paint_demo_scene(image, pointer);

  if (!gsg::draw::write_ppm(image, path)) {
    std::cerr << "Failed to write " << path << '\n';
    return 1;
  }
  std::cout << "Wrote " << path << '\n';
  return 0;
}
