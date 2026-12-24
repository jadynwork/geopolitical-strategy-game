// War room behaviour on a tiny world with a flat projection.

#include "gsg/sim/civil_war.hpp"
#include "gsg/tacmap/uprising.hpp"
#include "gsg/sim/company_quality.hpp"
#include "gsg/sim/equipment.hpp"
#include "gsg/sim/naval.hpp"
#include "gsg/warroom/warroom.hpp"

#include <algorithm>
#include <cmath>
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
/// Clicks a grid finer than the smallest button until `done`.
bool click_until(gsg::warroom::WarRoom& room, gsg::WorldState& w, gsg::draw::Image& img,
                 int y_from, int y_to, const std::function<bool()>& done, int x_from = 0,
                 int* found_y = nullptr) {
  auto paint = [&] {
    gsg::draw::Image scratch = img;
    room.paint(scratch, w, projector(), 0.f);
  };
  for (int y = y_from; y < y_to; y += 14) {
    paint();
    for (int x = x_from; x < img.width(); x += 24) {
      (void)room.on_click(w, x, y, "");
      if (found_y) *found_y = y;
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
  // Below the price points, or the scan would end on Modern, which this
  // country has no industry for.
  const bool bought = click_until(room, w, img, 240, 700, [&] {
    return w.forces().companies().size() > before;
  }, 1100);
  EXPECT(bought);
}

void test_raise_card_buys_at_a_price_point() {
  auto w = make_world();
  gsg::warroom::WarRoom room;
  EXPECT(room.on_key(w, 'C'));
  gsg::draw::Image img(1600, 900, {0, 0, 0, 0});
  // The first price point is the cheap one.
  bool cheap = false;
  for (int y = 170; y < 230 && !cheap; y += 6) {
    gsg::draw::Image scratch = img;
    room.paint(scratch, w, projector(), 0.f);
    cheap = room.on_click(w, 1220, y, "").consumed && room.raise_generation() == gsg::k_generation_basic;
  }
  EXPECT(cheap);
  const auto before = w.forces().companies().size();
  EXPECT(click_until(room, w, img, 240, 700, [&] { return w.forces().companies().size() > before; }, 1100));
  const auto& c = w.forces().companies().back();
  EXPECT(gsg::company_equipment(c, gsg::UnitKind::Rifle).generation == gsg::k_generation_basic);
}

void test_company_card() {
  auto w = make_world();
  const auto r = gsg::purchase_company(w, "aaa", "aaa_cap", {3, 0, 0, 0, 0, 0});
  auto company = [&]() -> gsg::Company& { return *w.forces().find_company(r.company); };
  company().training_days = 0;
  company().troops -= 20;
  gsg::warroom::WarRoom room;
  EXPECT(room.on_key(w, 'K'));
  EXPECT(!room.company_open());  // nothing selected
  room.select_company(r.company);
  EXPECT(room.on_key(w, 'K'));
  EXPECT(room.company_open());
  gsg::draw::Image img(1600, 900, {0, 0, 0, 0});
  EXPECT(click_until(room, w, img, 100, 700, [&] { return company().favored; }, 1100));
  EXPECT(click_until(room, w, img, 100, 700, [&] { return company().troops == company().full_troops(); }, 1100));
  EXPECT(company().training_days > 0);
  // Picking equipment is free until the button is pressed.
  int y = 0;
  const double money = w.find_country("aaa")->treasury;
  EXPECT(click_until(room, w, img, 100, 700, [&] { return room.pending_equipment() == "surplus_rifles"; }, 1100, &y));
  EXPECT(w.find_country("aaa")->treasury == money);
  EXPECT(click_until(room, w, img, y + 100, 800, [&] {
    return gsg::company_equipment(company(), gsg::UnitKind::Rifle).id == "surplus_rifles";
  }, 1100));
  EXPECT(room.pending_equipment().empty());
  EXPECT(w.find_country("aaa")->treasury < money);
  // The other cards take its place.
  EXPECT(room.on_key(w, 'C'));
  EXPECT(!room.company_open());
}

void test_wide_and_small_windows_keep_the_company_card_on_screen() {
  auto w = make_world();
  const auto r = gsg::purchase_company(w, "aaa", "aaa_cap", {2, 1, 1, 1, 1, 1});
  EXPECT(r.error == gsg::ForcesError::None);
  gsg::warroom::WarRoom room;
  room.select_company(r.company);
  EXPECT(room.on_key(w, 'K'));
  for (const auto& [width, height] : {std::pair{1280, 720}, std::pair{1920, 1080}, std::pair{2560, 1440}}) {
    gsg::draw::Image img(width, height, {0, 0, 0, 0});
    room.paint(img, w, projector(), 0.f);
    EXPECT(!room.on_click(w, width / 2, height / 2, "").consumed);
  }
}

void test_design_card() {
  auto w = make_world();
  auto& c = *w.find_country("aaa");
  c.research_level = 0.7;
  c.treasury = 1.0e9;
  gsg::warroom::WarRoom room;
  EXPECT(room.on_key(w, 'C'));
  EXPECT(room.on_key(w, 'N'));
  EXPECT(room.design_open() && !room.raise_open());
  gsg::draw::Image img(1600, 900, {0, 0, 0, 0});
  const auto& d = room.design_choice();
  EXPECT(click_until(room, w, img, 200, 400, [&] { return d.unit == gsg::UnitKind::Artillery; }, 1100));
  EXPECT(click_until(room, w, img, 200, 400, [&] { return d.generation == gsg::k_generation_modern; }, 1100));
  // The points run out: 9, and one more for the research.
  const int most = gsg::design_points(w, "aaa", d.generation);
  EXPECT(most == 10);
  int spent = 0;
  (void)click_until(room, w, img, 380, 600, [&] {
    spent = std::max(spent, d.points());
    return false;
  }, 1440);  // the + buttons
  EXPECT(spent == most);
  EXPECT(gsg::current_design(w, "aaa") == nullptr || gsg::current_design(w, "aaa")->progress01 == 0.0);
  w.forces().designs().clear();
  EXPECT(click_until(room, w, img, 500, 860, [&] { return gsg::current_design(w, "aaa") != nullptr; }, 1100));
  EXPECT(room.on_key(w, 27));
  EXPECT(!room.design_open());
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

void test_uprising_card_sends_the_nearest_company() {
  auto w = make_world();
  const auto r = gsg::purchase_company(w, "aaa", "aaa_cap", {3, 0, 0, 0, 0, 0});
  w.forces().find_company(r.company)->training_days = 0;
  for (auto& region : w.regions()) {
    if (region.id != "aaa_2") continue;
    region.unrest = 0.9;
    region.rebelling = true;
    region.rebelling_days = 1;
    region.rebel_strength = 0.2;
  }
  gsg::apply_civil_war_day(w);
  const auto* u = gsg::find_uprising(w.forces(), "aaa_2");
  EXPECT(u != nullptr && u->places.size() == 3);
  gsg::warroom::WarRoom room;
  gsg::draw::Image img(1600, 900, {0, 0, 0, 0});
  // The Send button is on the card on the right.
  bool sent = false;
  for (int y = 140; y < 780 && !sent; y += 12) {
    room.set_focus_region("aaa_2");
    gsg::draw::Image scratch = img;
    room.paint(scratch, w, projector(), 0.f);
    (void)room.on_click(w, 1400, y, "");
    const auto& path = w.forces().find_company(r.company)->path;
    sent = !path.empty() && path.back() == "aaa_2";
  }
  EXPECT(sent);
  // It arrives, and the battle for a named place waits for the player.
  for (int i = 0; i < 20 && !room.wants_pause(w); ++i) gsg::apply_forces_day(w);
  EXPECT(room.wants_pause(w));
  EXPECT(!w.forces().engagements().empty() && !w.forces().engagements().front().place.empty());
}

void test_relief_is_not_a_worn_out_company() {
  auto w = make_world();
  const auto worn = gsg::purchase_company(w, "aaa", "aaa_cap", {3, 0, 0, 0, 0, 0}).company;
  const auto fit = gsg::purchase_company(w, "aaa", "aaa_cap", {3, 0, 0, 0, 0, 0}).company;
  for (const auto id : {worn, fit}) w.forces().find_company(id)->training_days = 0;
  w.forces().find_company(worn)->troops = 20;
  for (auto& region : w.regions()) {
    if (region.id != "aaa_2") continue;
    region.unrest = 0.9;
    region.rebelling = true;
    region.rebelling_days = 1;
    region.rebel_strength = 0.2;
  }
  gsg::apply_civil_war_day(w);
  gsg::warroom::WarRoom room;
  gsg::draw::Image img(1600, 900, {0, 0, 0, 0});
  for (int y = 140; y < 780 && w.forces().find_company(fit)->path.empty(); y += 12) {
    room.set_focus_region("aaa_2");
    gsg::draw::Image scratch = img;
    room.paint(scratch, w, projector(), 0.f);
    (void)room.on_click(w, 1400, y, "");
    if (!w.forces().find_company(worn)->path.empty()) break;
  }
  EXPECT(!w.forces().find_company(fit)->path.empty());
  EXPECT(w.forces().find_company(worn)->path.empty());
}

/// The same four regions on two islands, with ports in aaa_cap and bbb_2.
gsg::WorldState make_island_world() {
  auto w = make_world();
  auto map = gsg::parse_region_map(
      "region_id,lat,lon,area_km2,terrain,neighbors,oil,gas,minerals,farmland,timber\n"
      "aaa_cap,0.0,0.0,20000,plains,aaa_2,0.8,0,0,0,0\n"
      "aaa_2,0.0,1.0,20000,plains,aaa_cap,0,0,0,0,0\n"
      "bbb_2,0.0,2.0,20000,urban,bbb_cap,0,0,0,0,0\n"
      "bbb_cap,0.0,3.0,20000,plains,bbb_2,0,0,0,0,0\n");
  std::string sea = "grid,180,360\n";
  for (int row = 0; row < 180; ++row) sea += "row," + std::to_string(row) + ",0;360\n";
  sea += "port,aaa_cap,0.5,0.5\nport,bbb_2,0.5,2.5\n";
  map->grid = gsg::parse_sea_grid(sea, *map);
  w.forces().set_map(map);
  w.forces().set_fleets_seeded(true);
  return w;
}

void test_ships_are_built_and_carry_a_company() {
  auto w = make_island_world();
  EXPECT(w.set_war("aaa", "bbb", true));
  const auto r = gsg::purchase_company(w, "aaa", "aaa_cap", {3, 0, 0, 0, 0, 0});
  w.forces().find_company(r.company)->training_days = 0;
  gsg::warroom::WarRoom room;
  room.select_company(r.company);
  // No road and no ship: the message says what to do about it.
  const auto refused = room.on_right_click(w, "bbb_2");
  EXPECT(refused.consumed && refused.message.find("with L") != std::string::npos);
  EXPECT(room.on_key(w, 'G'));
  EXPECT(room.on_key(w, 'L'));
  EXPECT(room.ships_open() && !room.resources_open());
  gsg::draw::Image img(1600, 900, {0, 0, 0, 0});
  EXPECT(click_until(room, w, img, 150, 300, [&] { return !w.forces().fleets().empty(); }, 1400));
  EXPECT(w.forces().fleets().size() == 1 && w.forces().fleets().front().port == "aaa_cap");
  for (int i = 0; i < 60 && w.forces().fleets().front().building(); ++i) gsg::apply_forces_day(w);
  const auto fleet = w.forces().fleets().front().id;
  EXPECT(!w.forces().find_fleet(fleet)->building());
  const auto sent = room.on_right_click(w, "bbb_2");
  EXPECT(sent.message.find("by sea") != std::string::npos);
  EXPECT(w.forces().find_company(r.company)->fleet == fleet);
  // Aboard it is drawn as its fleet, and every card still paints.
  for (int i = 0; i < 5 && !w.forces().find_company(r.company)->aboard(); ++i) gsg::apply_forces_day(w);
  EXPECT(w.forces().find_company(r.company)->aboard());
  room.paint(img, w, projector(), 0.f);
  EXPECT(room.status() == sent.message);
  // Once the fleet turns back, the line about the trip is no longer so.
  EXPECT(gsg::order_fleet_home(w, fleet) == gsg::ForcesError::None);
  room.paint(img, w, projector(), 0.f);
  EXPECT(room.status().empty());
  for (const char key : {'K', 'E', 'C', 'G', 'L'}) {
    EXPECT(room.on_key(w, key));
    room.paint(img, w, projector(), 0.f);
  }
}

void test_fleet_is_picked_and_sails() {
  auto w = make_island_world();
  EXPECT(w.set_war("aaa", "bbb", true));
  EXPECT(gsg::build_ship(w, "aaa", "aaa_cap", gsg::ShipClass::TransportBoat).error == gsg::ForcesError::None);
  w.forces().fleets().front().build_days = 0;
  w.forces().fleets().front().name = "1st Fleet";
  const auto fleet = w.forces().fleets().front().id;
  gsg::warroom::WarRoom room;
  gsg::draw::Image img(1600, 900, {0, 0, 0, 0});
  // Its badge stands over the port, at (350, 350).
  EXPECT(click_until(room, w, img, 180, 380, [&] { return room.selected_fleet() == fleet; }));
  EXPECT(room.selected_company() == 0);
  EXPECT(room.on_right_click(w, "aaa_2").message.find("o port") != std::string::npos);  // inland
  EXPECT(!w.forces().find_fleet(fleet)->at_sea());
  EXPECT(room.on_right_click(w, "bbb_2").consumed);
  EXPECT(w.forces().find_fleet(fleet)->to == "bbb_2");
  EXPECT(room.on_key(w, 'T'));  // home again
  EXPECT(w.forces().find_fleet(fleet)->to != "bbb_2");
  room.select_company(1);
  EXPECT(room.selected_fleet() == 0);
}

void test_crowded_towns_are_moved_apart() {
  std::vector<gsg::tacmap::TownMarker> towns(4);
  for (auto& t : towns) t.at = {100.f, 100.f};
  gsg::tacmap::spread_towns(towns, {{100.f, 100.f}}, 60.f);
  for (std::size_t i = 0; i < towns.size(); ++i) {
    EXPECT(std::hypot(towns[i].at.x - 100.f, towns[i].at.y - 100.f) > 59.f);
    for (std::size_t j = 0; j < i; ++j) {
      EXPECT(std::hypot(towns[i].at.x - towns[j].at.x, towns[i].at.y - towns[j].at.y) > 59.f);
    }
  }
}

} // namespace

void test_orders_answer_every_time() {
  auto w = make_world();
  gsg::warroom::WarRoom room;
  const auto paint = [&](float t) {
    gsg::draw::Image img(1600, 900, {0, 0, 0, 0});
    room.paint(img, w, projector(), t);
    return img;
  };
  const auto same = [](const gsg::draw::Image& a, const gsg::draw::Image& b) {
    return std::equal(a.bytes().begin(), a.bytes().end(), b.bytes().begin());
  };
  (void)paint(0.f);
  EXPECT(room.on_key(w, 'M'));  // no company selected: it says so
  const auto said = paint(1.f);
  const auto quiet = paint(20.f);
  EXPECT(!same(said, quiet));
  EXPECT(room.on_key(w, 'M'));  // and says so again
  EXPECT(same(paint(21.f), said));

  // E closes the card it opened.
  const auto r = gsg::purchase_company(w, "aaa", "aaa_cap", {3, 0, 0, 0, 0, 0});
  room.select_company(r.company);
  EXPECT(room.on_key(w, 'E') && room.raise_open());
  EXPECT(room.on_key(w, 'E') && !room.raise_open());
}

int main() {
  test_paint_shows_companies_and_hq();
  test_tired_company_is_marked();
  test_crisis_marks_the_border();
  test_strait_shows_who_holds_it();
  test_right_click_orders_move();
  test_raise_card_buys_a_company();
  test_raise_card_buys_at_a_price_point();
  test_company_card();
  test_design_card();
  test_wide_and_small_windows_keep_the_company_card_on_screen();
  test_engagement_waits_and_auto_resolves();
  test_manual_fight_is_handed_to_caller();
  test_uprising_card_sends_the_nearest_company();
  test_relief_is_not_a_worn_out_company();
  test_ships_are_built_and_carry_a_company();
  test_fleet_is_picked_and_sails();
  test_crowded_towns_are_moved_apart();
  test_orders_answer_every_time();
  if (g_failed) {
    std::fprintf(stderr, "%d expectation(s) failed\n", g_failed);
    return 1;
  }
  std::puts("warroom tests passed");
  return 0;
}
