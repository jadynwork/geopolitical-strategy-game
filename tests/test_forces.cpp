#include "gsg/data/loader.hpp"
#include "gsg/sim/company_quality.hpp"
#include "gsg/sim/equipment.hpp"
#include "gsg/sim/fiscal.hpp"
#include "gsg/sim/forces.hpp"
#include "gsg/sim/save.hpp"
#include "gsg/sim/settlement.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/sim/world_state.hpp"
#include "test_harness.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <string>

namespace fs = std::filesystem;

namespace {

// aaa_cap - aaa_2 - bbb_2 - bbb_cap ; ccc_cap touches aaa_2.
constexpr const char* k_map_csv =
    "# test map\n"
    "region_id,lat,lon,area_km2,terrain,neighbors,oil,gas,minerals,farmland,timber\n"
    "aaa_cap,10.0,10.0,20000,plains,aaa_2,0.8,0,0,0.5,0\n"
    "aaa_2,10.0,10.5,20000,plains,aaa_cap;bbb_2;ccc_cap,0,0,0,0,0\n"
    "bbb_2,10.0,11.0,20000,plains,aaa_2;bbb_cap,0,0,0,0,0\n"
    "bbb_cap,10.0,11.5,20000,urban,bbb_2,0,0,0,0,0\n"
    "ccc_cap,10.5,10.5,20000,mountain,aaa_2,0,0,0,0,0\n";

gsg::UnitCounts units(int rifle, int mech = 0, int tank = 0) {
  gsg::UnitCounts u{};
  u[static_cast<std::size_t>(gsg::UnitKind::Rifle)] = static_cast<std::uint16_t>(rifle);
  u[static_cast<std::size_t>(gsg::UnitKind::Mechanized)] = static_cast<std::uint16_t>(mech);
  u[static_cast<std::size_t>(gsg::UnitKind::Tank)] = static_cast<std::uint16_t>(tank);
  return u;
}

gsg::WorldState make_world() {
  gsg::WorldState world;
  auto country = [](const char* id, const char* cap) {
    gsg::CountryState c;
    c.id = id;
    c.name = id;
    c.iso2 = std::string(id).substr(0, 2);
    c.capital_region = cap;
    c.treasury = 100.0;
    c.army_strength = 2.0;
    c.readiness = 0.6;
    return c;
  };
  auto region = [](const char* id, const char* owner) {
    gsg::RegionState r;
    r.id = id;
    r.country = owner;
    r.name = id;
    r.population = 1.0e6;
    r.infrastructure = 0.5;
    return r;
  };
  world.set_countries({country("aaa", "aaa_cap"), country("bbb", "bbb_cap"),
                       country("ccc", "ccc_cap")});
  world.set_regions({region("aaa_cap", "aaa"), region("aaa_2", "aaa"), region("bbb_2", "bbb"),
                     region("bbb_cap", "bbb"), region("ccc_cap", "ccc")});
  world.forces().set_map(gsg::parse_region_map(k_map_csv));
  world.set_player_country("aaa");
  return world;
}

const gsg::RegionState* region(const gsg::WorldState& w, const char* id) {
  for (const auto& r : w.regions()) {
    if (r.id == id) return &r;
  }
  return nullptr;
}

void run_days(gsg::WorldState& w, int days) {
  for (int i = 0; i < days; ++i) gsg::apply_forces_day(w);
}

} // namespace

GSG_TEST(forces_region_map_parses_neighbors_and_deposits) {
  const auto map = gsg::parse_region_map(k_map_csv);
  GSG_EXPECT(map->regions.size() == 5);
  const auto* a2 = map->find("aaa_2");
  GSG_EXPECT(a2 != nullptr);
  GSG_EXPECT(a2->neighbors.size() == 3);
  GSG_EXPECT(map->find("bbb_cap")->terrain == gsg::Terrain::Urban);
  GSG_EXPECT(map->find("aaa_cap")->deposits[0] > 0.79);
  const double km = gsg::region_distance_km(*map->find("aaa_cap"), *a2);
  GSG_EXPECT(km > 50.0 && km < 60.0);
}

GSG_TEST(forces_needs_rotation_at_a_quarter_wounded) {
  GSG_EXPECT(!gsg::needs_rotation(100, 0));
  GSG_EXPECT(!gsg::needs_rotation(76, 24));
  GSG_EXPECT(gsg::needs_rotation(75, 25));
  GSG_EXPECT(!gsg::needs_rotation(0, 0));
}

GSG_TEST(forces_purchase_pays_and_creates_company) {
  auto w = make_world();
  const double before = w.find_country("aaa")->treasury;
  const auto r = gsg::purchase_company(w, "aaa", "aaa_cap", units(3, 1));
  GSG_EXPECT(r.error == gsg::ForcesError::None);
  GSG_EXPECT(r.cost_money > 0.0);
  GSG_EXPECT(w.find_country("aaa")->treasury < before);
  const auto* c = w.forces().find_company(r.company);
  GSG_EXPECT(c != nullptr);
  GSG_EXPECT(c->troops == 120);
  GSG_EXPECT(c->vehicles == 4);
  GSG_EXPECT(c->name == "1st Infantry Company");
  GSG_EXPECT(c->training_days == 30);
  // Second infantry company gets the next ordinal.
  const auto r2 = gsg::purchase_company(w, "aaa", "aaa_2", units(4));
  GSG_EXPECT(w.forces().find_company(r2.company)->name == "2nd Infantry Company");
}

GSG_TEST(forces_purchase_refusals) {
  auto w = make_world();
  GSG_EXPECT(gsg::purchase_company(w, "aaa", "bbb_cap", units(1)).error ==
             gsg::ForcesError::NotOwnRegion);
  GSG_EXPECT(gsg::purchase_company(w, "aaa", "aaa_cap", units(0)).error ==
             gsg::ForcesError::NoUnits);
  GSG_EXPECT(gsg::purchase_company(w, "aaa", "aaa_cap", units(9)).error ==
             gsg::ForcesError::TooManyUnits);
  w.find_country("aaa")->treasury = 0.0;
  GSG_EXPECT(gsg::purchase_company(w, "aaa", "aaa_cap", units(1)).error ==
             gsg::ForcesError::NotEnoughMoney);
  GSG_EXPECT(w.forces().companies().empty());
}

GSG_TEST(forces_move_only_through_allowed_regions) {
  auto w = make_world();
  const auto id = gsg::purchase_company(w, "aaa", "aaa_cap", units(3)).company;
  GSG_EXPECT(gsg::order_move(w, id, "aaa_2") == gsg::ForcesError::Training);
  w.forces().find_company(id)->training_days = 0;
  // Peace: foreign regions are closed.
  GSG_EXPECT(gsg::order_move(w, id, "bbb_cap") == gsg::ForcesError::NoPath);
  GSG_EXPECT(gsg::order_move(w, id, "aaa_2") == gsg::ForcesError::None);
  run_days(w, 6);
  GSG_EXPECT(w.forces().find_company(id)->region == "aaa_2");
  GSG_EXPECT(w.forces().find_company(id)->order == gsg::CompanyOrder::Hold);
  // War opens the enemy's regions.
  GSG_EXPECT(w.set_war("aaa", "bbb", true));
  std::vector<std::string> path;
  GSG_EXPECT(gsg::order_move(w, id, "bbb_cap", &path) == gsg::ForcesError::None);
  GSG_EXPECT(path.size() == 2);
  GSG_EXPECT(path[0] == "bbb_2");
}

