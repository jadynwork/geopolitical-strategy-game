// Sea lanes and straits (sea.hpp, D-064).
#include "gsg/data/loader.hpp"
#include "gsg/data/statistics.hpp"
#include "gsg/sim/forces.hpp"
#include "gsg/sim/goods.hpp"
#include "gsg/sim/sea.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/sim/world_state.hpp"
#include "test_harness.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

// Four islands: aaa west of the strait, bbb east of it, ccc on its shore.
// ddd lies in a bay behind the strait: there is no other way there.
constexpr const char* k_map_csv =
    "region_id,lat,lon,area_km2,terrain,neighbors,oil,gas,minerals,farmland,timber\n"
    "aaa_cap,0.5,0.0,20000,plains,,0,0,0,0,0\n"
    "bbb_cap,0.5,10.0,20000,plains,,0,0,0,0,0\n"
    "ccc_cap,0.5,5.0,20000,plains,,0,0,0,0,0\n"
    "ddd_cap,3.0,12.0,20000,plains,,0,0,0,0,0\n";

// Straight through the strait is 10 degrees; around by the south, 14.14.
constexpr const char* k_sea_csv =
    "# a comment\n"
    "point,west,0,0\n"
    "point,east,0,10\n"
    "point,south,-5,5\n"
    "point,bay,2,5\n"
    "strait,narrows,The Narrows,0,5,ccc_cap\n"
    "lane,west,narrows\n"
    "lane,narrows,east,0 7;0 8\n"
    "lane,west,south\n"
    "lane,south,east\n"
    "lane,narrows,bay\n"
    "access,aaa,west\n"
    "access,bbb,east\n"
    "access,ccc,narrows\n"
    "access,ddd,bay\n";

gsg::WorldState make_world() {
  gsg::WorldState w;
  const auto country = [](const char* id, double army) {
    gsg::CountryState c;
    c.id = id;
    c.name = id;
    c.iso2 = std::string(id).substr(0, 2);
    c.capital_region = std::string(id) + "_cap";
    c.army_strength = army;
    c.external.world_weight = 1.0;
    return c;
  };
  const auto region = [](const char* id, const char* owner) {
    gsg::RegionState r;
    r.id = id;
    r.country = owner;
    r.name = id;
    r.population = 1.0e6;
    r.gdp = 1000.0;
    return r;
  };
  w.set_countries({country("aaa", 5.0), country("bbb", 5.0), country("ccc", 2.0),
                   country("ddd", 1.0)});
  w.set_regions({region("aaa_cap", "aaa"), region("bbb_cap", "bbb"), region("ccc_cap", "ccc"),
                 region("ddd_cap", "ddd")});
  auto map = std::make_shared<gsg::RegionMap>(*gsg::parse_region_map(k_map_csv));
  map->sea = gsg::parse_sea_map(k_sea_csv, *map);
  w.forces().set_map(map);
  return w;
}

bool near(double a, double b, double eps) { return std::abs(a - b) <= eps; }

bool rejects(const std::string& csv) {
  const auto map = gsg::parse_region_map(k_map_csv);
  try {
    (void)gsg::parse_sea_map(csv, *map);
  } catch (const std::runtime_error&) {
    return true;
  }
  return false;
}

} // namespace

GSG_TEST(sea_map_knows_the_way_around_a_strait) {
  const auto w = make_world();
  const auto& sea = *w.forces().map()->sea;
  GSG_EXPECT(sea.straits.size() == 1 && sea.straits[0].name == "The Narrows");
  GSG_EXPECT(sea.lanes[1].line.size() == 4); // two bends
  const auto at = [&](const char* id) { return sea.country(id); };
  GSG_EXPECT(near(sea.detour(0, at("aaa"), at("bbb")), std::sqrt(2.0) - 1.0, 0.01));
  GSG_EXPECT(sea.detour(0, at("aaa"), at("ddd")) < 0.0); // no other way
  GSG_EXPECT(at("zzz") == gsg::SeaMap::k_none);
  GSG_EXPECT(sea.detour(0, at("aaa"), at("zzz")) == 0.0);

  const auto direct = sea.lanes_from(at("aaa"))[at("bbb")];
  GSG_EXPECT(direct.size() == 2 && direct[0] == 1 && direct[1] == 0);
  const auto around = sea.lanes_from(at("aaa"), 1)[at("bbb")];
  GSG_EXPECT(around.size() == 2 && around[0] == 3 && around[1] == 2);
  GSG_EXPECT(sea.lanes_from(at("aaa"), 1)[at("ddd")].empty());
}

