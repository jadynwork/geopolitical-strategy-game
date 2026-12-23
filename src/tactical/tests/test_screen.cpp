// The battle screen's panels and input: everything stays inside the window
// and off everything else at each supported size, and the keys and buttons do
// what they say.
#include "battle_hud.hpp"

#include "gsg/draw/image.hpp"
#include "gsg/tactical/engagement.hpp"
#include "gsg/tactical/screen.hpp"
#include "gsg/text/raster.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace gsg::tactical;

namespace {
int g_failures = 0;
#define CHECK(cond)                                                         \
  do {                                                                      \
    if (!(cond)) {                                                          \
      std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, \
                   #cond);                                                  \
      ++g_failures;                                                         \
    }                                                                       \
  } while (0)

bool overlap(const hud::RectI& a, const hud::RectI& b) {
  return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}

void test_plain_names() {
  CHECK(hud::plain_name("SGT. DIAKITE") == "Sgt. Diakite");
  CHECK(hud::plain_name("BTR-60 APC") == "BTR-60 APC");
  CHECK(hud::plain_name("T-72 TANK") == "T-72 Tank");
  CHECK(hud::plain_name("PVT. OULD-AHMED") == "Pvt. Ould-Ahmed");
  CHECK(hud::plain_name("").empty());
}

void test_panels_fit() {
  const int sizes[][2] = {{1024, 640}, {1280, 720}, {1366, 768}, {1600, 900}, {1920, 1080}, {2560, 1440}, {3840, 2160}};
  for (const auto& size : sizes) {
    const int w = size[0], h = size[1];
    const float fit = std::min(static_cast<float>(w) / 1280.f, static_cast<float>(h) / 720.f);
    const float scale = std::clamp(std::floor(fit * 4.f) / 4.f, 1.f, 4.f);
    gsg::draw::Image img(w, h);
    hud::TextCache text;
    std::vector<hud::RectI> top, squad, bar;
    hud::TopView tv;
    tv.title = "Attack on Provence-Alpes-Cote d'Azur";
    tv.subtitle = "Turn 17, 4 turns left";
    tv.turn = "Enemy turn";
    tv.mine = {"The 1st Independent Mechanized Infantry Company", 16, 1.f, 0.3f};
    tv.theirs = {"Provence-Alpes-Cote d'Azur garrison", 13, 0.5f, 0.4f};
    CHECK(hud::paint_top(img, text, tv, scale, -1, -1, top).size() == 1);
    std::vector<hud::SquadTile> tiles(10);
    for (int i = 0; i < 10; ++i) {
      tiles[static_cast<std::size_t>(i)].id = i;
    }
    CHECK(hud::paint_squad(img, text, tiles, scale, -1, -1, squad).size() == 10);
    hud::OrderBarView ov;
    for (int i = 0; i < 7; ++i) {
      ov.orders.push_back({i, hud::Icon::Arrow, "Pin down", "P", false, i != 3});
    }
    ov.end_turn = {7, hud::Icon::Skip, "Skip ahead", "Enter", true, true};
    const auto hits = hud::paint_order_bar(img, text, ov, scale, -1, -1, bar);
    CHECK(hits.size() == 7);  // six orders that can be given, and the end of the turn
    CHECK(std::none_of(hits.begin(), hits.end(), [](const hud::Hit& x) { return x.id == 3; }));
    CHECK(bar.size() == 1);
    for (const auto& x : hits) {
      CHECK(x.r.x >= bar[0].x && x.r.x + x.r.w <= bar[0].x + bar[0].w);
      for (const auto& y : hits) {
        CHECK(x.id == y.id || !overlap(x.r, y.r));
      }
    }
    std::vector<hud::RectI> all = top;
    all.insert(all.end(), squad.begin(), squad.end());
    all.insert(all.end(), bar.begin(), bar.end());
    for (std::size_t i = 0; i < all.size(); ++i) {
      CHECK(all[i].x >= 0 && all[i].y >= 0 && all[i].x + all[i].w <= w && all[i].y + all[i].h <= h);
      for (std::size_t j = i + 1; j < all.size(); ++j) {
        CHECK(!overlap(all[i], all[j]));
      }
    }
  }
}

void step(BattleScreen& s, const char* keys, int frames = 1) {
  BattleInput in;
  in.mouse_x = in.mouse_y = -1;
  in.keys = keys;
  s.update(in, 1.0 / 30.0);
  in.keys.clear();
  for (int i = 1; i < frames; ++i) {
    s.update(in, 1.0 / 30.0);
  }
}

void test_keys() {
  BattleScreen s(make_sample_setup(7));
  gsg::draw::Image img(1280, 720);
  s.render(img);
  // Enter ends the turn; Enter again skips through the others' turns.
  step(s, "\r", 5);
  CHECK(s.animating());
  step(s, "\r");
  int frames = 0;
  while (s.animating() && frames < 3000) {
    step(s, "");
    ++frames;
  }
  CHECK(frames < 600);
  CHECK(s.result().turns == 2);
  // Escape pauses, and Enter on the pause card goes back to the battle.
  step(s, "\x1b");
  step(s, "\r");
  CHECK(!s.done());
}

void test_retreat_and_leave() {
  EngagementSetup setup = make_sample_setup(7);
  BattleScreen s(setup);
  gsg::draw::Image img(1280, 720);
  s.render(img);
  step(s, "\x1b");
  s.render(img);
  // The last button of the pause card: scan down its middle from the bottom.
  for (int y = 560; y > 360 && s.result().outcome == Outcome::Inconclusive; y -= 8) {
    BattleInput in;
    in.mouse_x = 640;
    in.mouse_y = y;
    in.click = true;
    s.update(in, 0.0);
  }
  CHECK(s.result().outcome == Outcome::DefenderWon);
  CHECK(!s.done());
  step(s, "", 120);
  s.render(img);
  step(s, "\r");
  CHECK(s.done());
}

void test_patrol() {
  EngagementSetup setup = make_sample_setup(7);
  setup.patrol = true;
  BattleScreen s(setup);
  gsg::draw::Image img(1024, 640);
  s.render(img);
  step(s, "FPGWR");  // nothing to shoot at: no order but moving does anything
  s.render(img);
  step(s, "\x1b");
  s.render(img);
  BattleInput in;
  in.mouse_x = 512;
  in.click = true;
  for (int y = 460; y > 320 && !s.done(); y -= 8) {
    in.mouse_y = y;
    s.update(in, 0.0);
  }
  CHECK(s.done());
}
}  // namespace

int main() {
  CHECK(gsg::text::load_font_file(GSG_TACTICAL_FONT));
  test_plain_names();
  test_panels_fit();
  test_keys();
  test_retreat_and_leave();
  test_patrol();
  if (g_failures != 0) {
    std::fprintf(stderr, "%d failure(s)\n", g_failures);
    return 1;
  }
  std::puts("battle screen tests passed");
  return 0;
}