GSG_TEST(forces_invasion_engages_garrison_and_captures) {
  auto w = make_world();
  w.find_country("aaa")->treasury = 1.0e6;
  const auto id = gsg::purchase_company(w, "aaa", "aaa_2", units(0, 2, 4)).company;
  w.forces().find_company(id)->training_days = 0;
  w.find_country("bbb")->army_strength = 0.5;
  GSG_EXPECT(w.set_war("aaa", "bbb", true));
  GSG_EXPECT(gsg::order_move(w, id, "bbb_2") == gsg::ForcesError::None);
  run_days(w, 5);
  GSG_EXPECT(region(w, "bbb_2")->country == "aaa");
  GSG_EXPECT(!w.forces().recent_reports().empty());
  const auto& rep = w.forces().recent_reports().back();
  GSG_EXPECT(rep.region_captured);
  GSG_EXPECT(rep.outcome.winner == gsg::EngagementWinner::Attacker);
  GSG_EXPECT(rep.outcome.defender_killed > 0);
  GSG_EXPECT(region(w, "bbb_2")->unrest > 0.2);
}

GSG_TEST(forces_player_engagement_waits_for_choice) {
  auto w = make_world();
  w.forces().set_auto_resolve_player(false);
  const auto id = gsg::purchase_company(w, "aaa", "aaa_2", units(3)).company;
  w.forces().find_company(id)->training_days = 0;
  GSG_EXPECT(w.set_war("aaa", "bbb", true));
  GSG_EXPECT(gsg::order_move(w, id, "bbb_2") == gsg::ForcesError::None);
  run_days(w, 5);
  GSG_EXPECT(w.forces().engagements().size() == 1);
  const auto e = w.forces().engagements().front();
  GSG_EXPECT(e.awaiting_player);
  GSG_EXPECT(e.defender == 0);
  GSG_EXPECT(e.garrison_troops > 0);
  const auto in = gsg::engagement_input(w, e);
  GSG_EXPECT(in.player_is_attacker);
  GSG_EXPECT(in.attacker.troops == 90);
  // Nothing happens while it waits.
  run_days(w, 3);
  GSG_EXPECT(w.forces().engagements().size() == 1);
  GSG_EXPECT(gsg::auto_resolve_pending(w, e.id));
  GSG_EXPECT(w.forces().engagements().empty());
  GSG_EXPECT(w.forces().recent_reports().size() == 1);
}

GSG_TEST(forces_companies_meet_and_fight) {
  auto w = make_world();
  w.find_country("bbb")->treasury = 1.0e6;
  const auto a = gsg::purchase_company(w, "aaa", "aaa_2", units(4)).company;
  const auto b = gsg::purchase_company(w, "bbb", "bbb_2", units(0, 0, 4)).company;
  w.forces().find_company(a)->training_days = 0;
  w.forces().find_company(b)->training_days = 0;
  GSG_EXPECT(w.set_war("aaa", "bbb", true));
  GSG_EXPECT(gsg::order_move(w, b, "aaa_2") == gsg::ForcesError::None);
  run_days(w, 4);
  bool fought = false;
  for (const auto& r : w.forces().recent_reports()) {
    if (r.region == "aaa_2" && r.attacker_country == "bbb") fought = true;
  }
  GSG_EXPECT(fought);
}

GSG_TEST(forces_resolver_hook_is_used) {
  auto w = make_world();
  int calls = 0;
  w.forces().set_resolver([&](const gsg::EngagementInput& in) {
    ++calls;
    gsg::EngagementOutcome o;
    o.winner = gsg::EngagementWinner::Defender;
    o.attacker_killed = in.attacker.troops / 10;
    return o;
  });
  const auto id = gsg::purchase_company(w, "aaa", "aaa_2", units(3)).company;
  w.forces().find_company(id)->training_days = 0;
  GSG_EXPECT(w.set_war("aaa", "bbb", true));
  GSG_EXPECT(gsg::order_move(w, id, "bbb_2") == gsg::ForcesError::None);
  run_days(w, 5);
  GSG_EXPECT(calls >= 1);
  GSG_EXPECT(region(w, "bbb_2")->country == "bbb");
  // Beaten attacker fell back to its own ground.
  GSG_EXPECT(w.forces().find_company(id)->region == "aaa_2");
  GSG_EXPECT(w.forces().find_company(id)->troops == 90 - 9);
}

GSG_TEST(forces_auto_resolve_is_deterministic_and_terrain_helps_defender) {
  gsg::EngagementInput in;
  in.seed = 42;
  in.attacker.troops = 120;
  in.attacker.attack = 4.0;
  in.attacker.defense = 4.0;
  in.defender.troops = 120;
  in.defender.attack = 4.0;
  in.defender.defense = 4.0;
  const auto o1 = gsg::auto_resolve_engagement(in);
  const auto o2 = gsg::auto_resolve_engagement(in);
  GSG_EXPECT(o1.attacker_killed == o2.attacker_killed);
  GSG_EXPECT(o1.territory_secured01 == o2.territory_secured01);
  in.terrain = gsg::Terrain::Mountain;
  const auto o3 = gsg::auto_resolve_engagement(in);
  GSG_EXPECT(o3.territory_secured01 < o1.territory_secured01);
  GSG_EXPECT(o3.attacker_killed + o3.attacker_wounded >= o1.attacker_killed + o1.attacker_wounded);
}

GSG_TEST(forces_resource_site_pays_owner) {
  auto w = make_world();
  w.find_country("aaa")->treasury = 1.0e6;
  GSG_EXPECT(gsg::develop_site(w, "aaa", "aaa_2", gsg::ResourceKind::Oil).error ==
             gsg::ForcesError::NoDeposit);
  const auto r = gsg::develop_site(w, "aaa", "aaa_cap", gsg::ResourceKind::Oil);
  GSG_EXPECT(r.error == gsg::ForcesError::None);
  GSG_EXPECT(w.forces().sites().at("aaa_cap")[0] == 1);
  const double before = w.find_country("aaa")->treasury;
  gsg::apply_forces_day(w);
  const double gained = w.find_country("aaa")->treasury - before;
  GSG_EXPECT(gained > 0.0);
  GSG_EXPECT(w.forces().summary_of("aaa").resource_revenue_musd_year > 0.0);
  // Captured: the new owner collects.
  for (auto& reg : w.regions()) {
    if (reg.id == "aaa_cap") reg.country = "bbb";
  }
  const double b_before = w.find_country("bbb")->treasury;
  gsg::apply_forces_day(w);
  GSG_EXPECT(w.find_country("bbb")->treasury > b_before);
  // Highest level stops further building.
  for (auto& reg : w.regions()) {
    if (reg.id == "aaa_cap") reg.country = "aaa";
  }
  GSG_EXPECT(gsg::develop_site(w, "aaa", "aaa_cap", gsg::ResourceKind::Oil).error ==
             gsg::ForcesError::None);
  GSG_EXPECT(gsg::develop_site(w, "aaa", "aaa_cap", gsg::ResourceKind::Oil).error ==
             gsg::ForcesError::None);
  GSG_EXPECT(gsg::develop_site(w, "aaa", "aaa_cap", gsg::ResourceKind::Oil).error ==
             gsg::ForcesError::MaxLevel);
}

