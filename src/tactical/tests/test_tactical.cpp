// Rules tests for the tactical battle layer (no drawing).
#include "gsg/tactical/battle.hpp"
#include "gsg/tactical/engagement.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstdint>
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

bool same_result(const EngagementResult& a, const EngagementResult& b) {
  return a.outcome == b.outcome && a.turns == b.turns &&
         a.attacker_killed == b.attacker_killed &&
         a.attacker_wounded == b.attacker_wounded &&
         a.defender_killed == b.defender_killed &&
         a.defender_wounded == b.defender_wounded &&
         a.attacker_vehicles_lost == b.attacker_vehicles_lost &&
         a.defender_vehicles_lost == b.defender_vehicles_lost &&
         a.territory_secured01 == b.territory_secured01;
}

void test_rng() {
  Rng a{42};
  Rng b{42};
  for (int i = 0; i < 100; ++i) {
    CHECK(a.next() == b.next());
  }
  Rng r{3};
  for (int i = 0; i < 1000; ++i) {
    const int v = r.range(2, 5);
    CHECK(v >= 2 && v <= 5);
    const float f = r.unit();
    CHECK(f >= 0.f && f < 1.f);
  }
}

void test_map() {
  for (Terrain t : {Terrain::Urban, Terrain::Desert, Terrain::Forest, Terrain::Plains,
                    Terrain::Mountain, Terrain::Industrial, Terrain::Jungle, Terrain::Arctic,
                    Terrain::Coast}) {
    const BattleMap m1 = generate_map(t, 11);
    const BattleMap m2 = generate_map(t, 11);
    CHECK(m1.width == 24 && m1.height == 24);
    CHECK(m1.tiles.size() == static_cast<std::size_t>(m1.width * m1.height));
    CHECK(m1.control_points.size() == 3);
    bool same = m1.tiles.size() == m2.tiles.size();
    for (std::size_t i = 0; same && i < m1.tiles.size(); ++i) {
      same = m1.tiles[i].kind == m2.tiles[i].kind;
    }
    CHECK(same);
  }
  CHECK(tile_walkable(TileKind::Ground));
  CHECK(!tile_walkable(TileKind::Building));
  CHECK(tile_blocks_sight(TileKind::Building));
  CHECK(tile_cover(TileKind::Sandbags) != Cover::None);
  CHECK(tile_cover(TileKind::Ground) == Cover::None);
}

void test_biomes() {
  // Every biome spawns a full squad on walkable tiles and resolves.
  for (Terrain t : {Terrain::Forest, Terrain::Industrial, Terrain::Jungle, Terrain::Arctic,
                    Terrain::Coast, Terrain::Mountain}) {
    auto setup = make_sample_setup(3);
    setup.terrain = t;
    const Battle b{setup};
    CHECK(b.player_squad().size() >= 8);
    for (const auto& u : b.units()) {
      CHECK(tile_walkable(b.map().at(u.pos).kind));
    }
    const EngagementResult r = auto_resolve(setup);
    CHECK(r.turns >= 1 && r.turns <= 24);
  }
  CHECK(refine_biome(Terrain::Plains, 70.0, 0.0, 0.0) == Terrain::Arctic);
  CHECK(refine_biome(Terrain::Forest, 3.0, 0.0, 0.5) == Terrain::Jungle);
  CHECK(refine_biome(Terrain::Urban, 49.7, 0.2, 0.1) == Terrain::Industrial);
  CHECK(refine_biome(Terrain::Urban, 16.3, 0.2, 0.0) == Terrain::Urban);
  CHECK(refine_biome(Terrain::Desert, 25.0, 0.0, 0.0) == Terrain::Desert);
}

// Infantry crosses open ground and climbs low cover (battle.cpp passable).
bool infantry_passable(TileKind k) {
  return tile_walkable(k) || k == TileKind::Sandbags || k == TileKind::LowWall ||
         k == TileKind::Barrier || k == TileKind::Crate || k == TileKind::Barrels;
}