GSG_TEST(sea_map_rejects_bad_rows) {
  GSG_EXPECT(!rejects("point,west,0,0\n"));
  GSG_EXPECT(rejects("point,west,zero,0\n"));
  GSG_EXPECT(rejects("point,west,0,0\npoint,west,0,1\n"));
  GSG_EXPECT(rejects("point,west,0,0\nlane,west,nowhere\n"));
  GSG_EXPECT(rejects("strait,s,S,0,0,no_such_region\n"));
  GSG_EXPECT(rejects("river,west,0,0\n"));
}

GSG_TEST(strait_is_closed_to_the_holders_enemies) {
  auto w = make_world();
  auto c = gsg::sea_control(w);
  GSG_EXPECT(c.holder[0] == 2 && !c.any_closed);
  GSG_EXPECT(c.loss(0, 1) == 0.0);

  (void)w.set_war("ccc", "aaa", true);
  c = gsg::sea_control(w);
  GSG_EXPECT(c.any_closed && c.closed[0] == 1 && c.closed[1] == 0);
  // aaa's trade with bbb takes the longer way; with ddd there is none.
  GSG_EXPECT(near(c.loss(0, 1), std::sqrt(2.0) - 1.0, 0.01));
  GSG_EXPECT(near(c.loss(1, 0), c.loss(0, 1), 1e-9));
  GSG_EXPECT(c.loss(0, 3) == 1.0);
  GSG_EXPECT(c.loss(1, 3) == 0.0);

  // Its lanes now go around by the south.
  const auto lanes = gsg::lane_traffic(w, c, 0);
  GSG_EXPECT(lanes[1] == 0.0 && lanes[2] > 0.0 && lanes[3] > 0.0);
  // aaa needs the strait for all three, open or not.
  GSG_EXPECT(near(gsg::strait_traffic(w, c, 0)[0], 1.0, 1e-9));
}

GSG_TEST(taking_the_shore_takes_the_strait) {
  auto w = make_world();
  (void)w.set_war("ccc", "aaa", true);
  for (auto& r : w.regions()) {
    if (r.id == "ccc_cap") r.country = "aaa";
  }
  auto c = gsg::sea_control(w);
  GSG_EXPECT(c.holder[0] == 0);
  GSG_EXPECT(c.closed[0] == 0 && c.closed[2] == 1);
  // Nobody holds a shore in revolt.
  for (auto& r : w.regions()) {
    if (r.id == "ccc_cap") r.rebelling = true;
  }
  c = gsg::sea_control(w);
  GSG_EXPECT(c.holder[0] == w.countries().size() && !c.any_closed);
}

GSG_TEST(a_stronger_fleet_forces_the_strait) {
  auto w = make_world();
  (void)w.set_war("ccc", "aaa", true);
  // 80% of aaa's 5 beats ccc's 2, once aaa can project power.
  w.find_country("aaa")->government.adopted.push_back("forward_basing");
  GSG_EXPECT(!gsg::sea_control(w).any_closed);
  // A power allied to the shore holds it in its place, when stronger.
  auto* b = w.find_country("bbb");
  b->army_strength = 20.0;
  b->government.adopted.push_back("forward_basing");
  (void)w.set_alliance("bbb", "ccc", true);
  auto c = gsg::sea_control(w);
  GSG_EXPECT(c.holder[0] == 1 && !c.any_closed);
  (void)w.set_war("bbb", "aaa", true);
  c = gsg::sea_control(w);
  GSG_EXPECT(c.closed[0] == 1); // 4 against 16
}