GSG_TEST(forces_upkeep_is_charged_daily) {
  auto w = make_world();
  (void)gsg::purchase_company(w, "aaa", "aaa_cap", units(4));
  const double before = w.find_country("aaa")->treasury;
  gsg::apply_forces_day(w);
  GSG_EXPECT(w.find_country("aaa")->treasury < before);
  GSG_EXPECT(w.forces().summary_of("aaa").companies == 1);
  GSG_EXPECT(w.forces().summary_of("aaa").troops == 120);
}

GSG_TEST(forces_pay_is_only_short_when_lenders_cut) {
  auto w = make_world();
  (void)gsg::purchase_company(w, "aaa", "aaa_cap", units(4));
  auto& c = *w.find_country("aaa");
  c.fiscal.active = true;
  c.fiscal.cost_base = c.macro.cost_scale = 1.0;
  // Days as the economy leaves them: what was owed is borrowed, no cash.
  const auto broke = [&](int days) {
    for (int i = 0; i < days; ++i) {
      c.treasury = 0.0;
      gsg::apply_forces_day(w);
    }
    return w.forces().companies().front().morale;
  };
  const double rest = gsg::ForcesParams::k_rest_morale;
  GSG_EXPECT(std::abs(broke(300) - rest) < 1e-9); // loans pay the army
  const double bill = -c.treasury;
  GSG_EXPECT(bill > 0.0 && w.forces().summary_of("aaa").unpaid01 == 0.0);

  // Lenders allow 70% of the budget: the army gets 70% of its pay, the rest
  // is not owed to anyone, and morale settles 30 points lower.
  c.macro.cost_scale = 0.7;
  GSG_EXPECT(broke(1) < rest);
  GSG_EXPECT(std::abs(-c.treasury - 0.7 * bill) < 1e-9);
  GSG_EXPECT(std::abs(w.forces().summary_of("aaa").unpaid01 - 0.3) < 1e-9);
  GSG_EXPECT(std::abs(w.forces().summary_of("aaa").last_upkeep - 0.7 * bill) < 1e-9);
  GSG_EXPECT(std::abs(broke(1500) - (rest - 0.3)) < 0.01);

  // Cash of its own pays the army in full, and morale comes back.
  c.treasury = 1.0e6;
  run_days(w, 600);
  GSG_EXPECT(w.forces().summary_of("aaa").unpaid01 == 0.0);
  GSG_EXPECT(std::abs(w.forces().companies().front().morale - rest) < 0.01);
}

GSG_TEST(forces_sector_move_inside_region) {
  auto w = make_world();
  const auto id = gsg::purchase_company(w, "aaa", "aaa_cap", units(3)).company;
  GSG_EXPECT(gsg::order_sector(w, id, 10.0, 10.0, 10.2, 10.0) == gsg::ForcesError::Training);
  auto* c = w.forces().find_company(id);
  c->training_days = 0;
  GSG_EXPECT(!c->has_site());
  // About 22 km north: more than one day on foot.
  GSG_EXPECT(gsg::order_sector(w, id, 10.0, 10.0, 10.2, 10.0) == gsg::ForcesError::None);
  c = w.forces().find_company(id);
  GSG_EXPECT(c->has_site() && c->site_moving && c->order == gsg::CompanyOrder::Move);
  GSG_EXPECT(c->site_leg_km() > 20.0 && c->site_leg_km() < 24.0);
  const double eta = gsg::company_eta_days(w, *c);
  GSG_EXPECT(eta > 0.0);
  double lat = 0.0;
  double lon = 0.0;
  run_days(w, 1);
  c = w.forces().find_company(id);
  GSG_EXPECT(c->region == "aaa_cap");
  GSG_EXPECT(c->site_now(lat, lon));
  if (c->site_moving) GSG_EXPECT(lat > 10.0 && lat < 10.2);
  run_days(w, 6);
  c = w.forces().find_company(id);
  GSG_EXPECT(!c->site_moving && c->order == gsg::CompanyOrder::Hold);
  GSG_EXPECT(c->site_now(lat, lon) && lat == 10.2 && lon == 10.0);
  // A route to another region ends the spot (the map places it there).
  GSG_EXPECT(gsg::order_move(w, id, "aaa_2") == gsg::ForcesError::None);
  run_days(w, 6);
  c = w.forces().find_company(id);
  GSG_EXPECT(c->region == "aaa_2" && !c->has_site());
  // Orders mid-move stop it where it is.
  GSG_EXPECT(gsg::order_sector(w, id, 10.0, 10.5, 10.0, 10.9) == gsg::ForcesError::None);
  run_days(w, 1);
  c = w.forces().find_company(id);
  const bool was_moving = c->site_moving;
  GSG_EXPECT(gsg::order_hold(w, id, true) == gsg::ForcesError::None);
  c = w.forces().find_company(id);
  GSG_EXPECT(!c->site_moving && c->order == gsg::CompanyOrder::Defend);
  if (was_moving) GSG_EXPECT(c->site_lon > 10.5 && c->site_lon < 10.9);
  GSG_EXPECT(gsg::order_sector(w, id, 0.0, 0.0, 95.0, 0.0) == gsg::ForcesError::UnknownRegion);
}

GSG_TEST(forces_save_load_round_trip) {
  if (const char* env = std::getenv("GSG_DATA_ROOT")) {
    const fs::path root = fs::path(env) / "world" / "example";
    const auto result = gsg::data::load_world((root / "countries.gsd").string(),
                                              (root / "regions.gsd").string());
    GSG_EXPECT(result.ok());
    gsg::Simulation sim{};
    sim.load_world_data(*result.world);
    auto& w = sim.world();
    gsg::seed_starting_forces(w);
    GSG_EXPECT(!w.forces().companies().empty());
    auto& first = w.forces().companies().front();
    first.path = {"x", "y"};
    first.progress_km = 3.5;
    first.wounded = 7;
    w.forces().war_declarations().push_back(
        {200, first.owner, "zzz", gsg::WarReason::DefendAlly});
    first.lead_squad = {{"SGT. KONE", 0, 0.45, 0.3}, {"BMP-2 IFV", 7, 1.0, 0.125}};
    if (w.forces().companies().size() > 1) {
      // A sector move in progress survives the round trip.
      auto& second = w.forces().companies()[1];
      second.training_days = 0;
      second.engagement = 0;
      GSG_EXPECT(gsg::order_sector(w, second.id, 10.0, 20.0, 10.3, 20.1) == gsg::ForcesError::None);
    }
    w.forces().sites()[w.regions().front().id] = gsg::SiteLevels{1, 0, 2, 0, 0};
    w.forces().depots().push_back(w.regions().front().id); // fix log item 17
    for (int i = 0; i < 3; ++i) sim.tick_one_day();
    const auto text = gsg::serialize_simulation(sim);
    GSG_EXPECT(text.find("version=54") != std::string::npos);
    gsg::Simulation loaded{};
    gsg::deserialize_simulation(loaded, text);
    GSG_EXPECT(loaded.world().forces().depots().size() == 1);
    GSG_EXPECT(loaded.world().forces() == sim.world().forces());
    GSG_EXPECT(loaded == sim);
    sim.tick_one_day();
    loaded.tick_one_day();
    GSG_EXPECT(loaded == sim);
  }
}