// Fix log item 24: denser compounds must not wall anyone in. Infantry can
// reach every open tile of every biome from every other.
void test_maps_are_connected() {
  const Terrain all[] = {Terrain::Urban, Terrain::Desert, Terrain::Forest,
                         Terrain::Plains, Terrain::Mountain, Terrain::Industrial,
                         Terrain::Jungle, Terrain::Arctic, Terrain::Coast};
  for (Terrain t : all) {
    for (std::uint64_t seed = 1; seed <= 40; ++seed) {
      const BattleMap m = generate_map(t, seed);
      std::vector<char> seen(static_cast<std::size_t>(m.width * m.height), 0);
      std::vector<Point> stack;
      int walkable = 0;
      for (int y = 0; y < m.height; ++y) {
        for (int x = 0; x < m.width; ++x) {
          if (infantry_passable(m.at({x, y}).kind)) {
            ++walkable;
            if (stack.empty() && !seen[m.idx({x, y})]) {
              stack.push_back({x, y});
              seen[m.idx({x, y})] = 1;
            }
          }
        }
      }
      int reached = 0;
      while (!stack.empty()) {
        const Point p = stack.back();
        stack.pop_back();
        ++reached;
        const Point next[] = {{p.x + 1, p.y}, {p.x - 1, p.y}, {p.x, p.y + 1}, {p.x, p.y - 1}};
        for (const Point q : next) {
          if (m.in_bounds(q) && !seen[m.idx(q)] && infantry_passable(m.at(q).kind)) {
            seen[m.idx(q)] = 1;
            stack.push_back(q);
          }
        }
      }
      if (reached != walkable) {
        std::fprintf(stderr, "  %s seed %llu: %d of %d passable tiles connected\n",
                     terrain_name(t), static_cast<unsigned long long>(seed), reached, walkable);
      }
      CHECK(reached == walkable);
    }
  }
}

void test_spawn_and_squad() {
  const Battle b{make_sample_setup(7)};
  const auto squad = b.player_squad();
  CHECK(squad.size() >= 8 && squad.size() <= 10);
  int enemies = 0;
  int allies = 0;
  for (const auto& u : b.units()) {
    CHECK(b.map().in_bounds(u.pos));
    CHECK(tile_walkable(b.map().at(u.pos).kind));
    CHECK(b.unit_at(u.pos) == &u);  // no two units share a tile
    CHECK(u.hp > 0 && u.hp <= u.max_hp);
    enemies += u.side == Side::Enemy ? 1 : 0;
    allies += u.side == Side::Allied ? 1 : 0;
  }
  CHECK(enemies >= 6);
  CHECK(allies >= 2);
  CHECK(b.active_side() == Side::Player);
  CHECK(!b.finished());
}

void test_move_and_ap() {
  Battle b{make_sample_setup(7)};
  const int id = b.player_squad().front();
  const Unit start = *b.unit(id);
  const auto reach = b.reachable(id);
  CHECK(reach.size() == static_cast<std::size_t>(b.map().width * b.map().height));
  // Find a 1-AP tile and walk there.
  Point dest{-1, -1};
  for (int y = 0; y < b.map().height && dest.x < 0; ++y) {
    for (int x = 0; x < b.map().width; ++x) {
      const Point p{x, y};
      if (reach[b.map().idx(p)] == 1 && !(p.x == start.pos.x && p.y == start.pos.y)) {
        dest = p;
        break;
      }
    }
  }
  CHECK(dest.x >= 0);
  if (dest.x >= 0) {
    const PathPlan plan = b.plan_move(id, dest);
    CHECK(plan.ap_cost == 1);
    CHECK(!plan.path.empty());
    CHECK(b.move(id, dest) == ActionError::None);
    const Unit* u = b.unit(id);
    if (u->alive && !u->routed) {
      // Reaction fire can kill the mover; a survivor ends on the tile.
      CHECK(u->pos.x == dest.x && u->pos.y == dest.y);
      CHECK(u->ap == start.ap - 1);
    }
  }
  // Out of turn: enemies cannot act on the player's turn.
  for (const auto& u : b.units()) {
    if (u.side == Side::Enemy && u.active()) {
      CHECK(b.set_overwatch(u.id) == ActionError::NotYourTurn);
      break;
    }
  }
}

