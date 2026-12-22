// Renders the battle screen to a PPM for visual checks (no window needed).
//   gsg_tactical_shot out.ppm [width height] [seed]
#include "gsg/draw/ppm.hpp"
#include "gsg/tactical/battle.hpp"
#include "gsg/tactical/screen.hpp"
#include "gsg/text/icons.hpp"
#include "gsg/text/raster.hpp"

#include <cstdio>
#include <cstdlib>
#include <cctype>
#include <string>

#ifndef GSG_TACTICAL_FONT
#define GSG_TACTICAL_FONT "data/fonts/Inter-Variable.ttf"
#endif

int main(int argc, char** argv) {
  const char* out = argc > 1 ? argv[1] : "battle.ppm";
  const int w = argc > 3 ? std::atoi(argv[2]) : 1600;
  const int h = argc > 3 ? std::atoi(argv[3]) : 900;
  const unsigned long long seed = argc > 4 ? std::strtoull(argv[4], nullptr, 10) : 7ULL;
  if (!gsg::text::load_font_file(GSG_TACTICAL_FONT)) {
    std::fprintf(stderr, "font not loaded (%s); using bitmap face\n", GSG_TACTICAL_FONT);
  }
  (void)gsg::tactical::load_battle_fonts(GSG_TACTICAL_FONT_DIR "/JetBrainsMono-Regular.ttf",
                                         GSG_TACTICAL_FONT_DIR "/JetBrainsMono-Bold.ttf");
  gsg::tactical::BattleScreenOptions opt;
  opt.player_label = "AFGHANISTAN [AFG]";
  opt.army_strength = 0;
  auto setup = gsg::tactical::make_sample_setup(seed);
  // Optional 7th argument: terrain (urban, desert, forest, plains, mountain).
  if (argc > 7) {
    const std::string t = argv[7];
    using gsg::tactical::Terrain;
    const Terrain all[] = {Terrain::Urban, Terrain::Desert, Terrain::Forest,
                           Terrain::Plains, Terrain::Mountain, Terrain::Industrial,
                           Terrain::Jungle, Terrain::Arctic, Terrain::Coast};
    for (Terrain c : all) {
      std::string n = gsg::tactical::terrain_name(c);
      for (auto& ch : n) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
      if (n == t || (t == "plains" && c == Terrain::Plains)) {
        setup.terrain = c;
      }
    }
  }
  // Optional 8th argument "patrol": free tactical view with no enemy.
  if (argc > 8 && std::string(argv[8]) == "patrol") {
    setup.patrol = true;
  }
  gsg::tactical::BattleScreen screen(setup, opt);
  gsg::draw::Image img(w, h);
  screen.render(img);
  screen.debug_select(2);
  const float hx = argc > 6 ? static_cast<float>(std::atof(argv[5])) : -1.f;
  const float hy = argc > 6 ? static_cast<float>(std::atof(argv[6])) : -1.f;
  if (hx >= 0.f) {
    screen.debug_hover(hx, hy);
  } else {
    screen.debug_hover_cover();
  }
  screen.debug_ambient(8);
  screen.render(img);
  if (!gsg::draw::write_ppm(img, out)) {
    std::fprintf(stderr, "could not write %s\n", out);
    return 1;
  }
  return 0;
}