GSG_TEST(forces_roster_region_map_covers_roster) {
  if (const char* env = std::getenv("GSG_DATA_ROOT")) {
    const fs::path root = fs::path(env) / "world" / "roster";
    const auto map = gsg::load_region_map((root / "region_geo.csv").string());
    GSG_EXPECT(map->regions.size() > 3000);
    std::size_t isolated = 0;
    for (const auto& g : map->regions) {
      if (g.neighbors.empty()) ++isolated;
      GSG_EXPECT(g.lat >= -90.0 && g.lat <= 90.0);
    }
    GSG_EXPECT(isolated == 0);
    // Land border across countries: France touches Germany somewhere.
    bool fr_de = false;
    for (const auto& g : map->regions) {
      if (g.id.rfind("FRA_", 0) != 0) continue;
      for (const auto n : g.neighbors) {
        if (map->regions[n].id.rfind("DEU_", 0) == 0) fr_de = true;
      }
    }
    GSG_EXPECT(fr_de);
  }
}

// ---------------------------------------------------------------- rebels
// Fix log items 2 and 3: a rebelling region takes its share of the army and
// puts a force in the field that its owner can fight. Winning calms the
// region; the region never changes hands in these fights.

namespace {

// Pushes aaa_2 over the rebellion line: unrest high for the 30-day timer.
void start_rebellion(gsg::WorldState& w) {
  for (auto& r : w.regions()) {
    if (r.id == "aaa_2") {
      r.unrest = 1.0;
      r.high_unrest_days = gsg::EconomyParams::k_rebellion_days_required - 1;
    }
  }
  w.apply_rebellion_day();
}

} // namespace

GSG_TEST(rebels_take_their_share_of_the_army) {
  auto w = make_world();
  w.find_country("aaa")->army_strength = 10.0;
  start_rebellion(w);
  const auto* r = region(w, "aaa_2");
  GSG_EXPECT(r->rebelling);
  // aaa has two equal regions: half the army defects (before tie-down).
  GSG_EXPECT(r->rebel_strength > 4.99 && r->rebel_strength < 5.01);
  const double owner = w.find_country("aaa")->army_strength;
  GSG_EXPECT(owner < 5.0 + 1e-9);
  // Strength is conserved apart from the day's tie-down.
  const double tied = w.find_country("aaa")->last_army_tied_down;
  GSG_EXPECT(std::abs(owner + r->rebel_strength + tied - 10.0) < 1e-9);
}

GSG_TEST(rebels_are_fought_and_winning_lowers_unrest) {
  auto w = make_world();
  w.find_country("aaa")->army_strength = 10.0;
  start_rebellion(w);
  w.forces().set_auto_resolve_player(false);
  const auto id = gsg::purchase_company(w, "aaa", "aaa_cap", units(6, 2)).company;
  GSG_EXPECT(id != 0);
  w.forces().find_company(id)->training_days = 0;
  GSG_EXPECT(gsg::order_move(w, id, "aaa_2") == gsg::ForcesError::None);
  // The march stops on rebel ground and a rebel engagement starts.
  bool started = false;
  for (int d = 0; d < 6 && !started; ++d) {
    gsg::apply_forces_day(w);
    for (const auto& e : w.forces().engagements()) {
      if (e.rebels) {
        started = true;
        GSG_EXPECT(e.region == "aaa_2");
        GSG_EXPECT(e.attacker_country == "aaa");
        GSG_EXPECT(e.defender == 0);
        GSG_EXPECT(e.garrison_troops > 0);
        const auto in = gsg::engagement_input(w, e);
        GSG_EXPECT(in.defender.name == "aaa_2 rebels");
      }
    }
  }
  GSG_EXPECT(started);

  // Resolve it as a clear win for the owner.
  const auto e = w.forces().engagements().front();
  const double unrest_before = region(w, "aaa_2")->unrest;
  const double rebels_before = region(w, "aaa_2")->rebel_strength;
  gsg::EngagementOutcome out;
  out.winner = gsg::EngagementWinner::Attacker;
  out.defender_killed = 40;
  out.territory_secured01 = 1.0;
  GSG_EXPECT(gsg::resolve_engagement(w, e.id, out));
  const auto* r = region(w, "aaa_2");
  GSG_EXPECT(r->country == "aaa");
  GSG_EXPECT(r->unrest < unrest_before - gsg::ForcesParams::k_secure_unrest_relief + 1e-9);
  GSG_EXPECT(r->rebel_strength < rebels_before);
  GSG_EXPECT(!w.forces().recent_reports().back().region_captured);
}

GSG_TEST(rebels_beating_the_owner_raise_unrest) {
  auto w = make_world();
  w.find_country("aaa")->army_strength = 10.0;
  start_rebellion(w);
  for (auto& r : w.regions()) {
    if (r.id == "aaa_2") r.unrest = 0.8;
  }
  w.forces().set_auto_resolve_player(false);
  // No one can recruit on rebel ground: a company already stationed there.
  const auto id = gsg::purchase_company(w, "aaa", "aaa_cap", units(2)).company;
  GSG_EXPECT(id != 0);
  w.forces().find_company(id)->training_days = 0;
  w.forces().find_company(id)->region = "aaa_2";
  gsg::apply_forces_day(w);
  GSG_EXPECT(w.forces().engagements().size() == 1);
  const auto e = w.forces().engagements().front();
  GSG_EXPECT(e.rebels);
  gsg::EngagementOutcome out;
  out.winner = gsg::EngagementWinner::Defender;
  GSG_EXPECT(gsg::resolve_engagement(w, e.id, out));
  GSG_EXPECT(std::abs(region(w, "aaa_2")->unrest - (0.8 + gsg::ForcesParams::k_rebel_win_unrest)) <
             1e-9);
}

GSG_TEST(rebel_force_disbands_when_the_rebellion_ends_and_secedes_with_the_region) {
  auto w = make_world();
  w.find_country("aaa")->army_strength = 10.0;
  start_rebellion(w);
  for (auto& r : w.regions()) {
    if (r.id == "aaa_2") r.unrest = 0.1;
  }
  w.apply_rebellion_day();
  GSG_EXPECT(!region(w, "aaa_2")->rebelling);
  GSG_EXPECT(region(w, "aaa_2")->rebel_strength == 0.0);

  auto w2 = make_world();
  w2.find_country("aaa")->army_strength = 10.0;
  start_rebellion(w2);
  const double rebels = region(w2, "aaa_2")->rebel_strength;
  for (auto& r : w2.regions()) {
    if (r.id == "aaa_2") {
      r.rebelling_days = gsg::EconomyParams::k_secession_rebelling_days_required;
    }
  }
  w2.apply_rebellion_day();
  const auto* r = region(w2, "aaa_2");
  GSG_EXPECT(r->country != "aaa");
  const auto* breakaway = w2.find_country(r->country);
  GSG_EXPECT(breakaway != nullptr);
  // The breakaway keeps the rebel force on top of its GDP share.
  GSG_EXPECT(breakaway->army_strength > rebels - 1e-9);
  GSG_EXPECT(r->rebel_strength == 0.0);
}