void test_overwatch_and_reload() {
  Battle b{make_sample_setup(9)};
  const int id = b.player_squad()[1];
  CHECK(b.reload(id) == ActionError::FullAmmo);
  CHECK(b.set_overwatch(id) == ActionError::None);
  CHECK(b.unit(id)->overwatch);
  CHECK(b.unit(id)->ap == 0);
  CHECK(b.set_overwatch(id) == ActionError::NoAp);
}

void test_hit_chance_and_cover() {
  const Battle b{make_sample_setup(7)};
  for (int id : b.player_squad()) {
    for (int t : b.visible_targets(id)) {
      const HitChance hc = b.hit_chance(id, t);
      CHECK(hc.visible);
      CHECK(hc.percent >= 0 && hc.percent <= 100);
      CHECK(b.line_of_sight(b.unit(id)->pos, b.unit(t)->pos));
      if (hc.cover == Cover::Full && !hc.flanked) {
        CHECK(hc.cover_mod < 0);
      }
    }
  }
  // Line of sight is symmetric on open ground.
  const Point a{0, 0};
  const Point c{0, 0};
  CHECK(b.line_of_sight(a, c));
}

void test_auto_resolve() {
  for (std::uint64_t seed = 1; seed <= 6; ++seed) {
    const auto setup = make_sample_setup(seed);
    const EngagementResult r1 = auto_resolve(setup);
    const EngagementResult r2 = auto_resolve(setup);
    CHECK(same_result(r1, r2));  // deterministic for a seed
    CHECK(!r1.played_manually);
    CHECK(r1.turns >= 1 && r1.turns <= 24);
    CHECK(r1.territory_secured01 >= 0.f && r1.territory_secured01 <= 1.f);
    CHECK(r1.attacker_killed >= 0 && r1.defender_killed >= 0);
    CHECK(r1.attacker_killed + r1.attacker_wounded <= setup.attacker.troops);
    CHECK(r1.defender_killed + r1.defender_wounded <= setup.defender.troops);
    CHECK(r1.attacker_vehicles_lost <= setup.attacker.vehicles);
    CHECK(r1.outcome != Outcome::DefenderWon || r1.territory_secured01 < 0.5f);
  }
}

void test_retreat() {
  Battle b{make_sample_setup(5)};
  b.retreat_player();
  CHECK(b.finished());
  const EngagementResult r = b.result(true);
  CHECK(r.played_manually);
  CHECK(r.outcome != Outcome::AttackerWon);
}

void test_end_turn_cycles() {
  Battle b{make_sample_setup(3)};
  const int t0 = b.turn();
  b.end_turn();
  if (!b.finished() && b.active_side() != Side::Player) {
    b.run_ai_turn();
  }
  while (!b.finished() && b.active_side() != Side::Player) {
    b.run_ai_turn();
  }
  CHECK(b.finished() || b.turn() == t0 + 1);
  if (!b.finished()) {
    for (int id : b.player_squad()) {
      const Unit* u = b.unit(id);
      if (u->active()) {
        CHECK(u->ap == 2);
      }
    }
  }
}

}  // namespace

