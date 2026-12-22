// Renders a sample strategic map overlay to a PPM for visual review:
//   gsg_tacmap_sample out.ppm FONT_DIR [background.ppm]
// The background is optional (a plain terrain-coloured field otherwise).

#include "gsg/draw/ppm.hpp"
#include "gsg/tacmap/overlay.hpp"
#include "gsg/tacmap/panels.hpp"
#include "gsg/text/raster.hpp"

#include <cmath>
#include <cstdint>
#include <vector>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>

using namespace gsg::tacmap;

namespace {

bool load_background(const std::string& path, gsg::draw::Image& out) {
  std::ifstream in(path, std::ios::binary);
  std::string magic;
  int w = 0, h = 0, maxv = 0;
  in >> magic >> w >> h >> maxv;
  in.get();
  if (!in || magic != "P6" || w <= 0 || h <= 0) return false;
  out = gsg::draw::Image(w, h);
  std::vector<unsigned char> rgb(static_cast<std::size_t>(w) * h * 3);
  in.read(reinterpret_cast<char*>(rgb.data()), static_cast<std::streamsize>(rgb.size()));
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      const auto* p = &rgb[(static_cast<std::size_t>(y) * w + x) * 3];
      out.set(x, y, {p[0], p[1], p[2], 255});
    }
  }
  return true;
}

void terrain(gsg::draw::Image& img) {
  for (int y = 0; y < img.height(); ++y) {
    for (int x = 0; x < img.width(); ++x) {
      const float n = 0.5f + 0.25f * std::sin(x * 0.013f) * std::cos(y * 0.017f) +
                      0.15f * std::sin((x + y) * 0.041f);
      img.set(x, y, {static_cast<std::uint8_t>(150 + 40 * n), static_cast<std::uint8_t>(120 + 30 * n),
                     static_cast<std::uint8_t>(84 + 20 * n), 255});
    }
  }
}

} // namespace

int main(int argc, char** argv) {
  if (argc < 3) {
    std::cerr << "usage: gsg_tacmap_sample out.ppm FONT_DIR [background.ppm]\n";
    return 2;
  }
  const std::string fonts = argv[2];
  (void)gsg::text::load_font_file((fonts + "/Inter-Variable.ttf").c_str());
  (void)gsg::text::load_face_file(gsg::text::Face::Mono, (fonts + "/JetBrainsMono-Regular.ttf").c_str());
  (void)gsg::text::load_face_file(gsg::text::Face::MonoBold, (fonts + "/JetBrainsMono-Bold.ttf").c_str());

  gsg::draw::Image img;
  if (argc < 4 || !load_background(argv[3], img)) {
    img = gsg::draw::Image(2000, 1124);
    terrain(img);
  }
  const float W = static_cast<float>(img.width());

  OverlayScene s;
  s.detail = 1.f;
  s.time_s = 0.25f;
  RegionHighlight hot;
  hot.rings.push_back({{940, 770}, {1160, 660}, {1300, 700}, {1400, 860}, {1560, 1060}, {1000, 1070}});
  s.regions.push_back(hot);

  MovePath sel;
  sel.selected = true;
  sel.points = {{385, 590}, {560, 690}, {800, 700}, {960, 770}, {1105, 830}};
  s.paths.push_back(sel);
  MovePath plan;
  plan.points = {{860, 480}, {1000, 520}, {1045, 555}};
  s.paths.push_back(plan);

  CompanyMarker inf;
  inf.id = 3;
  inf.ground = {380, 575};
  inf.title = "3rd Infantry Company";
  inf.glyph = Glyph::Infantry;
  inf.miniature = Miniature::Soldier;
  inf.selected = true;
  inf.strength01 = 0.92f;
  s.companies.push_back(inf);
  CompanyMarker mech;
  mech.id = 2;
  mech.ground = {810, 265};
  mech.title = "2nd Mechanized Company";
  mech.glyph = Glyph::Mechanized;
  mech.miniature = Miniature::Apc;
  mech.strength01 = 1.f;
  s.companies.push_back(mech);
  CompanyMarker arm;
  arm.id = 1;
  arm.ground = {815, 465};
  arm.title = "1st Armored Company";
  arm.glyph = Glyph::Armored;
  arm.miniature = Miniature::Tank;
  arm.strength01 = 0.8f;
  s.companies.push_back(arm);
  CompanyMarker rec;
  rec.id = 4;
  rec.ground = {1240, 545};
  rec.title = "Recon Platoon";
  rec.glyph = Glyph::Recon;
  rec.miniature = Miniature::Technical;
  s.companies.push_back(rec);
  CompanyMarker hq;
  hq.id = 5;
  hq.ground = {310, 960};
  hq.title = "HQ & Supply Depot";
  hq.glyph = Glyph::Headquarters;
  hq.miniature = Miniature::Gun;
  s.companies.push_back(hq);
  CompanyMarker reb;
  reb.id = 9;
  reb.ground = {1240, 860};
  reb.title = "Rebel Militia";
  reb.glyph = Glyph::Militia;
  reb.miniature = Miniature::Soldier;
  reb.side = Side::Enemy;
  s.companies.push_back(reb);

  s.contacts.push_back({{1140, 855}});
  s.hint = {{1010, 850}, "Move here", true};

  (void)paint_overlay(img, s);

  BattlePanelView battle;
  battle.title = "Defend Kidal";
  battle.subtitle = "Rebels are attacking";
  battle.mine = {Glyph::Infantry, "3rd Infantry", 120, 8};
  battle.theirs = {Glyph::Militia, "Rebel militia", 150, 0};
  battle.balance01 = 0.62f;
  battle.verdict = "You are stronger";
  battle.fight_note = "Lead your squad on the battlefield";
  battle.auto_note = "Expect about 18 killed or wounded";
  battle.stake = "Win to keep Kidal";
  battle.hovered_button = k_button_fight;
  (void)paint_battle_panel(img, {W - 490.f, 62.f, 460.f, 0.f}, battle);

  UnitBarView bar;
  bar.unit = UnitSummary{Glyph::Infantry, "3rd Infantry Company", "Moving to Kidal, 1 day", "120 men, 8 vehicles", "", 0.92f};
  bar.buttons = {{1, Glyph::Move, "Move", "M", true},
                 {2, Glyph::Waypoint, "Then to", "W", false},
                 {3, Glyph::Defend, "Defend", "F", false},
                 {4, Glyph::Reinforce, "Reinforce", "E", false},
                 {5, Glyph::Recruit, "Recruit", "C", false},
                 {6, Glyph::Oil, "Build", "G", false}};
  (void)paint_unit_bar(img, bar);

  if (!gsg::draw::write_ppm(img, argv[1])) {
    std::cerr << "write failed\n";
    return 1;
  }
  return 0;
}