GSG_TEST(ai_sends_companies_against_its_rebels) {
  auto w = make_world();
  w.set_player_country("bbb");
  w.find_country("aaa")->army_strength = 10.0;
  w.find_country("aaa")->treasury = 1.0e6;
  start_rebellion(w);
  const auto a1 = gsg::purchase_company(w, "aaa", "aaa_cap", units(3)).company;
  const auto a2 = gsg::purchase_company(w, "aaa", "aaa_cap", units(3)).company;
  GSG_EXPECT(a1 != 0 && a2 != 0);
  w.forces().find_company(a1)->training_days = 0;
  w.forces().find_company(a2)->training_days = 0;
  bool sent = false;
  for (int d = 0; d < 2 * static_cast<int>(gsg::ForcesParams::k_ai_period_days) && !sent; ++d) {
    gsg::apply_forces_day(w);
    for (const auto& c : w.forces().companies()) {
      if (c.owner == "aaa" && (c.region == "aaa_2" || (!c.path.empty() && c.path.back() == "aaa_2"))) {
        sent = true;
      }
    }
  }
  GSG_EXPECT(sent);
}

GSG_TEST(rebel_state_survives_save_and_load) {
  auto w = make_world();
  w.find_country("aaa")->army_strength = 10.0;
  start_rebellion(w);
  const auto id = gsg::purchase_company(w, "aaa", "aaa_cap", units(3)).company;
  GSG_EXPECT(id != 0);
  w.forces().find_company(id)->training_days = 0;
  w.forces().find_company(id)->region = "aaa_2";
  w.forces().set_auto_resolve_player(false);
  gsg::apply_forces_day(w);
  GSG_EXPECT(w.forces().engagements().size() == 1);
  gsg::Simulation sim{};
  sim.replace_state(sim.clock(), sim.rng(), w);
  const std::string text = gsg::serialize_simulation(sim);
  gsg::Simulation loaded{};
  gsg::deserialize_simulation(loaded, text);
  const auto* r = region(loaded.world(), "aaa_2");
  GSG_EXPECT(r->rebel_strength == region(w, "aaa_2")->rebel_strength);
  GSG_EXPECT(loaded.world().forces().engagements().size() == 1);
  GSG_EXPECT(loaded.world().forces().engagements().front().rebels);
}

// ---------------------------------------------------------------- fix log item 7

namespace {

/// One engagement: aaa's company at aaa_2 walks into bbb_2's garrison and
/// the given outcome is applied.
std::uint32_t fight_once(gsg::WorldState& w, const gsg::EngagementOutcome& o) {
  w.forces().set_resolver([o](const gsg::EngagementInput&) { return o; });
  w.forces().set_auto_resolve_player(true);
  const auto id = gsg::purchase_company(w, "aaa", "aaa_2", units(3)).company;
  w.forces().find_company(id)->training_days = 0;
  GSG_EXPECT(w.set_war("aaa", "bbb", true));
  GSG_EXPECT(gsg::order_move(w, id, "bbb_2") == gsg::ForcesError::None);
  for (int i = 0; i < 10 && w.forces().recent_reports().empty(); ++i) gsg::apply_forces_day(w);
  GSG_EXPECT(!w.forces().recent_reports().empty());
  return id;
}

} // namespace

GSG_TEST(battle_wounded_leave_the_line_and_most_come_back) {
  auto w = make_world();
  gsg::EngagementOutcome o;
  o.winner = gsg::EngagementWinner::Defender;
  o.attacker_killed = 5;
  o.attacker_wounded = 20;
  const auto id = fight_once(w, o);
  const auto* c = w.forces().find_company(id);
  GSG_EXPECT(c->wounded > 0);
  GSG_EXPECT(c->troops + c->wounded <= 90 - 5);
  const int line_after = c->troops;
  // At the front (next to the enemy) nobody comes back to the line (P2d).
  auto front = w;
  run_days(front, 20);
  GSG_EXPECT(front.forces().find_company(id)->troops == line_after);
  // In the rear, after peace, they do.
  GSG_EXPECT(w.set_war("aaa", "bbb", false));
  run_days(w, 60);
  c = w.forces().find_company(id);
  GSG_EXPECT(c->wounded == 0);
  // Most wounded returned; the dead never do.
  GSG_EXPECT(c->troops > line_after + 12);
  GSG_EXPECT(c->troops <= 90 - 5);
}

GSG_TEST(battle_experience_and_lead_squad_carry_over) {
  auto w = make_world();
  gsg::EngagementOutcome o;
  o.winner = gsg::EngagementWinner::Defender;
  o.attacker_experience_gain = 0.12;
  o.attacker_squad_known = true;
  o.attacker_squad = {{"SGT. KONE", 0, 0.4, 0.2}, {"PVT. SY", 1, 1.0, 0.08}};
  // On top of what its recruits brought (D-055).
  const double recruits = gsg::training_outlook(w, "aaa").recruit;
  const auto id = fight_once(w, o);
  const auto* c = w.forces().find_company(id);
  GSG_EXPECT(std::abs(c->experience - recruits - 0.12) < 1e-9);
  GSG_EXPECT(c->lead_squad.size() == 2);
  GSG_EXPECT(c->lead_squad[0].name == "SGT. KONE");
  const double hurt = c->lead_squad[0].health01;
  GSG_EXPECT(hurt < 0.5);
  run_days(w, 10);
  c = w.forces().find_company(id);
  GSG_EXPECT(c->lead_squad[0].health01 > hurt + 0.2);
  GSG_EXPECT(std::abs(c->lead_squad[0].experience01 - 0.2) < 1e-9);
}

GSG_TEST(battle_without_given_experience_uses_the_default) {
  auto w = make_world();
  gsg::EngagementOutcome o;
  o.winner = gsg::EngagementWinner::Defender;
  const double recruits = gsg::training_outlook(w, "aaa").recruit;
  const auto id = fight_once(w, o);
  GSG_EXPECT(std::abs(w.forces().find_company(id)->experience - recruits -
                      gsg::ForcesParams::k_default_experience_gain) < 1e-9);
  GSG_EXPECT(w.forces().find_company(id)->lead_squad.empty());
}

GSG_TEST(battle_damage_hurts_infrastructure_and_sites) {
  {
    auto w = make_world();
    w.forces().sites()["bbb_2"] = gsg::SiteLevels{2, 0, 1, 0, 0};
    gsg::EngagementOutcome o;
    o.winner = gsg::EngagementWinner::Defender;
    o.damage01 = 0.5;
    (void)fight_once(w, o);
    GSG_EXPECT(std::abs(region(w, "bbb_2")->infrastructure -
                        (0.5 - 0.5 * gsg::ForcesParams::k_battle_infrastructure_damage)) < 1e-9);
    // The best site lost a level.
    GSG_EXPECT(w.forces().sites().at("bbb_2")[0] == 1);
    GSG_EXPECT(w.forces().sites().at("bbb_2")[2] == 1);
  }
  {
    auto w = make_world();
    w.forces().sites()["bbb_2"] = gsg::SiteLevels{2, 0, 1, 0, 0};
    gsg::EngagementOutcome o;
    o.winner = gsg::EngagementWinner::Defender;
    o.damage01 = 0.1;
    (void)fight_once(w, o);
    GSG_EXPECT(region(w, "bbb_2")->infrastructure < 0.5);
    // A light battle leaves the sites standing.
    GSG_EXPECT(w.forces().sites().at("bbb_2")[0] == 2);
  }
}

