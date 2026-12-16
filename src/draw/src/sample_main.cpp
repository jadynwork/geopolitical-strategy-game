#include "gsg/draw/paint.hpp"
#include "gsg/draw/ppm.hpp"

#include <cstdlib>
#include <iostream>
#include <string>

int main(int argc, char** argv) {
  const std::string path =
      (argc > 1) ? argv[1] : std::string("src/draw/samples/ui_demo.ppm");

  const bool legend_sample =
      path.find("controls_legend.ppm") != std::string::npos;

  gsg::draw::Image image(legend_sample ? 640 : 220, legend_sample ? 360 : 120);
  if (legend_sample) {
    gsg::draw::UiTheme theme{};
    theme.panel = {28, 32, 38, 255};
    theme.label = {230, 230, 230, 255};
    theme.background = {12, 14, 18, 255};
    gsg::draw::paint_controls_legend_scene(image, /*legend_visible=*/true,
                                           theme);
  } else {
    gsg::ui::PointerInput pointer{};
    pointer.x = 40;
    pointer.y = 50;
    pointer.primary_down = false;  // hovered Start button
    gsg::draw::paint_demo_scene(image, pointer);
  }

  if (!gsg::draw::write_ppm(image, path)) {
    std::cerr << "Failed to write " << path << '\n';
    return 1;
  }
  std::cout << "Wrote " << path << '\n';
  return 0;
}