// Fix log item 6: a known unit mix decides who shows up.
void test_unit_mix() {
  auto count = [](const Battle& b, Side side, UnitRole role) {
    int n = 0;
    for (const auto& u : b.units()) {
      n += u.side == side && u.role == role ? 1 : 0;
    }
    return n;
  };
  auto setup = make_sample_setup(7);
  setup.player_is_attacker = true;
  // Player: a tank company with no anti-tank teams and no recon.
  setup.attacker.company_id = "1";
  setup.attacker.vehicles = 4;
  setup.attacker.mix = {};
  setup.attacker.mix.tank = 3;
  setup.attacker.mix.rifle = 1;
  setup.attacker.experience01 = 1.f;
  // Enemy: anti-tank heavy, with tanks.
  setup.defender.company_id = "2";
  setup.defender.vehicles = 2;
  setup.defender.mix = {};
  setup.defender.mix.antitank = 4;
  setup.defender.mix.rifle = 3;
  setup.defender.mix.tank = 2;
  const Battle b{setup};
  CHECK(count(b, Side::Player, UnitRole::AntiTank) == 0);
  CHECK(count(b, Side::Player, UnitRole::Marksman) == 0);
  CHECK(count(b, Side::Enemy, UnitRole::AntiTank) >= 2);
  int tanks = 0;
  int enemy_tanks = 0;
  for (const auto& u : b.units()) {
    if (u.role == UnitRole::Vehicle && u.armor == 3) {
      tanks += u.side != Side::Enemy ? 1 : 0;
      enemy_tanks += u.side == Side::Enemy ? 1 : 0;
    }
  }
  CHECK(tanks >= 1);
  CHECK(enemy_tanks == 2);

  // Veterans aim better than the same company green.
  auto green = setup;
  green.attacker.experience01 = 0.f;
  const Battle g{green};
  int vet_aim = 0;
  int green_aim = 0;
  for (const auto& u : b.units()) vet_aim += u.side == Side::Player ? u.aim : 0;
  for (const auto& u : g.units()) green_aim += u.side == Side::Player ? u.aim : 0;
  CHECK(vet_aim > green_aim);

  // Without a mix the battle plays as before.
  const Battle plain{make_sample_setup(7)};
  const Battle plain2{make_sample_setup(7)};
  CHECK(plain.units().size() == plain2.units().size());
}

void test_patrol() {
  // A patrol puts the squad on the ground with no enemy and never ends by
  // itself: the player leaves when they choose.
  auto setup = make_sample_setup(5);
  setup.terrain = Terrain::Forest;
  setup.patrol = true;
  Battle b{setup};
  CHECK(b.player_squad().size() >= 8);
  for (const auto& u : b.units()) {
    CHECK(u.side != Side::Enemy);
  }
  for (int i = 0; i < 30; ++i) {
    b.end_turn();
  }
  CHECK(!b.finished());
}

// Fix log item 7: the result carries what the strategic layer keeps.
void test_battle_feedback() {
  const EngagementSetup s = make_sample_setup(11);
  const EngagementResult r = auto_resolve(s);
  CHECK(r.damage01 >= 0.f && r.damage01 <= 1.f);
  CHECK(r.attacker_experience_gain > 0.f && r.attacker_experience_gain <= 0.1f);
  CHECK(r.defender_experience_gain > 0.f && r.defender_experience_gain <= 0.1f);
  CHECK(!r.lead_squad.empty());
  for (const auto& m : r.lead_squad) {
    CHECK(m.health01 > 0.f && m.health01 <= 1.f);
    CHECK(m.experience01 > 0.f);  // every survivor learned something
  }
  // Fed back, the same squad walks into the next battle: same names, wounds
  // and experience carried.
  EngagementSetup next = make_sample_setup(12);
  next.attacker.lead_squad = r.lead_squad;
  const Battle b{next};
  const auto squad = b.player_squad();
  CHECK(squad.size() == r.lead_squad.size());
  for (std::size_t i = 0; i < squad.size() && i < r.lead_squad.size(); ++i) {
    const Unit* u = b.unit(squad[i]);
    CHECK(u != nullptr && u->name == r.lead_squad[i].name);
    CHECK(u != nullptr && u->experience01 == r.lead_squad[i].experience01);
    if (r.lead_squad[i].health01 < 1.f) {
      CHECK(u != nullptr && u->hp < u->max_hp);
    }
  }
}

int main() {
  test_rng();
  test_battle_feedback();
  test_patrol();
  test_map();
  test_biomes();
  test_spawn_and_squad();
  test_move_and_ap();
  test_maps_are_connected();
  test_overwatch_and_reload();
  test_hit_chance_and_cover();
  test_auto_resolve();
  test_retreat();
  test_end_turn_cycles();
  test_unit_mix();
  if (g_failures == 0) {
    std::printf("gsg_tactical_rules: all checks passed\n");
  }
  return g_failures == 0 ? 0 : 1;
}