// ---------------------------------------------------------------- fix log item 8

namespace {

/// Runs forces days until some AI declaration appears (or `days` pass).
/// Only `funded` gets its treasury topped up, so other AIs don't raise
/// armies and redraw the map meanwhile.
const gsg::WarDeclaration* run_until_declared(gsg::WorldState& w, int days, const char* funded) {
  for (int i = 0; i < days && w.forces().war_declarations().empty(); ++i) {
    gsg::apply_forces_day(w);
    w.find_country(funded)->treasury = 1.0e6;
  }
  return w.forces().war_declarations().empty() ? nullptr
                                                : &w.forces().war_declarations().back();
}

void give_ready_companies(gsg::WorldState& w, const char* country, const char* region, int n) {
  w.find_country(country)->treasury = 1.0e6;
  for (int i = 0; i < n; ++i) {
    const auto id = gsg::purchase_company(w, country, region, units(3)).company;
    w.forces().find_company(id)->training_days = 0;
  }
  w.find_country(country)->treasury = 0.0;
}

} // namespace

GSG_TEST(ai_declares_war_on_a_weak_hostile_neighbour_with_a_reason) {
  auto w = make_world();
  w.set_player_country("ccc");
  give_ready_companies(w, "bbb", "bbb_cap", 3);
  w.find_country("bbb")->army_strength = 10.0;
  w.find_country("aaa")->army_strength = 2.0;
  GSG_EXPECT(w.set_relation("aaa", "bbb", -0.8));
  const auto* d = run_until_declared(w, 365 * 12, "bbb");
  GSG_EXPECT(d != nullptr);
  if (d == nullptr) return;
  GSG_EXPECT(d->aggressor == "bbb" && d->target == "aaa");
  GSG_EXPECT(d->reason == gsg::WarReason::BorderHostility);
  GSG_EXPECT(d->day >= gsg::ForcesParams::k_ai_war_grace_days);
  GSG_EXPECT(w.at_war("aaa", "bbb"));
  const auto text = gsg::war_declaration_text(w, *d);
  GSG_EXPECT(text == "bbb declares war on aaa over a hostile border");
  // Two AI countries tire of it within the exhaustion period.
  run_days(w, static_cast<int>(gsg::ForcesParams::k_ai_war_exhaustion_days) + 31);
  GSG_EXPECT(!w.at_war("aaa", "bbb"));
}

GSG_TEST(ai_does_not_declare_war_without_a_reason) {
  auto w = make_world();
  w.set_player_country("ccc");
  give_ready_companies(w, "bbb", "bbb_cap", 3);
  give_ready_companies(w, "aaa", "aaa_cap", 3);
  // Hostile but evenly matched: no war.
  w.find_country("bbb")->army_strength = 3.0;
  w.find_country("aaa")->army_strength = 2.0;
  GSG_EXPECT(w.set_relation("aaa", "bbb", -0.8));
  GSG_EXPECT(run_until_declared(w, 365 * 5, "bbb") == nullptr);
  GSG_EXPECT(!w.at_war("aaa", "bbb"));
}

GSG_TEST(ai_joins_a_war_to_defend_its_ally) {
  auto w = make_world();
  // aaa (the player) is at war with bbb; ccc, bbb's ally, borders aaa.
  GSG_EXPECT(w.set_alliance("bbb", "ccc", true));
  GSG_EXPECT(w.set_war("aaa", "bbb", true));
  w.find_country("bbb")->treasury = 0.0; // bbb can't raise an army to end the war first
  give_ready_companies(w, "ccc", "ccc_cap", 3);
  const auto* d = run_until_declared(w, 365 * 3, "ccc");
  GSG_EXPECT(d != nullptr);
  if (d == nullptr) return;
  GSG_EXPECT(d->aggressor == "ccc" && d->target == "aaa");
  GSG_EXPECT(d->reason == gsg::WarReason::DefendAlly);
  GSG_EXPECT(w.at_war("ccc", "aaa"));
}

GSG_TEST(ai_war_declarations_are_deterministic) {
  auto run = [] {
    auto w = make_world();
    w.set_player_country("ccc");
    give_ready_companies(w, "bbb", "bbb_cap", 3);
    w.find_country("bbb")->army_strength = 10.0;
    GSG_EXPECT(w.set_relation("aaa", "bbb", -0.8));
    const auto* d = run_until_declared(w, 365 * 12, "bbb");
    return d ? d->day : 0;
  };
  const auto a = run();
  GSG_EXPECT(a != 0);
  GSG_EXPECT(a == run());
}

// ---------------------------------------------------------------- fix log item 18

GSG_TEST(battle_vehicle_losses_use_materials) {
  auto w = make_world();
  for (auto& r : w.regions()) r.materials = 100.0;
  gsg::EngagementOutcome o;
  o.winner = gsg::EngagementWinner::Defender;
  o.attacker_vehicles_lost = 3;
  w.forces().set_resolver([o](const gsg::EngagementInput&) { return o; });
  w.find_country("aaa")->treasury = 1.0e6;
  const auto id = gsg::purchase_company(w, "aaa", "aaa_2", units(0, 2, 2)).company;
  w.forces().find_company(id)->training_days = 0;
  GSG_EXPECT(w.set_war("aaa", "bbb", true));
  GSG_EXPECT(gsg::order_move(w, id, "bbb_2") == gsg::ForcesError::None);
  for (int i = 0; i < 10 && w.forces().recent_reports().empty(); ++i) gsg::apply_forces_day(w);
  GSG_EXPECT(!w.forces().recent_reports().empty());
  const auto& rep = w.forces().recent_reports().back();
  const double want = 3 * gsg::ForcesParams::k_materials_per_vehicle;
  GSG_EXPECT(std::abs(rep.attacker_materials_used - want) < 1e-9);
  GSG_EXPECT(rep.defender_materials_used == 0.0); // a garrison has no vehicles
  // Taken from aaa's two regions, in proportion, with the ammunition fired
  // (fix log item 19); bbb untouched.
  GSG_EXPECT(rep.attacker_ammo_used > 0.0);
  const double spent = want + rep.attacker_ammo_used;
  GSG_EXPECT(std::abs(region(w, "aaa_cap")->materials - (100.0 - spent / 2)) < 1e-9);
  GSG_EXPECT(std::abs(region(w, "aaa_2")->materials - (100.0 - spent / 2)) < 1e-9);
  GSG_EXPECT(region(w, "bbb_2")->materials == 100.0);
}

// ---------------------------------------------------------------- P2d (inertia)

namespace {

/// Whole world days (economy, inertia and forces), topping up `funded`.
void world_days(gsg::WorldState& w, int days, const char* funded = nullptr) {
  gsg::DeterministicRng rng(11);
  for (int i = 0; i < days; ++i) {
    w.advance_day(rng);
    if (funded != nullptr) w.find_country(funded)->treasury = 1.0e6;
  }
}

} // namespace

