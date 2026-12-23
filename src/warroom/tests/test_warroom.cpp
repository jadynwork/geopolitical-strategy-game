// War room behaviour on a tiny world with a flat projection.

#include "gsg/warroom/warroom.hpp"

#include <algorithm>
#include <cstdio>
#include <functional>
#include <memory>
#include <optional>

namespace {
int g_failed = 0;
#define EXPECT(cond)                                                                       \
  do {                                                                                     \
    if (!(cond)) {                                                                         \
      std::fprintf(stderr, "%s:%d: expectation failed: %s\n", __FILE__, __LINE__, #cond); \
      ++g_failed;                                                                          \
    }                                                                                      \
  } while (0)

constexpr const char* k_map =
    "region_id,lat,lon,area_km2,terrain,neighbors,oil,gas,minerals,farmland,timber\n"
    "aaa_cap,0.0,0.0,20000,plains,aaa_2,0.8,0,0,0,0\n"
    "aaa_2,0.0,1.0,20000,plains,aaa_cap;bbb_2,0,0,0,0,0\n"
    "bbb_2,0.0,2.0,20000,urban,aaa_2;bbb_cap,0,0,0,0,0\n"
    "bbb_cap,0.0,3.0,20000,plains,bbb_2,0,0,0,0,0\n";

gsg::WorldState make_world() {
  gsg::WorldState w;
  auto country = [](const char* id, const char* cap) {
    gsg::CountryState c;
    c.id = id;
    c.name = id;
    c.iso2 = std::string(id).substr(0, 2);
    c.capital_region = cap;
    c.treasury = 1.0e6;
    c.army_strength = 2.0;
    return c;
  };
  auto region = [](const char* id, const char* owner) {
    gsg::RegionState r;
    r.id = id;
    r.country = owner;
    r.name = id;
    r.population = 1.0e6;
    return r;
  };
  w.set_countries({country("aaa", "aaa_cap"), country("bbb", "bbb_cap")});
  w.set_regions({region("aaa_cap", "aaa"), region("aaa_2", "aaa"), region("bbb_2", "bbb"),
                 region("bbb_cap", "bbb")});
  w.forces().set_map(gsg::parse_region_map(k_map));
  w.forces().set_auto_resolve_player(false);
  w.set_player_country("aaa");
  return w;
}

gsg::warroom::MapProjector projector() {
  gsg::warroom::MapProjector p;
  p.project = [](double lat, double lon, float& x, float& y) {
    x = 200.f + static_cast<float>(lon) * 300.f;
    y = 500.f - static_cast<float>(lat) * 300.f;
    return true;
  };
  p.detail = 1.f;
  return p;
}

// Centre of the first button whose rectangle the next paint reports is
// unknown to the test, so click through the command bar by scanning.
bool click_until(gsg::warroom::WarRoom& room, gsg::WorldState& w, gsg::draw::Image& img,
                 int y_from, int y_to, const std::function<bool()>& done) {
  for (int y = y_from; y < y_to; y += 6) {
    for (int x = 0; x < img.width(); x += 10) {
      gsg::draw::Image scratch = img;
      room.paint(scratch, w, projector(), 0.f);
      (void)room.on_click(w, x, y, "");
      if (done()) return true;
    }
  }
  return false;
}

void test_paint_shows_companies_and_hq() {
  auto w = make_world();
  const auto r = gsg::purchase_company(w, "aaa", "aaa_cap", {3, 1, 0, 0, 0, 0});
  EXPECT(r.error == gsg::ForcesError::None);
  gsg::warroom::WarRoom room;
  gsg::draw::Image img(1600, 900, {0, 0, 0, 0});
  room.paint(img, w, projector(), 0.f);
  // Click the badge region above the company: selects it.
  bool selected = false;
  for (int y = 300; y < 500 && !selected; y += 4) {
    for (int x = 150; x < 300 && !selected; x += 4) {
      (void)room.on_click(w, x, y, "");
      selected = room.selected_company() == r.company;
    }
  }
  EXPECT(selected);
}

void test_tired_company_is_marked() {
  auto w = make_world();
  w.set_player_country("aaa");
  const auto r = gsg::purchase_company(w, "aaa", "aaa_cap", {3, 0, 0, 0, 0, 0});
  auto* c = w.forces().find_company(r.company);
  c->training_days = 0;
  auto paint = [&] {
    gsg::warroom::WarRoom room;
    gsg::draw::Image img(1600, 900, {0, 0, 0, 0});
    room.paint(img, w, projector(), 0.f);
    return img;
  };
  c->wounded = 1;
  const auto fresh = paint();
  c->wounded = c->troops;
  const auto tired = paint();
  EXPECT(!std::equal(fresh.bytes().begin(), fresh.bytes().end(), tired.bytes().begin()));
}

void test_crisis_marks_the_border() {
  auto w = make_world();
  gsg::draw::Image img(1280, 720, {10, 10, 10, 255});
  auto proj = projector();
  std::string asked;
  proj.shared_border = [&](const std::string& a, const std::string& b) {
    asked += a + ">" + b + ";";
    return std::vector<std::vector<std::pair<double, double>>>{{{0.5, 1.5}, {-0.5, 1.5}}};
  };
  // The border stands at x = 650; look below the name in its middle.
  auto red = [&] {
    const auto p = img.get(650, 600);
    return p.r > 180 && p.g < 130;
  };
  gsg::warroom::WarRoom room;
  room.paint_map(img, w, proj, 0.f);
  EXPECT(asked.empty() && !red());
  w.forces().crises().push_back(
      {1, "bbb", "aaa", gsg::WarReason::BorderHostility, 0, gsg::ForcesParams::k_crisis_days, 1.0});
  room.paint_map(img, w, proj, 0.f);
  EXPECT(asked == "bbb_2>aaa_2;"); // the only two that touch across the border
  EXPECT(red());
}

void test_strait_shows_who_holds_it() {
  auto w = make_world();
  for (auto& c : w.countries()) c.external.world_weight = 1.0;
  auto map = std::make_shared<gsg::RegionMap>(*w.forces().map());
  map->sea = gsg::parse_sea_map("point,west,1,0.5\npoint,east,1,3.5\n"
                                "strait,narrows,The Narrows,1,2,bbb_cap\n"
                                "lane,west,narrows\nlane,narrows,east\n"
                                "access,aaa,west\naccess,bbb,east\n",
                                *map);
  w.forces().set_map(map);
  // The strait stands at (800, 200), its lane at x = 500 on the same height.
  gsg::warroom::WarRoom room;
  gsg::draw::Image img(1280, 720, {10, 10, 10, 255});
  room.paint_map(img, w, projector(), 0.f);
  const auto open = img.get(800, 200);
  EXPECT(open.r > 180 && open.g > 180);  // held by a neutral country
  EXPECT(img.get(500, 200).b > 60);      // the player's trade passes
  EXPECT(w.set_war("aaa", "bbb", true));
  gsg::draw::Image shut(1280, 720, {10, 10, 10, 255});
  room.paint_map(shut, w, projector(), 0.f);
  const auto red = shut.get(800, 200);
  EXPECT(red.r > 180 && red.g < 130);
  EXPECT(shut.get(500, 200).b < 20);     // no way around: no lane
}

void test_right_click_orders_move() {
  auto w = make_world();
  const auto r = gsg::purchase_company(w, "aaa", "aaa_cap", {3, 0, 0, 0, 0, 0});
  w.forces().find_company(r.company)->training_days = 0;
  gsg::warroom::WarRoom room;
  room.select_company(r.company);
  const auto res = room.on_right_click(w, "aaa_2");
  EXPECT(res.consumed);
  EXPECT(w.forces().find_company(r.company)->path.size() == 1);
  // Enemy ground is closed in peace.
  const auto res2 = room.on_right_click(w, "bbb_2");
  EXPECT(res2.consumed);
  EXPECT(w.forces().find_company(r.company)->path.size() == 1);
}

void test_raise_card_buys_a_company() {
  auto w = make_world();
  gsg::warroom::WarRoom room;
  EXPECT(room.on_key(w, 'C'));
  EXPECT(room.raise_open());
  gsg::draw::Image img(1600, 900, {0, 0, 0, 0});
  const auto before = w.forces().companies().size();
  const bool bought = click_until(room, w, img, 100, 700, [&] {
    return w.forces().companies().size() > before;
  });
  EXPECT(bought);
}

void test_engagement_waits_and_auto_resolves() {
  auto w = make_world();
  const auto r = gsg::purchase_company(w, "aaa", "aaa_2", {0, 2, 4, 0, 0, 0});
  w.forces().find_company(r.company)->training_days = 0;
  EXPECT(w.set_war("aaa", "bbb", true));
  EXPECT(gsg::order_move(w, r.company, "bbb_2") == gsg::ForcesError::None);
  for (int i = 0; i < 6; ++i) gsg::apply_forces_day(w);
  gsg::warroom::WarRoom room;
  EXPECT(room.wants_pause(w));
  gsg::draw::Image img(1600, 900, {0, 0, 0, 0});
  room.paint(img, w, projector(), 0.f);
  EXPECT(room.engagement_rect().w > 0.f);
  const bool done = click_until(room, w, img, 100, 880, [&] { return !room.wants_pause(w); });
  EXPECT(done);
  EXPECT(!w.forces().recent_reports().empty());
}

void test_manual_fight_is_handed_to_caller() {
  auto w = make_world();
  const auto r = gsg::purchase_company(w, "aaa", "aaa_2", {3, 0, 0, 0, 0, 0});
  w.forces().find_company(r.company)->training_days = 0;
  EXPECT(w.set_war("aaa", "bbb", true));
  EXPECT(gsg::order_move(w, r.company, "bbb_2") == gsg::ForcesError::None);
  for (int i = 0; i < 6; ++i) gsg::apply_forces_day(w);
  gsg::warroom::WarRoom room;
  room.set_manual_available(true);
  gsg::draw::Image img(1600, 900, {0, 0, 0, 0});
  std::optional<std::uint32_t> got;
  (void)click_until(room, w, img, 100, 880, [&] {
    got = room.take_manual_battle();
    return got.has_value();
  });
  EXPECT(got.has_value());
  EXPECT(room.wants_pause(w)); // still pending until the battle reports back
}

} // namespace

int main() {
  test_paint_shows_companies_and_hq();
  test_tired_company_is_marked();
  test_crisis_marks_the_border();
  test_strait_shows_who_holds_it();
  test_right_click_orders_move();
  test_raise_card_buys_a_company();
  test_engagement_waits_and_auto_resolves();
  test_manual_fight_is_handed_to_caller();
  if (g_failed) {
    std::fprintf(stderr, "%d expectation(s) failed\n", g_failed);
    return 1;
  }
  std::puts("warroom tests passed");
  return 0;
}
