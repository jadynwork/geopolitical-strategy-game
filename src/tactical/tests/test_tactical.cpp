// Rules tests for the tactical battle layer (no drawing).
#include "gsg/tactical/battle.hpp"
#include "gsg/tactical/engagement.hpp"

#include <algorithm>
#include <cmath>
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
  // Every biome spawns a full squad with room to stand, and resolves.
  for (Terrain t : {Terrain::Forest, Terrain::Industrial, Terrain::Jungle, Terrain::Arctic,
                    Terrain::Coast, Terrain::Mountain}) {
    auto setup = make_sample_setup(3);
    setup.terrain = t;
    const Battle b{setup};
    CHECK(b.player_squad().size() >= 8);
    for (const auto& u : b.units()) {
      CHECK(b.can_stand(u.id, u.pos));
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

// Fix log item 24: denser compounds must not wall anyone in. Infantry can
// walk or climb from any open ground to any other, in every biome.
void test_maps_are_connected() {
  const Terrain all[] = {Terrain::Urban, Terrain::Desert, Terrain::Forest,
                         Terrain::Plains, Terrain::Mountain, Terrain::Industrial,
                         Terrain::Jungle, Terrain::Arctic, Terrain::Coast};
  for (Terrain t : all) {
    for (std::uint64_t seed = 1; seed <= 40; ++seed) {
      const BattleMap m = generate_map(t, seed);
      Ground g;
      g.build(m);
      const auto& clear = g.hard_clearance_cells();
      const float need = k_infantry_radius - 0.06f;
      std::vector<char> seen(clear.size(), 0);
      std::vector<int> stack;
      int open = 0;
      // Start from the roomiest spot on the map.
      std::size_t from = 0;
      for (std::size_t i = 0; i < clear.size(); ++i) {
        open += clear[i] >= need ? 1 : 0;
        from = clear[i] > clear[from] ? i : from;
      }
      stack.push_back(static_cast<int>(from));
      seen[from] = 1;
      int reached = 0;
      while (!stack.empty()) {
        const int c = stack.back();
        stack.pop_back();
        ++reached;
        const int x = c % g.cells_w();
        const int y = c / g.cells_w();
        const Point next[] = {{x + 1, y}, {x - 1, y}, {x, y + 1}, {x, y - 1}};
        for (const Point q : next) {
          if (q.x < 0 || q.y < 0 || q.x >= g.cells_w() || q.y >= g.cells_h()) {
            continue;
          }
          const auto i = static_cast<std::size_t>(q.y * g.cells_w() + q.x);
          if (!seen[i] && clear[i] >= need) {
            seen[i] = 1;
            stack.push_back(static_cast<int>(i));
          }
        }
      }
      // A nook of a few cells between trunks is not somewhere to be stuck:
      // nobody can start there.
      if (reached * 100 < open * 98) {
        std::fprintf(stderr, "  %s seed %llu: %d of %d open cells connected\n",
                     terrain_name(t), static_cast<unsigned long long>(seed), reached, open);
      }
      CHECK(reached * 100 >= open * 98);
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
    CHECK(b.map().in_bounds(tile_of(u.pos)));
    CHECK(b.can_stand(u.id, u.pos));  // clear of walls and of each other
    CHECK(b.unit_at(u.pos) == &u);
    CHECK(u.hp > 0 && u.hp <= u.max_hp);
    enemies += u.side == Side::Enemy ? 1 : 0;
    allies += u.side == Side::Allied ? 1 : 0;
  }
  CHECK(enemies >= 6);
  CHECK(allies >= 2);
  CHECK(b.active_side() == Side::Player);
  CHECK(!b.finished());
}

// A patrol on open farmland: nobody shoots, so moves run to the end.
Battle quiet_battle(std::uint64_t seed, Terrain terrain = Terrain::Desert) {
  auto setup = make_sample_setup(seed);
  setup.terrain = terrain;
  setup.patrol = true;
  return Battle{setup};
}

void test_move_and_ap() {
  Battle b = quiet_battle(7);
  const int id = b.player_squad().front();
  const Unit start = *b.unit(id);
  const MoveField f = b.move_field(id);
  CHECK(f.cost.size() == b.ground().clearance_cells().size());
  // Any spot will do, not just tile centres.
  Pos dest{-1.f, -1.f};
  for (int k = 0; k < 64 && dest.x < 0.f; ++k) {
    const float a = static_cast<float>(k) * 0.37f;
    const Pos p{start.pos.x + std::cos(a) * 3.3f, start.pos.y + std::sin(a) * 3.3f};
    const PathPlan plan = b.plan_move(f, p);
    if (plan.ok() && plan.length < 4.f) {
      dest = p;
    }
  }
  CHECK(dest.x >= 0.f);
  const PathPlan plan = b.plan_move(id, dest);
  CHECK(plan.ap_cost == 1);
  CHECK(plan.path.front() == start.pos && plan.path.back() == dest);
  CHECK(plan.length >= dist(start.pos, dest) - 1e-3f);
  CHECK(b.move(id, dest) == ActionError::None);
  CHECK(b.unit(id)->pos == dest);
  CHECK(b.unit(id)->ap == start.ap - 1);
  // The rest of that action's distance is still there to use, for free.
  const float left = b.unit(id)->stride;
  CHECK(std::fabs(left - (start.mobility - plan.length)) < 1e-3f);
  const PathPlan back = b.plan_move(id, dest + (start.pos - dest) * 0.3f);
  if (back.ok() && back.length < left) {
    CHECK(back.ap_cost == 0);
    CHECK(b.move(id, back.path.back()) == ActionError::None);
    CHECK(b.unit(id)->ap == start.ap - 1);
  }
  // It does not carry over to an action that ends the turn, or to next turn.
  CHECK(b.set_overwatch(id) == ActionError::None);
  CHECK(b.unit(id)->stride == 0.f);
  CHECK(b.move(id, start.pos) == ActionError::NoAp);

  // Out of turn: enemies cannot act on the player's turn.
  Battle c{make_sample_setup(7)};
  for (const auto& u : c.units()) {
    if (u.side == Side::Enemy && u.active()) {
      CHECK(c.set_overwatch(u.id) == ActionError::NotYourTurn);
      break;
    }
  }
}

// No grid: on clear ground a unit reaches the same distance in every
// direction, and walks straight there.
void test_movement_has_no_grid() {
  int checked = 0;
  for (std::uint64_t seed = 1; seed <= 12; ++seed) {
    const Battle b = quiet_battle(seed);
    for (int id : b.player_squad()) {
      const Unit& u = *b.unit(id);
      const MoveField f = b.move_field(id);
      for (int k = 0; k < 48; ++k) {
        const float a = 6.2831853f * static_cast<float>(k) / 48.f;
        const Pos dir{std::cos(a), std::sin(a)};
        // Only directions with nothing in the way.
        bool clear = true;
        for (float t = 0.2f; t < u.mobility + 1.f && clear; t += 0.2f) {
          clear = b.can_stand(id, u.pos + dir * t);
        }
        if (!clear) {
          continue;
        }
        ++checked;
        const PathPlan in = b.plan_move(f, u.pos + dir * (u.mobility - 0.02f));
        const PathPlan out = b.plan_move(f, u.pos + dir * (u.mobility + 0.05f));
        CHECK(in.ok() && in.ap_cost == 1);
        CHECK(in.path.size() == 2);  // straight there
        CHECK(out.ok() && out.ap_cost == 2);
      }
    }
  }
  CHECK(checked > 200);
}

// Every planned path keeps out of walls, is as long as it says, and costs
// more when it climbs.
void test_paths_are_walkable() {
  int long_way = 0;
  for (Terrain t : {Terrain::Urban, Terrain::Forest, Terrain::Industrial, Terrain::Coast}) {
    for (std::uint64_t seed = 1; seed <= 5; ++seed) {
      const Battle b = quiet_battle(seed, t);
      Rng r{seed * 31 + 7};
      for (int id : b.player_squad()) {
        const Unit& u = *b.unit(id);
        const MoveField f = b.move_field(id);
        for (int k = 0; k < 40; ++k) {
          const Pos dest{u.pos.x + (r.unit() - 0.5f) * 20.f, u.pos.y + (r.unit() - 0.5f) * 20.f};
          const PathPlan plan = b.plan_move(f, dest);
          if (!plan.ok()) {
            continue;
          }
          float len = 0.f;
          float tightest = 9.f;
          for (std::size_t i = 0; i + 1 < plan.path.size(); ++i) {
            const Pos a = plan.path[i];
            const Pos c = plan.path[i + 1];
            len += dist(a, c);
            for (float q = 0.f; q <= 1.f; q += 0.05f) {
              const Pos p = a + (c - a) * q;
              for (const Obstacle& o : b.ground().obstacles()) {
                if (u.is_vehicle() || !o.low) {
                  tightest = std::min(tightest, dist(p, o.nearest(p)));
                }
              }
            }
          }
          CHECK(plan.length >= len - 0.02f);
          CHECK(plan.length <= f.range() + 0.01f);
          // Never through a wall. Bodies may brush a corner, not enter it.
          CHECK(tightest > (u.is_vehicle() ? 0.5f : 0.18f));
          long_way += len > dist(u.pos, dest) + 0.5f ? 1 : 0;
        }
      }
    }
  }
  CHECK(long_way > 20);  // some of them had to walk round something
}

void test_cover_and_sight() {
  // One low wall and one high wall, each three tiles long, on empty ground.
  BattleMap m;
  m.width = 24;
  m.height = 24;
  m.terrain = Terrain::Desert;
  m.tiles.assign(24 * 24, Tile{});
  for (int x = 5; x <= 7; ++x) {
    m.at({x, 10}).kind = TileKind::LowWall;
    m.at({x + 8, 10}).kind = TileKind::Wall;
  }
  Ground g;
  g.build(m);
  const Pos low = g.snap_to_cover({6.3f, 11.0f}, k_infantry_radius);
  CHECK(std::fabs(low.x - 6.3f) < 1e-4f && low.y < 11.05f);  // right up to the wall
  CHECK(g.clearance(low) >= k_infantry_radius);
  CHECK(g.best_cover_at(low) == Cover::Half);
  CHECK(g.cover_against(low, {6.3f, 3.f}) == Cover::Half);   // from the front
  CHECK(g.cover_against(low, {9.5f, 5.f}) == Cover::Half);   // at an angle
  CHECK(g.cover_against(low, {6.3f, 18.f}) == Cover::None);  // from behind
  CHECK(g.cover_against(low, {14.f, 10.8f}) == Cover::None); // along the wall
  CHECK(g.line_of_sight(low, {6.3f, 3.f}));                  // over the top
  const Pos high = g.snap_to_cover({14.5f, 11.0f}, k_infantry_radius);
  CHECK(!g.line_of_sight(high, {14.5f, 3.f}));               // not through it
  const Pos corner = g.snap_to_cover({15.6f, 11.0f}, k_infantry_radius);
  CHECK(g.line_of_sight(corner, {16.6f, 3.f}));               // past the end
  CHECK(g.cover_against(corner, {15.6f, 3.f}) == Cover::Full);
  // Out in the open there is nothing to snap to.
  const Pos open{3.21f, 3.87f};
  CHECK(g.snap_to_cover(open, k_infantry_radius) == open);
  CHECK(g.best_cover_at(open) == Cover::None);
  // Sight is mutual, everywhere.
  Ground town;
  town.build(generate_map(Terrain::Urban, 4));
  Rng r{5};
  for (int i = 0; i < 4000; ++i) {
    const Pos a{r.unit() * 24.f, r.unit() * 24.f};
    const Pos c{r.unit() * 24.f, r.unit() * 24.f};
    CHECK(town.line_of_sight(a, c) == town.line_of_sight(c, a));
  }
}

// Whole battles never leave anyone standing in a wall or in someone else.
void test_nobody_overlaps() {
  for (Terrain t : {Terrain::Urban, Terrain::Forest, Terrain::Industrial}) {
    auto setup = make_sample_setup(21);
    setup.terrain = t;
    Battle b{setup};
    for (int turn = 0; turn < 12 && !b.finished(); ++turn) {
      b.run_ai_turn();
      for (const auto& u : b.units()) {
        if (u.active()) {
          CHECK(b.can_stand(u.id, u.pos));
        }
      }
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
  const Pos a{0.5f, 0.5f};
  CHECK(b.line_of_sight(a, a));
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
  // Fed back, the survivors walk into the next battle: same names, wounds
  // and experience carried. The company fills the places of the dead.
  EngagementSetup next = make_sample_setup(12);
  const std::size_t full = Battle{next}.player_squad().size();
  for (const std::size_t left : {r.lead_squad.size(), std::size_t{3}, std::size_t{1}}) {
    next.attacker.lead_squad = r.lead_squad;
    next.attacker.lead_squad.resize(std::min(left, r.lead_squad.size()));
    const Battle b{next};
    const auto squad = b.player_squad();
    CHECK(squad.size() == full);
    std::vector<std::string> names;
    for (const int id : squad) {
      names.push_back(b.unit(id)->name);
    }
    for (const auto& m : next.attacker.lead_squad) {
      const auto it = std::find(names.begin(), names.end(), m.name);
      CHECK(it != names.end());
      if (it == names.end()) {
        continue;
      }
      const Unit* u = b.unit(squad[static_cast<std::size_t>(it - names.begin())]);
      CHECK(u->role == m.role && u->experience01 == m.experience01);
      if (m.health01 < 1.f) {
        CHECK(u->hp < u->max_hp);
      }
    }
    std::sort(names.begin(), names.end());
    CHECK(std::adjacent_find(names.begin(), names.end()) == names.end());
  }
  // A company worn down to a platoon cannot fill it.
  next.attacker.lead_squad.clear();
  next.attacker.troops = 30;
  next.attacker.vehicles = 0;
  CHECK(Battle{next}.player_squad().size() == 4);
}

/// D-056: against dug-in rebels a veteran company has a clear edge over a
/// fresh one, and a fresh one can lose.
void test_experience_decides_hard_fights() {
  auto wins = [](float experience) {
    int won = 0;
    for (int i = 0; i < 40; ++i) {
      EngagementSetup s;
      s.terrain = i % 2 == 0 ? Terrain::Urban : Terrain::Industrial;
      s.seed = 100 + static_cast<std::uint64_t>(i) * 7919;
      s.attacker.company_id = "1";
      s.attacker.troops = 100;
      s.attacker.vehicles = 4;
      s.attacker.quality01 = 0.4f;
      s.attacker.morale01 = 0.7f;
      s.attacker.experience01 = experience;
      s.attacker.mix.rifle = 3;
      s.attacker.mix.mechanized = 1;
      s.defender.troops = 156;
      s.defender.vehicles = 2;
      s.defender.quality01 = 0.9f;
      s.defender.morale01 = 0.75f;
      s.player_is_attacker = true;
      won += auto_resolve(s).outcome == Outcome::AttackerWon ? 1 : 0;
    }
    return won;
  };
  const int fresh = wins(0.25f);
  const int veteran = wins(0.6f);
  CHECK(fresh >= 8 && fresh <= 32);
  CHECK(veteran >= fresh + 4);
}

int main() {
  test_rng();
  test_battle_feedback();
  test_patrol();
  test_map();
  test_biomes();
  test_spawn_and_squad();
  test_move_and_ap();
  test_movement_has_no_grid();
  test_paths_are_walkable();
  test_cover_and_sight();
  test_nobody_overlaps();
  test_maps_are_connected();
  test_overwatch_and_reload();
  test_hit_chance_and_cover();
  test_auto_resolve();
  test_experience_decides_hard_fights();
  test_retreat();
  test_end_turn_cycles();
  test_unit_mix();
  if (g_failures == 0) {
    std::printf("gsg_tactical_rules: all checks passed\n");
  }
  return g_failures == 0 ? 0 : 1;
}