GSG_TEST(battle_damage_stands_until_rebuilt_with_materials) {
  auto w = make_world();
  (void)w.seed_starting_programs({});
  const double gdp_before = region(w, "bbb_2")->gdp;
  gsg::EngagementOutcome o;
  o.winner = gsg::EngagementWinner::Defender;
  o.damage01 = 0.2;
  (void)fight_once(w, o);
  GSG_EXPECT(std::abs(region(w, "bbb_2")->war_damage - 0.2) < 1e-12);
  GSG_EXPECT(region(w, "bbb_2")->gdp < gdp_before * (1.0 - 0.09));
  GSG_EXPECT(w.set_war("aaa", "bbb", false));
  w.forces().companies().clear();
  // Rebuilding draws the region's Materials and takes months, faster with a
  // higher Materials slider.
  auto undamaged = w;
  for (auto& r : undamaged.regions()) r.war_damage = 0.0;
  auto fast = w;
  (void)fast.set_materials_spending("bbb", 1.0);
  world_days(w, 30);
  world_days(undamaged, 30);
  world_days(fast, 30);
  GSG_EXPECT(region(fast, "bbb_2")->war_damage < region(w, "bbb_2")->war_damage);
  GSG_EXPECT(region(w, "bbb_2")->war_damage > 0.15);
  GSG_EXPECT(region(w, "bbb_2")->war_damage < 0.2);
  GSG_EXPECT(region(w, "bbb_2")->materials < region(undamaged, "bbb_2")->materials);
}

GSG_TEST(battles_and_war_wear_down_the_will_to_fight) {
  auto w = make_world();
  (void)w.seed_starting_programs({});
  gsg::EngagementOutcome o;
  o.winner = gsg::EngagementWinner::Defender;
  o.attacker_killed = 40;
  o.attacker_wounded = 30;
  o.attacker_vehicles_lost = 2;
  (void)fight_once(w, o);
  const double after_battle = w.find_country("aaa")->inertia.war_exhaustion;
  GSG_EXPECT(after_battle > 0.0);
  GSG_EXPECT(w.find_country("bbb")->inertia.war_exhaustion < after_battle);
  // Each day at war adds weariness; peace lets it fade.
  world_days(w, 100);
  const double at_war = w.find_country("aaa")->inertia.war_exhaustion;
  GSG_EXPECT(at_war > after_battle + 0.03);
  GSG_EXPECT(w.set_war("aaa", "bbb", false));
  world_days(w, 100);
  GSG_EXPECT(w.find_country("aaa")->inertia.war_exhaustion < at_war);
}

GSG_TEST(ai_war_has_a_goal_and_ends_when_a_side_is_exhausted) {
  auto w = make_world();
  (void)w.seed_starting_programs({});
  w.set_player_country("ccc");
  give_ready_companies(w, "bbb", "bbb_cap", 3);
  w.find_country("bbb")->army_strength = 10.0;
  w.find_country("aaa")->army_strength = 2.0;
  GSG_EXPECT(w.set_relation("aaa", "bbb", -0.8));
  gsg::DeterministicRng rng(5);
  for (int i = 0; i < 365 * 12 && w.forces().war_declarations().empty(); ++i) {
    w.advance_day(rng);
    w.find_country("bbb")->treasury = 1.0e6;
    w.find_country("bbb")->army_strength = 10.0;
    w.find_country("aaa")->army_strength = 2.0;
    (void)w.set_relation("aaa", "bbb", -0.8);
  }
  GSG_EXPECT(!w.forces().war_declarations().empty());
  if (w.forces().war_declarations().empty()) return;
  const auto declared = w.forces().war_declarations().back().day;
  GSG_EXPECT(w.forces().war_goals().size() == 1);
  GSG_EXPECT(w.forces().war_goals()[0].aggressor == "bbb");
  GSG_EXPECT(w.forces().war_goals()[0].regions.size() == 1);
  std::uint64_t ended = 0;
  for (int i = 0; i < 1200 && w.at_war("aaa", "bbb"); ++i) {
    w.advance_day(rng);
    w.find_country("bbb")->treasury = 1.0e6;
    ended = w.forces().day();
  }
  GSG_EXPECT(!w.at_war("aaa", "bbb"));
  // Exhaustion or the goal ended it, well before the three-year safety stop.
  GSG_EXPECT(ended < declared + gsg::ForcesParams::k_ai_war_exhaustion_days);
  GSG_EXPECT(w.forces().war_goals().empty());
}

GSG_TEST(doctrine_follows_the_armys_veterans) {
  auto w = make_world();
  (void)w.seed_starting_programs({});
  give_ready_companies(w, "aaa", "aaa_cap", 2);
  for (auto& c : w.forces().companies()) {
    if (c.owner == "aaa") c.experience = 0.8;
  }
  const double anchor = w.find_country("aaa")->inertia.doctrine;
  world_days(w, 365);
  GSG_EXPECT(w.find_country("aaa")->inertia.doctrine > anchor + 0.1);
  // A country with no veterans keeps its doctrine.
  GSG_EXPECT(std::abs(w.find_country("ccc")->inertia.doctrine - anchor) < 1e-9);
}

// ---------------------------------------------------------------- P2f crises

GSG_TEST(ai_grievance_surfaces_as_a_crisis_that_the_target_can_defuse) {
  auto w = make_world();
  w.set_player_country("ccc");
  give_ready_companies(w, "bbb", "bbb_cap", 3);
  w.find_country("bbb")->army_strength = 10.0;
  w.find_country("aaa")->army_strength = 2.0;
  GSG_EXPECT(w.set_relation("aaa", "bbb", -0.8));
  int day = 0;
  for (; day < 365 && w.forces().crises().empty(); ++day) {
    gsg::apply_forces_day(w);
    w.find_country("bbb")->treasury = 1.0e6;
  }
  GSG_EXPECT(!w.forces().crises().empty());
  if (w.forces().crises().empty()) return;
  const auto c = w.forces().crises().front();
  GSG_EXPECT(c.aggressor == "bbb" && c.target == "aaa");
  GSG_EXPECT(c.reason == gsg::WarReason::BorderHostility);
  GSG_EXPECT(c.day_ends == c.day_started + gsg::ForcesParams::k_crisis_days);
  GSG_EXPECT(gsg::crisis_text(w, c) == "bbb threatens aaa over a hostile border");
  GSG_EXPECT(w.forces().war_declarations().empty());
  // aaa mends the relation: the grievance fades and the crisis closes, no war.
  GSG_EXPECT(w.set_relation("aaa", "bbb", 0.0));
  run_days(w, static_cast<int>(gsg::ForcesParams::k_crisis_days) + 90);
  GSG_EXPECT(w.forces().crises().empty());
  GSG_EXPECT(w.forces().grievances().empty());
  GSG_EXPECT(!w.at_war("aaa", "bbb"));
}

// ---------------------------------------------------------------- peace offers