GSG_TEST(a_closed_strait_shrinks_private_trade) {
  // Food aaa takes in from each seller in one day; it has none itself.
  const auto imports = [](bool closed, bool ddd_sells) {
    auto w = make_world();
    (void)w.seed_goods_output(*w.forces().map());
    for (auto& r : w.regions()) {
      const double use = r.population * gsg::EconomyParams::k_food_consumption_per_population;
      const bool sells = r.country == "bbb" || (ddd_sells && r.country == "ddd");
      r.food = r.country == "aaa" ? 0.0
                                  : use * (gsg::GoodsParams::k_export_keep_days + (sells ? 60.0 : 0.0));
    }
    if (closed) (void)w.set_war("ccc", "aaa", true);
    w.apply_international_trade_day();
    return std::vector<double>{w.countries()[0].last_food_imported,
                               w.countries()[1].last_food_exported,
                               w.countries()[3].last_food_exported};
  };
  // bbb alone sells: the longer way carries that much less.
  const double open = imports(false, false)[0];
  GSG_EXPECT(open > 0.0);
  GSG_EXPECT(near(imports(true, false)[0], open * (2.0 - std::sqrt(2.0)), 0.01 * open));
  // ddd sells too while the strait is open, and nothing once it is closed.
  GSG_EXPECT(imports(false, true)[2] > 0.0);
  const auto cut = imports(true, true);
  GSG_EXPECT(cut[2] == 0.0 && cut[1] > 0.0);
}

GSG_TEST(roster_sea_lanes_cover_every_country) {
  const char* env = std::getenv("GSG_DATA_ROOT");
  if (!env) return;
  const fs::path root = fs::path(env) / "world" / "roster";
  const auto loaded = gsg::data::load_world((root / "countries.gsd").string(),
                                            (root / "regions.gsd").string());
  GSG_EXPECT(loaded.ok());
  gsg::Simulation sim{};
  sim.load_world_data(*loaded.world);
  const auto map = gsg::load_region_map((root / "region_geo.csv").string());
  GSG_EXPECT(map && map->sea);
  if (!map || !map->sea) return;
  const auto& sea = *map->sea;
  GSG_EXPECT(sea.straits.size() == 8);
  std::size_t missing = 0;
  for (const auto& c : sim.world().countries()) {
    missing += sea.country(c.id) == gsg::SeaMap::k_none ? 1u : 0u;
  }
  GSG_EXPECT(missing == 0);
  const auto way = [&](const char* strait, const char* a, const char* b) {
    for (std::size_t s = 0; s < sea.straits.size(); ++s) {
      if (sea.straits[s].name == strait) return sea.detour(s, sea.country(a), sea.country(b));
    }
    return -9.0;
  };
  // Europe to Asia is about a third longer around Africa.
  GSG_EXPECT(near(way("Suez Canal", "DEU", "CHN"), 0.32, 0.08));
  GSG_EXPECT(way("Strait of Hormuz", "KWT", "JPN") > 1.0);
  GSG_EXPECT(way("Turkish Straits", "UKR", "ESP") > 0.5);
  GSG_EXPECT(way("Suez Canal", "USA", "CHN") == 0.0);

  // A war with Egypt costs Germany part of its trade with Asia as well.
  auto& w = sim.world();
  std::string error;
  const auto rows = gsg::data::load_statistics_file(
      (fs::path(env) / "world" / "statistics" / "indicators.csv").string(), error);
  (void)w.seed_external_sector(rows);
  sim.tick_one_day(); // no map: only the war itself would block trade
  (void)w.set_war("DEU", "EGY", true);
  sim.tick_one_day();
  const double war_only = w.find_country("DEU")->industry_explain.blocked;
  w.forces().set_map(map);
  sim.tick_one_day();
  GSG_EXPECT(w.find_country("DEU")->industry_explain.blocked > war_only + 0.05);
}