GSG_TEST(attacked_country_takes_peace_after_a_while_unless_it_is_winning) {
  auto w = make_world();
  (void)w.seed_starting_programs({});
  w.set_player_country("aaa");
  GSG_EXPECT(gsg::offer_peace(w, "aaa", "bbb") == gsg::PeaceAnswer::NotAtWar);
  GSG_EXPECT(gsg::declare_war(w, "aaa", "bbb"));
  GSG_EXPECT(!gsg::declare_war(w, "aaa", "bbb"));
  w.find_country("aaa")->army_strength = 5.0;
  w.find_country("bbb")->army_strength = 5.0;
  GSG_EXPECT(gsg::offer_peace(w, "aaa", "bbb") == gsg::PeaceAnswer::RefuseTooSoon);
  GSG_EXPECT(w.at_war("aaa", "bbb"));
  world_days(w, static_cast<int>(gsg::ForcesParams::k_peace_min_war_days));
  w.find_country("aaa")->army_strength = 5.0;
  w.find_country("bbb")->army_strength = 20.0;
  GSG_EXPECT(gsg::offer_peace(w, "aaa", "bbb") == gsg::PeaceAnswer::RefuseWinning);
  w.find_country("bbb")->army_strength = 5.0;
  GSG_EXPECT(gsg::offer_peace(w, "aaa", "bbb") == gsg::PeaceAnswer::AcceptDefender);
  GSG_EXPECT(!w.at_war("aaa", "bbb"));
  GSG_EXPECT(w.forces().war_goals().empty());
}

GSG_TEST(ai_aggressor_wants_its_goal_until_it_is_exhausted_or_has_it) {
  auto w = make_world();
  (void)w.seed_starting_programs({});
  w.set_player_country("aaa");
  GSG_EXPECT(w.set_war("aaa", "bbb", true));
  gsg::WarGoal g;
  g.aggressor = "bbb";
  g.target = "aaa";
  g.regions = {"aaa_2"};
  w.forces().war_goals().push_back(g);
  GSG_EXPECT(gsg::offer_peace(w, "aaa", "bbb") == gsg::PeaceAnswer::RefuseGoal);
  auto held = w;
  for (auto& r : held.regions()) {
    if (r.id == "aaa_2") r.country = "bbb";
  }
  GSG_EXPECT(gsg::offer_peace(held, "aaa", "bbb") == gsg::PeaceAnswer::AcceptGoalHeld);
  auto tired = w;
  tired.find_country("bbb")->inertia.war_exhaustion = gsg::ForcesParams::k_peace_exhaustion;
  GSG_EXPECT(gsg::offer_peace(tired, "aaa", "bbb") == gsg::PeaceAnswer::AcceptExhausted);
  GSG_EXPECT(!tired.at_war("aaa", "bbb"));
  auto fallen = w;
  for (auto& r : fallen.regions()) {
    if (r.id == "bbb_cap") r.country = "aaa";
  }
  GSG_EXPECT(gsg::offer_peace(fallen, "aaa", "bbb") == gsg::PeaceAnswer::AcceptCapitalLost);
}

// D-048: the world's oil, gas and minerals make a supplier it can't do without.
GSG_TEST(forces_a_big_oil_producer_becomes_an_indispensable_supplier) {
  auto w = make_world();
  (void)w.seed_starting_programs({});
  const auto tier = [&](std::size_t country) {
    return gsg::ratchet_tier(w.countries()[country], gsg::Ratchet::IndispensableSupplier);
  };
  gsg::DeterministicRng rng(7);
  w.advance_day(rng);
  GSG_EXPECT(tier(0) == 0);
  GSG_EXPECT(w.countries()[0].inertia_explain.site_share == 0.0);
  w.forces().sites()["aaa_cap"] = gsg::SiteLevels{3, 0, 0, 0, 0};
  w.advance_day(rng);
  GSG_EXPECT(w.countries()[0].inertia_explain.site_share > 0.99);
  GSG_EXPECT(tier(0) == 1);
  GSG_EXPECT(tier(1) == 0);
  // The wells are lost, and so is the standing.
  w.forces().sites().clear();
  w.advance_day(rng);
  GSG_EXPECT(tier(0) == 0);
}

GSG_TEST(forces_the_first_small_mine_on_earth_is_not_a_monopoly) {
  auto w = make_world();
  (void)w.seed_starting_programs({});
  std::string csv = "region_id,lat,lon,area_km2,terrain,neighbors,oil,gas,minerals,farmland,timber\n"
                    "aaa_cap,10.0,10.0,20000,plains,aaa_2,0,0,0.1,0,0\n"
                    "aaa_2,10.0,10.5,20000,plains,aaa_cap,0,0,0,0,0\n"
                    "bbb_2,10.0,11.0,20000,plains,bbb_cap,0,0,0.9,0,0\n"
                    "bbb_cap,10.0,11.5,20000,plains,bbb_2,0,0,0.9,0,0\n"
                    "ccc_cap,10.5,10.5,20000,plains,,0,0,0.9,0,0\n";
  w.forces().set_map(gsg::parse_region_map(csv));
  w.forces().sites()["aaa_cap"] = gsg::SiteLevels{0, 0, 1, 0, 0};
  gsg::DeterministicRng rng(7);
  w.advance_day(rng);
  // The only mine there is, but tiny next to what the world could dig.
  GSG_EXPECT(w.countries()[0].inertia_explain.site_share > 0.0);
  GSG_EXPECT(w.countries()[0].inertia_explain.site_share < gsg::InertiaParams::k_site_share_up);
  GSG_EXPECT(gsg::ratchet_tier(w.countries()[0], gsg::Ratchet::IndispensableSupplier) == 0);
}

// D-071: a country worth less than one ordinary farm can still build one, and
// it does not start with an army it cannot pay.
GSG_TEST(forces_tiny_economies_get_tiny_sites_and_armies) {
  gsg::RegionGeo islet;
  islet.area_km2 = 10.0;
  GSG_EXPECT(gsg::site_scale(islet, 20'000.0) == 0.25);
  GSG_EXPECT(gsg::site_scale(islet, 57.0) < 0.01);
  islet.area_km2 = 40'000.0;
  GSG_EXPECT(gsg::site_scale(islet, 57.0) == 2.0);

  auto w = make_world();
  gsg::seed_starting_forces(w);
  const auto normal = *std::find_if(w.forces().companies().begin(), w.forces().companies().end(),
                                    [](const auto& c) { return c.owner == "aaa"; });
  w = make_world();
  for (auto& r : w.regions()) {
    if (r.country == "aaa") r.population = 3000.0;
  }
  GSG_EXPECT(gsg::gdp_musd(w, "aaa") < 1000.0);
  gsg::seed_starting_forces(w);
  const auto tiny = *std::find_if(w.forces().companies().begin(), w.forces().companies().end(),
                                  [](const auto& c) { return c.owner == "aaa"; });
  GSG_EXPECT(normal.unit_count() == 4 && gsg::company_upkeep_musd_year(normal) > 10.0);
  GSG_EXPECT(tiny.unit_count() >= 1 && tiny.troops > 0);
  GSG_EXPECT(gsg::company_upkeep_musd_year(tiny) <
             0.7 * gsg::company_upkeep_musd_year(normal));
}

// D-071: the save gained a site kind. One written before that still loads.
GSG_TEST(forces_sites_from_before_tourism_load) {
  gsg::Simulation sim;
  sim.world() = make_world();
  sim.world().forces().sites()["aaa_cap"] = gsg::SiteLevels{1, 0, 2, 0, 3, 0};
  std::string text = gsg::serialize_simulation(sim);
  const std::string now = "1,0,2,0,3,0";
  const auto at = text.find(now);
  GSG_EXPECT(at != std::string::npos);
  text.replace(at, now.size(), "1,0,2,0,3");
  gsg::Simulation loaded;
  gsg::deserialize_simulation(loaded, text);
  GSG_EXPECT(loaded.world().forces().sites() == sim.world().forces().sites());
}
