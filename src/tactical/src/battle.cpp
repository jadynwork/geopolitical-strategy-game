#include "gsg/tactical/battle.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <limits>
#include <queue>

namespace gsg::tactical {

bool arid_terrain(Terrain t) noexcept {
  return t == Terrain::Urban || t == Terrain::Desert || t == Terrain::Coast;
}

const char* action_error_text(ActionError error) noexcept {
  switch (error) {
    case ActionError::None: return "";
    case ActionError::NotYourTurn: return "Not this unit's turn";
    case ActionError::NoAp: return "No action points left";
    case ActionError::NoAmmo: return "Out of ammo - reload";
    case ActionError::OutOfRange: return "Out of range";
    case ActionError::NoLineOfSight: return "No line of sight";
    case ActionError::InvalidTarget: return "Invalid target";
    case ActionError::Unreachable: return "Can't reach that tile";
    case ActionError::NoGrenades: return "No grenades left";
    case ActionError::NoMedkits: return "No medkits left";
    case ActionError::FullAmmo: return "Magazine is full";
    case ActionError::BattleOver: return "The battle is over";
  }
  return "";
}

Weapon weapon_for(UnitRole role, bool militia) noexcept {
  Weapon w;
  switch (role) {
    case UnitRole::Lead:
      w = {"ASSAULT RIFLE", 3, 5, 9, 4, 5, 0};
      break;
    case UnitRole::Rifleman:
      w = {"ASSAULT RIFLE", 3, 5, 9, 4, 0, 0};
      break;
    case UnitRole::Heavy:
      w = {"PKM MACHINE GUN", 4, 6, 8, 3, -5, 0};
      break;
    case UnitRole::Medic:
      w = {"CARBINE", 2, 4, 7, 4, 0, 0};
      break;
    case UnitRole::Marksman:
      w = {"DMR", 4, 7, 14, 3, 10, 0};
      break;
    case UnitRole::Assault:
      w = {"SHORT RIFLE", 3, 6, 5, 4, 5, 0};
      break;
    case UnitRole::AntiTank:
      w = {"RPG LAUNCHER", 5, 7, 8, 1, -5, 6};
      break;
    case UnitRole::Vehicle:
      w = {"HEAVY MG", 5, 7, 11, 6, 0, 2};
      break;
  }
  if (militia) {
    w.aim_bonus -= 5;
  }
  return w;
}

namespace {

int sgn(int v) { return (v > 0) - (v < 0); }

float tile_dist(Point a, Point b) {
  const float dx = static_cast<float>(a.x - b.x);
  const float dy = static_cast<float>(a.y - b.y);
  return std::sqrt(dx * dx + dy * dy);
}

const char* k_surnames[] = {
    "DIAKITE", "COULIBALY", "TRAORE",  "CISSE",   "KEITA",   "SOW",
    "DEMBELE", "TOURE",     "SANGARE", "KONATE",  "BALLO",   "DIARRA",
    "MAIGA",   "KANTE",     "SIDIBE",  "BAGAYOKO", "OUATTARA", "FOFANA",
    "SACKO",   "GUINDO",    "DOUMBIA", "TANGARA", "SYLLA",   "CAMARA"};

const char* rank_for(UnitRole role, int slot) {
  if (role == UnitRole::Lead) {
    return "SGT.";
  }
  if (slot == 2) {
    return "CPL.";
  }
  return "PVT.";
}

}  // namespace

Battle::Battle(const EngagementSetup& setup)
    : setup_(setup), rng_(setup.seed * 0x2545F4914F6CDD1DULL + 17) {
  map_ = generate_map(setup_.terrain, setup_.seed);
  for (int y = 0; y < map_.height; ++y) {
    for (int x = 0; x < map_.width; ++x) {
      const TileKind k = map_.at(Point{x, y}).kind;
      if (tile_destructible(k)) {
        ++start_destructible_;
      } else if (k == TileKind::Rubble) {
        ++start_rubble_;
      }
    }
  }
  spawn_forces();
  for (const auto& u : units_) {
    if (friendly(u.side)) {
      ++start_friendly_;
    } else {
      ++start_enemy_;
    }
  }
  start_side_turn();
  // The defending side is dug in: it starts the battle on overwatch.
  for (auto& u : units_) {
    const bool defending = friendly(u.side) != setup_.player_is_attacker;
    if (defending && u.active()) {
      u.overwatch = true;
    }
  }
}

const Unit* Battle::unit(int id) const noexcept {
  if (id < 0 || id >= static_cast<int>(units_.size())) {
    return nullptr;
  }
  return &units_[static_cast<std::size_t>(id)];
}

Unit* Battle::mut_unit(int id) noexcept {
  if (id < 0 || id >= static_cast<int>(units_.size())) {
    return nullptr;
  }
  return &units_[static_cast<std::size_t>(id)];
}

const Unit* Battle::unit_at(Point p) const noexcept {
  for (const auto& u : units_) {
    if (u.alive && !u.routed && u.pos == p) {
      return &u;
    }
  }
  return nullptr;
}

std::vector<int> Battle::player_squad() const {
  std::vector<int> ids;
  for (const auto& u : units_) {
    if (u.side == Side::Player) {
      ids.push_back(u.id);
    }
  }
  return ids;
}

void Battle::add_unit(Unit u) {
  u.id = static_cast<int>(units_.size());
  u.weapon = weapon_for(u.role, u.militia);
  u.ammo = u.weapon.magazine;
  units_.push_back(std::move(u));
}


namespace {

// Roles for the rest of a company's infantry (fix log item 6). Unknown mix:
// the old generic pattern, so battles without unit data play as before.
// Known mix: one rocket team per anti-tank team and one marksman per recon
// section (each capped at a quarter of the line), an MG team per three
// rifle or mechanized platoons (at least one), one assault man in a line
// of six or more, riflemen for the rest.
std::vector<UnitRole> mix_roles(const ForceDesc& f, int count, bool enemy) {
  std::vector<UnitRole> roles(static_cast<std::size_t>(std::max(0, count)), UnitRole::Rifleman);
  if (!f.mix.known()) {
    for (int i = 0; i < count; ++i) {
      UnitRole role = UnitRole::Rifleman;
      if (enemy) {
        if (i == 1 || i == 6) {
          role = UnitRole::Heavy;
        } else if (i == 3) {
          role = UnitRole::Marksman;
        } else if (i == 5) {
          role = UnitRole::AntiTank;
        } else if (i == 8) {
          role = UnitRole::Assault;
        }
      } else if (i == 1) {
        role = UnitRole::Heavy;
      }
      roles[static_cast<std::size_t>(i)] = role;
    }
    return roles;
  }
  const int cap = std::max(1, count / 4);
  const int at = std::min(cap, f.mix.antitank);
  const int marksmen = std::min(cap, f.mix.recon);
  const int heavy = std::min(cap, std::max(1, (f.mix.rifle + f.mix.mechanized) / 3));
  const int assault = count >= 6 ? 1 : 0;
  std::size_t k = 0;
  auto put = [&](UnitRole role, int n) {
    for (int i = 0; i < n && k < roles.size(); ++i) {
      roles[k++] = role;
    }
  };
  // Interleave with riflemen so specialists are spread through the line.
  put(UnitRole::Rifleman, 1);
  put(UnitRole::Heavy, heavy);
  put(UnitRole::AntiTank, at);
  put(UnitRole::Marksman, marksmen);
  put(UnitRole::Assault, assault);
  return roles;
}

} // namespace
void Battle::spawn_forces() {
  const ForceDesc& mine = setup_.player_is_attacker ? setup_.attacker
                                                    : setup_.defender;
  const ForceDesc& theirs = setup_.player_is_attacker ? setup_.defender
                                                      : setup_.attacker;
  Rng pick{setup_.seed ^ 0xA11CE5ULL};

  // Free tiles in a zone, preferring tiles next to cover.
  std::vector<std::uint8_t> taken(map_.tiles.size(), 0);
  const float mid_x = static_cast<float>(map_.width) * 0.5f;
  const float mid_y = static_cast<float>(map_.height) * 0.5f;
  auto place = [&](auto in_zone, bool prefer_cover, float pull_to_middle = 0.f) -> Point {
    Point best{-1, -1};
    int best_score = std::numeric_limits<int>::min();
    for (int tries = 0; tries < 400; ++tries) {
      const Point p{pick.range(0, map_.width - 1),
                    pick.range(0, map_.height - 1)};
      if (!in_zone(p) || !tile_walkable(map_.at(p).kind) ||
          taken[map_.idx(p)] != 0) {
        continue;
      }
      int score = pick.range(0, 6);
      if (prefer_cover) {
        score += 10 * static_cast<int>(best_cover_at(p));
      }
      // Spread out: grenades punish clusters.
      for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
          const Point q{p.x + dx, p.y + dy};
          if (map_.in_bounds(q) && taken[map_.idx(q)] != 0) {
            score -= 7;
          }
        }
      }
      if (pull_to_middle > 0.f) {
        const float dx = static_cast<float>(p.x) - mid_x;
        const float dy = static_cast<float>(p.y) - mid_y;
        score -= static_cast<int>(pull_to_middle * std::sqrt(dx * dx + dy * dy));
      }
      if (score > best_score) {
        best_score = score;
        best = p;
      }
    }
    if (best.x < 0) {
      // Fallback: first free walkable tile anywhere.
      for (std::size_t i = 0; i < map_.tiles.size(); ++i) {
        if (tile_walkable(map_.tiles[i].kind) && taken[i] == 0) {
          best = {static_cast<int>(i) % map_.width,
                  static_cast<int>(i) / map_.width};
          break;
        }
      }
    }
    taken[map_.idx(best)] = 1;
    return best;
  };

  const int w = map_.width;
  const int h = map_.height;
  auto player_zone = [&](Point p) {
    return p.x >= 4 && p.x < 13 && p.y > h - 12 && p.y < h - 3;
  };
  auto allied_zone = [&](Point p) {
    return p.x < 6 && p.y > h / 2 - 6 && p.y < h - 5;
  };
  auto enemy_zone = [&](Point p) {
    return p.x + (h - 1 - p.y) > w + 1 && p.y < h - 8 && p.x > 8;
  };

  // --- player lead squad --------------------------------------------------
  static constexpr UnitRole k_default_roles[] = {
      UnitRole::Lead,     UnitRole::Heavy,    UnitRole::Medic,
      UnitRole::Marksman, UnitRole::Assault,  UnitRole::Rifleman,
      UnitRole::Rifleman, UnitRole::AntiTank, UnitRole::Vehicle};
  std::vector<SquadMember> squad = mine.lead_squad;
  // A company whose units are known brings what it has (fix log item 6):
  // no rocket team without anti-tank teams, no marksman without recon, and
  // its vehicle is a tank when it has tanks but no IFVs.
  const bool mine_mix = mine.mix.known();
  const bool lead_tank = mine_mix && mine.mix.tank > 0 && mine.mix.mechanized == 0;
  if (squad.empty()) {
    const int base = pick.range(0, 23);
    int slot = 0;
    for (UnitRole role : k_default_roles) {
      ++slot;
      if (role == UnitRole::Vehicle && mine.vehicles <= 0) {
        continue;
      }
      if (mine_mix && role == UnitRole::AntiTank && mine.mix.antitank <= 0) {
        role = UnitRole::Rifleman;
      }
      if (mine_mix && role == UnitRole::Marksman && mine.mix.recon <= 0) {
        role = UnitRole::Rifleman;
      }
      SquadMember m;
      m.role = role;
      m.experience01 = std::clamp(mine.experience01, 0.f, 1.f);
      if (role == UnitRole::Vehicle) {
        m.name = mine.company_id.empty() ? "TECHNICAL"
                 : lead_tank ? "T-72 TANK"
                 : arid_terrain(setup_.terrain) ? "BTR-60 APC" : "BMP-2 IFV";
      } else {
        m.name = std::string(rank_for(role, slot)) + " " +
                 k_surnames[(base + slot * 7) % 24];
      }
      squad.push_back(m);
    }
  }
  if (squad.size() > 10) {
    squad.resize(10);
  }
  const float q_mine = std::clamp(mine.quality01, 0.f, 1.f);
  const float q_theirs = std::clamp(theirs.quality01, 0.f, 1.f);
  const bool mine_militia = mine.company_id.empty();
  const bool theirs_militia = theirs.company_id.empty();

  auto make_unit = [&](UnitRole role, Side side, float quality, bool militia,
                       float exp01, float health01, bool tank = false) {
    Unit u;
    u.side = side;
    u.role = role;
    u.militia = militia;
    u.aim = static_cast<int>(std::lround(
        (militia ? 44.f : 50.f) + quality * 15.f + exp01 * 10.f));
    if (role == UnitRole::Vehicle && tank && !militia) {
      // Main battle tank: tougher and slower than an IFV.
      u.max_hp = 22;
      u.armor = 3;
      u.mobility = 6;
      u.grenades = 0;
    } else if (role == UnitRole::Vehicle) {
      u.max_hp = militia ? 10 : 16;
      u.armor = militia ? 1 : 2;
      u.mobility = 8;
      u.grenades = 0;
    } else {
      u.max_hp = static_cast<int>(
          std::lround((militia ? 7.f : 8.f) + quality * 4.f));
      u.mobility = role == UnitRole::Assault ? 7 : role == UnitRole::Heavy ? 5 : 6;
      u.grenades = role == UnitRole::Assault ? 2 : 1;
      u.medkits = role == UnitRole::Medic ? 3 : role == UnitRole::Lead ? 1 : 0;
    }
    u.hp = std::max(1, static_cast<int>(std::lround(
                           static_cast<float>(u.max_hp) *
                           std::clamp(health01, 0.1f, 1.f))));
    return u;
  };

  int slot = 0;
  for (const auto& m : squad) {
    ++slot;
    const bool tank_member = m.role == UnitRole::Vehicle && lead_tank;
    Unit u = make_unit(m.role, Side::Player, q_mine, mine_militia,
                       m.experience01, m.health01, tank_member);
    u.name = m.name;
    u.experience01 = std::clamp(m.experience01, 0.f, 1.f);
    u.number = slot;
    u.pos = place(player_zone, true);
    add_unit(std::move(u));
  }

  // --- allied AI units from the rest of the company ------------------------
  const int allied_inf = std::clamp(mine.troops / 24, 2, 6);
  const float exp_mine = std::clamp(mine.experience01, 0.f, 1.f);
  const float exp_theirs = std::clamp(theirs.experience01, 0.f, 1.f);
  const auto allied_roles = mix_roles(mine, allied_inf, false);
  for (int i = 0; i < allied_inf; ++i) {
    const UnitRole role = allied_roles[static_cast<std::size_t>(i)];
    Unit u = make_unit(role, Side::Allied, q_mine, mine_militia, exp_mine, 1.f);
    u.group = i < allied_inf / 2 ? "ALLIED SQUAD 2" : "ALLIED PLATOON B";
    u.name = "PVT. " + std::string(k_surnames[(i * 5 + 11) % 24]);
    u.pos = place(allied_zone, true);
    add_unit(std::move(u));
  }
  if (mine.vehicles >= 2) {
    // A known tank platoon sends a tank; otherwise the IFV or technical.
    const bool tank = mine_mix && !mine_militia && mine.mix.tank > 0;
    Unit u = make_unit(UnitRole::Vehicle, Side::Allied, q_mine, !tank, exp_mine, 1.f, tank);
    u.militia = mine_militia;
    const bool ifv = !mine_militia && !arid_terrain(setup_.terrain);
    u.group = tank ? "ALLIED TANK" : ifv ? "ALLIED BMP-2" : "ALLIED TECHNICAL";
    u.name = tank ? "TANK" : ifv ? "IFV" : "TECHNICAL";
    u.pos = place(allied_zone, false);
    add_unit(std::move(u));
  }

  // --- enemy force --------------------------------------------------------
  const int enemy_inf = setup_.patrol ? 0 : std::clamp(theirs.troops / 12, 6, 13);
  const auto enemy_roles = mix_roles(theirs, enemy_inf, true);
  for (int i = 0; i < enemy_inf; ++i) {
    const UnitRole role = enemy_roles[static_cast<std::size_t>(i)];
    Unit u = make_unit(role, Side::Enemy, q_theirs, theirs_militia, exp_theirs, 1.f);
    if (theirs_militia) {
      u.group = role == UnitRole::Heavy ? "HOSTILE MG POSITION" : "REBEL MILITIA";
    } else {
      u.group = role == UnitRole::Heavy ? "ENEMY MG TEAM" : "ENEMY INFANTRY";
    }
    u.name = theirs_militia ? "MILITIA" : "HOSTILE";
    u.pos = place(enemy_zone, true, 2.f);
    add_unit(std::move(u));
  }
  const int enemy_veh = setup_.patrol ? 0 : std::min(theirs.vehicles, 2);
  // Tanks first when the enemy company has tank platoons.
  const int enemy_tanks =
      theirs.mix.known() && !theirs_militia ? std::min(enemy_veh, theirs.mix.tank) : 0;
  for (int i = 0; i < enemy_veh; ++i) {
    const bool tank = i < enemy_tanks;
    Unit u = make_unit(UnitRole::Vehicle, Side::Enemy, q_theirs, theirs_militia,
                       exp_theirs, 1.f, tank);
    u.group = theirs_militia ? "INSURGENT TECHNICAL" : tank ? "ENEMY TANK" : "ENEMY APC";
    u.name = theirs_militia ? "TECHNICAL" : tank ? "TANK" : "APC";
    u.pos = place(enemy_zone, false, 2.f);
    add_unit(std::move(u));
  }
}

// --- line of sight and cover -------------------------------------------------

bool Battle::line_of_sight(Point from, Point to) const {
  if (from == to) {
    return true;
  }
  const float x0 = static_cast<float>(from.x) + 0.5f;
  const float y0 = static_cast<float>(from.y) + 0.5f;
  const float x1 = static_cast<float>(to.x) + 0.5f;
  const float y1 = static_cast<float>(to.y) + 0.5f;
  const float len = tile_dist(from, to);
  const int steps = static_cast<int>(len * 4.f) + 1;
  for (int i = 1; i < steps; ++i) {
    const float t = static_cast<float>(i) / static_cast<float>(steps);
    const Point p{static_cast<int>(std::floor(x0 + (x1 - x0) * t)),
                  static_cast<int>(std::floor(y0 + (y1 - y0) * t))};
    if (p == from || p == to) {
      continue;
    }
    if (!map_.in_bounds(p)) {
      return false;
    }
    if (tile_blocks_sight(map_.at(p).kind)) {
      return false;
    }
  }
  return true;
}

Cover Battle::cover_against(Point defender, Point attacker) const {
  const int dx = attacker.x - defender.x;
  const int dy = attacker.y - defender.y;
  Cover best = Cover::None;
  auto check = [&](Point p) {
    if (map_.in_bounds(p)) {
      const Cover c = tile_cover(map_.at(p).kind);
      if (static_cast<int>(c) > static_cast<int>(best)) {
        best = c;
      }
    }
  };
  if (dx != 0 && std::abs(dx) * 3 >= std::abs(dy)) {
    check({defender.x + sgn(dx), defender.y});
  }
  if (dy != 0 && std::abs(dy) * 3 >= std::abs(dx)) {
    check({defender.x, defender.y + sgn(dy)});
  }
  return best;
}

Cover Battle::best_cover_at(Point p) const {
  Cover best = Cover::None;
  static constexpr Point k_dirs[] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
  for (Point d : k_dirs) {
    const Point q{p.x + d.x, p.y + d.y};
    if (map_.in_bounds(q)) {
      const Cover c = tile_cover(map_.at(q).kind);
      if (static_cast<int>(c) > static_cast<int>(best)) {
        best = c;
      }
    }
  }
  return best;
}

HitChance Battle::hit_chance(int attacker, int target) const {
  const Unit* a = unit(attacker);
  if (a == nullptr) {
    return {};
  }
  return hit_chance_from(attacker, a->pos, target);
}

HitChance Battle::hit_chance_from(int attacker, Point from, int target) const {
  HitChance h;
  const Unit* a = unit(attacker);
  const Unit* t = unit(target);
  if (a == nullptr || t == nullptr || !t->active() || !hostile(a->side, t->side)) {
    return h;
  }
  const float dist = tile_dist(from, t->pos);
  if (dist > static_cast<float>(sight_range()) || !line_of_sight(from, t->pos)) {
    return h;
  }
  h.visible = true;
  h.base_aim = a->aim + a->weapon.aim_bonus;
  const float over = dist - static_cast<float>(a->weapon.optimal_range);
  if (over > 0.f) {
    h.range_mod = -static_cast<int>(std::lround(over * 3.f));
  } else if (a->role == UnitRole::Assault) {
    h.range_mod = std::min(15, static_cast<int>(std::lround(-over * 3.f)));
  } else if (a->role == UnitRole::Marksman && dist < 4.f) {
    h.range_mod = -10;
  }
  h.cover = t->is_vehicle() ? Cover::None : cover_against(t->pos, from);
  h.flanked = !t->is_vehicle() && h.cover == Cover::None;
  h.cover_mod = h.cover == Cover::Full ? -40 : h.cover == Cover::Half ? -20 : 0;
  if (a->suppressed_by >= 0) {
    h.suppression_mod = -30;
  }
  h.percent = std::clamp(h.base_aim + h.range_mod + h.cover_mod +
                             h.height_mod + h.suppression_mod,
                         5, 95);
  h.crit_percent = 5 + (h.flanked ? 30 : 0) +
                   (a->role == UnitRole::Marksman ? 15 : 0);
  return h;
}

// --- movement ----------------------------------------------------------------

namespace {
// Low cover can be vaulted on the way (extra cost) but not stood on.
bool vaultable(TileKind k) {
  return k == TileKind::Sandbags || k == TileKind::LowWall || k == TileKind::Barrier ||
         k == TileKind::Crate || k == TileKind::Barrels;
}
bool passable(TileKind k) { return tile_walkable(k) || vaultable(k); }
}  // namespace

std::vector<std::uint16_t> Battle::distance_field(const Unit& u) const {
  constexpr std::uint16_t inf = std::numeric_limits<std::uint16_t>::max();
  std::vector<std::uint16_t> dist(map_.tiles.size(), inf);
  using Node = std::pair<int, int>;  // cost, index
  std::priority_queue<Node, std::vector<Node>, std::greater<>> open;
  dist[map_.idx(u.pos)] = 0;
  open.push({0, static_cast<int>(map_.idx(u.pos))});
  std::vector<std::uint8_t> occupied(map_.tiles.size(), 0);
  for (const auto& o : units_) {
    if (o.active() && o.id != u.id) {
      occupied[map_.idx(o.pos)] = 1;
    }
  }
  const int budget = u.mobility * 2 * 10;
  static constexpr int k_dx[] = {1, -1, 0, 0, 1, 1, -1, -1};
  static constexpr int k_dy[] = {0, 0, 1, -1, 1, -1, 1, -1};
  while (!open.empty()) {
    const auto [cost, index] = open.top();
    open.pop();
    if (cost > dist[static_cast<std::size_t>(index)]) {
      continue;
    }
    const Point p{index % map_.width, index / map_.width};
    for (int k = 0; k < 8; ++k) {
      const Point q{p.x + k_dx[k], p.y + k_dy[k]};
      if (!map_.in_bounds(q) || occupied[map_.idx(q)] != 0) {
        continue;
      }
      const TileKind qk = map_.at(q).kind;
      // Vehicles can't vault; infantry climbs over low cover.
      if (u.is_vehicle() ? !tile_walkable(qk) : !passable(qk)) {
        continue;
      }
      const bool diag = k >= 4;
      if (diag) {
        // No cutting corners past obstacles, and no diagonal vaults.
        if (!tile_walkable(map_.at({p.x + k_dx[k], p.y}).kind) ||
            !tile_walkable(map_.at({p.x, p.y + k_dy[k]}).kind) || !tile_walkable(qk)) {
          continue;
        }
      }
      const int nc = cost + (diag ? 14 : 10) + (tile_walkable(qk) ? 0 : 15);
      if (nc > budget) {
        continue;
      }
      if (nc < dist[map_.idx(q)]) {
        dist[map_.idx(q)] = static_cast<std::uint16_t>(nc);
        open.push({nc, static_cast<int>(map_.idx(q))});
      }
    }
  }
  return dist;
}

std::vector<std::uint8_t> Battle::reachable(int unit_id) const {
  std::vector<std::uint8_t> out(map_.tiles.size(), 0);
  const Unit* u = unit(unit_id);
  if (u == nullptr || !u->active() || u->ap <= 0) {
    return out;
  }
  const auto dist = distance_field(*u);
  const int per_ap = u->mobility * 10;
  for (std::size_t i = 0; i < dist.size(); ++i) {
    if (dist[i] == 0 || dist[i] == std::numeric_limits<std::uint16_t>::max() ||
        !tile_walkable(map_.tiles[i].kind)) {
      continue;
    }
    const int cost = (dist[i] + per_ap - 1) / per_ap;
    if (cost <= u->ap) {
      out[i] = static_cast<std::uint8_t>(cost);
    }
  }
  return out;
}

PathPlan Battle::plan_move(int unit_id, Point dest) const {
  PathPlan plan;
  const Unit* u = unit(unit_id);
  if (u == nullptr || !map_.in_bounds(dest) || dest == u->pos ||
      !tile_walkable(map_.at(dest).kind)) {
    return plan;
  }
  const auto dist = distance_field(*u);
  constexpr std::uint16_t inf = std::numeric_limits<std::uint16_t>::max();
  if (dist[map_.idx(dest)] == inf) {
    return plan;
  }
  const int per_ap = u->mobility * 10;
  plan.ap_cost = (dist[map_.idx(dest)] + per_ap - 1) / per_ap;
  if (plan.ap_cost > u->ap) {
    plan.ap_cost = 0;
    return plan;
  }
  // Walk back down the field.
  Point p = dest;
  plan.path.push_back(p);
  static constexpr int k_dx[] = {1, -1, 0, 0, 1, 1, -1, -1};
  static constexpr int k_dy[] = {0, 0, 1, -1, 1, -1, 1, -1};
  while (p != u->pos) {
    Point best = p;
    int best_cost = dist[map_.idx(p)];
    for (int k = 0; k < 8; ++k) {
      const Point q{p.x + k_dx[k], p.y + k_dy[k]};
      if (!map_.in_bounds(q)) {
        continue;
      }
      const int c = dist[map_.idx(q)];
      if (c == inf) {
        continue;
      }
      const int step = (k >= 4 ? 14 : 10) + (tile_walkable(map_.at(p).kind) ? 0 : 15);
      if (c + step == dist[map_.idx(p)] && c < best_cost) {
        best = q;
        best_cost = c;
      }
    }
    if (best == p) {
      plan.path.clear();
      plan.ap_cost = 0;
      return plan;
    }
    p = best;
    plan.path.push_back(p);
  }
  std::reverse(plan.path.begin(), plan.path.end());
  return plan;
}

std::vector<int> Battle::visible_targets(int unit_id) const {
  std::vector<int> out;
  const Unit* u = unit(unit_id);
  if (u == nullptr) {
    return out;
  }
  for (const auto& t : units_) {
    if (t.active() && hostile(u->side, t.side) &&
        tile_dist(u->pos, t.pos) <= static_cast<float>(sight_range()) &&
        line_of_sight(u->pos, t.pos)) {
      out.push_back(t.id);
    }
  }
  return out;
}

// --- actions -----------------------------------------------------------------

ActionError Battle::check_actor(int unit_id) const {
  if (finished_) {
    return ActionError::BattleOver;
  }
  const Unit* u = unit(unit_id);
  if (u == nullptr || !u->active()) {
    return ActionError::InvalidTarget;
  }
  if (u->side != active_) {
    return ActionError::NotYourTurn;
  }
  if (u->ap <= 0) {
    return ActionError::NoAp;
  }
  return ActionError::None;
}

ActionError Battle::move(int unit_id, Point dest) {
  if (const auto e = check_actor(unit_id); e != ActionError::None) {
    return e;
  }
  const PathPlan plan = plan_move(unit_id, dest);
  if (plan.path.size() < 2 || plan.ap_cost <= 0) {
    return ActionError::Unreachable;
  }
  Unit& u = *mut_unit(unit_id);
  u.ap -= plan.ap_cost;
  u.overwatch = false;
  std::vector<Point> walked;
  walked.push_back(plan.path.front());
  for (std::size_t i = 1; i < plan.path.size(); ++i) {
    u.pos = plan.path[i];
    walked.push_back(u.pos);
    reaction_fire(u, walked);
    if (!u.active()) {
      break;
    }
  }
  if (walked.size() >= 2) {
    BattleEvent ev;
    ev.kind = BattleEvent::Kind::Move;
    ev.unit = u.id;
    ev.side = u.side;
    ev.path = std::move(walked);
    events_.push_back(std::move(ev));
  }
  check_end();
  return ActionError::None;
}

void Battle::reaction_fire(Unit& mover, std::vector<Point>& walked) {
  for (auto& o : units_) {
    if (!mover.active()) {
      return;
    }
    if (!o.active() || !hostile(o.side, mover.side) || o.ammo <= 0) {
      continue;
    }
    const bool on_watch = o.overwatch;
    const bool suppressing = mover.suppressed_by == o.id;
    if (!on_watch && !suppressing) {
      continue;
    }
    const HitChance h = hit_chance(o.id, mover.id);
    if (!h.visible) {
      continue;
    }
    // Flush the walked path so the animation shows the shot mid-move.
    if (walked.size() >= 2) {
      BattleEvent mv;
      mv.kind = BattleEvent::Kind::Move;
      mv.unit = mover.id;
      mv.side = mover.side;
      mv.path = walked;
      events_.push_back(std::move(mv));
      walked.erase(walked.begin(), walked.end() - 1);
    }
    o.overwatch = false;
    if (suppressing) {
      mover.suppressed_by = -1;
    }
    resolve_shot(o, mover, true, 15, BattleEvent::Kind::Shot);
  }
}

void Battle::apply_damage(Unit& shooter, Unit& target, int damage,
                          BattleEvent& ev) {
  target.hp -= damage;
  ev.damage = damage;
  if (target.hp <= 0) {
    target.hp = 0;
    target.alive = false;
    target.overwatch = false;
    ev.killed = true;
    ++shooter.kills;
  }
}

void Battle::resolve_shot(Unit& shooter, Unit& target, bool reaction,
                          int aim_penalty, BattleEvent::Kind kind) {
  HitChance h = hit_chance(shooter.id, target.id);
  const int chance = std::clamp(h.percent - aim_penalty, 5, 95);
  BattleEvent ev;
  ev.kind = kind;
  ev.unit = shooter.id;
  ev.target = target.id;
  ev.side = shooter.side;
  ev.reaction = reaction;
  ev.chance = chance;
  shooter.ammo = std::max(0, shooter.ammo - 1);
  ev.hit = rng_.roll(chance);
  if (ev.hit) {
    int dmg = rng_.range(shooter.weapon.damage_min, shooter.weapon.damage_max);
    if (target.is_vehicle()) {
      dmg += shooter.weapon.vehicle_damage_bonus;
    }
    ev.crit = rng_.roll(h.crit_percent);
    if (ev.crit) {
      dmg = dmg * 3 / 2;
    }
    dmg = std::max(1, dmg - target.armor);
    apply_damage(shooter, target, dmg, ev);
  }
  char buf[160];
  if (ev.hit) {
    std::snprintf(buf, sizeof(buf), "%s%s hits %s for %d%s%s",
                  reaction ? "Reaction: " : "", shooter.name.c_str(),
                  target.name.c_str(), ev.damage, ev.crit ? " (CRIT)" : "",
                  ev.killed ? " - KIA" : "");
  } else {
    std::snprintf(buf, sizeof(buf), "%s%s misses %s (%d%%)",
                  reaction ? "Reaction: " : "", shooter.name.c_str(),
                  target.name.c_str(), chance);
  }
  ev.text = buf;
  events_.push_back(std::move(ev));
}

ActionError Battle::fire(int unit_id, int target_id) {
  if (const auto e = check_actor(unit_id); e != ActionError::None) {
    return e;
  }
  Unit& u = *mut_unit(unit_id);
  Unit* t = mut_unit(target_id);
  if (t == nullptr || !t->active() || !hostile(u.side, t->side)) {
    return ActionError::InvalidTarget;
  }
  if (u.ammo <= 0) {
    return ActionError::NoAmmo;
  }
  const HitChance h = hit_chance(unit_id, target_id);
  if (!h.visible) {
    return ActionError::NoLineOfSight;
  }
  u.ap = 0;  // firing ends the unit's turn
  u.overwatch = false;
  resolve_shot(u, *t, false, 0, BattleEvent::Kind::Shot);
  check_morale();
  check_end();
  return ActionError::None;
}

ActionError Battle::set_overwatch(int unit_id) {
  if (const auto e = check_actor(unit_id); e != ActionError::None) {
    return e;
  }
  Unit& u = *mut_unit(unit_id);
  if (u.ammo <= 0) {
    return ActionError::NoAmmo;
  }
  u.ap = 0;
  u.overwatch = true;
  BattleEvent ev;
  ev.kind = BattleEvent::Kind::Overwatch;
  ev.unit = u.id;
  ev.side = u.side;
  ev.text = u.name + " is on overwatch";
  events_.push_back(std::move(ev));
  return ActionError::None;
}

ActionError Battle::suppress(int unit_id, int target_id) {
  if (const auto e = check_actor(unit_id); e != ActionError::None) {
    return e;
  }
  Unit& u = *mut_unit(unit_id);
  Unit* t = mut_unit(target_id);
  if (t == nullptr || !t->active() || !hostile(u.side, t->side)) {
    return ActionError::InvalidTarget;
  }
  if (u.ammo < 2) {
    return ActionError::NoAmmo;
  }
  if (!hit_chance(unit_id, target_id).visible) {
    return ActionError::NoLineOfSight;
  }
  u.ap = 0;
  u.ammo -= 2;
  u.overwatch = false;
  t->suppressed_by = u.id;
  t->overwatch = false;
  BattleEvent ev;
  ev.kind = BattleEvent::Kind::Suppress;
  ev.unit = u.id;
  ev.target = t->id;
  ev.side = u.side;
  ev.text = u.name + " suppresses " + t->name;
  events_.push_back(std::move(ev));
  return ActionError::None;
}

ActionError Battle::throw_grenade(int unit_id, Point at) {
  if (const auto e = check_actor(unit_id); e != ActionError::None) {
    return e;
  }
  Unit& u = *mut_unit(unit_id);
  if (u.grenades <= 0) {
    return ActionError::NoGrenades;
  }
  if (!map_.in_bounds(at) ||
      tile_dist(u.pos, at) > static_cast<float>(grenade_range())) {
    return ActionError::OutOfRange;
  }
  if (!line_of_sight(u.pos, at) && !tile_blocks_sight(map_.at(at).kind)) {
    return ActionError::NoLineOfSight;
  }
  u.ap -= 1;
  u.grenades -= 1;
  u.overwatch = false;
  BattleEvent ev;
  ev.kind = BattleEvent::Kind::Grenade;
  ev.unit = u.id;
  ev.side = u.side;
  ev.at = at;
  ev.text = u.name + " throws a frag grenade";
  events_.push_back(ev);
  for (int dy = -1; dy <= 1; ++dy) {
    for (int dx = -1; dx <= 1; ++dx) {
      const Point p{at.x + dx, at.y + dy};
      if (!map_.in_bounds(p)) {
        continue;
      }
      if (tile_destructible(map_.at(p).kind)) {
        map_.at(p).kind = TileKind::Rubble;
        BattleEvent ce;
        ce.kind = BattleEvent::Kind::CoverDestroyed;
        ce.at = p;
        ce.unit = u.id;
        events_.push_back(ce);
      }
    }
  }
  for (auto& t : units_) {
    if (!t.active() || std::abs(t.pos.x - at.x) > 1 ||
        std::abs(t.pos.y - at.y) > 1) {
      continue;
    }
    BattleEvent hit;
    hit.kind = BattleEvent::Kind::Shot;
    hit.unit = u.id;
    hit.target = t.id;
    hit.side = u.side;
    hit.hit = true;
    hit.chance = 100;
    hit.reaction = true;  // drawn as blast damage, not a tracer
    const int dmg = std::max(1, rng_.range(3, 5) - t.armor / 2);
    apply_damage(u, t, dmg, hit);
    hit.text = t.name + " caught in the blast for " + std::to_string(dmg) +
               (hit.killed ? " - KIA" : "");
    events_.push_back(std::move(hit));
  }
  check_morale();
  check_end();
  return ActionError::None;
}

ActionError Battle::use_medkit(int unit_id, int target_id) {
  if (const auto e = check_actor(unit_id); e != ActionError::None) {
    return e;
  }
  Unit& u = *mut_unit(unit_id);
  Unit* t = mut_unit(target_id);
  if (u.medkits <= 0) {
    return ActionError::NoMedkits;
  }
  if (t == nullptr || !t->active() || hostile(u.side, t->side) ||
      t->is_vehicle() || t->hp >= t->max_hp ||
      std::max(std::abs(t->pos.x - u.pos.x), std::abs(t->pos.y - u.pos.y)) > 1) {
    return ActionError::InvalidTarget;
  }
  u.ap -= 1;
  u.medkits -= 1;
  const int before = t->hp;
  t->hp = std::min(t->max_hp, t->hp + 4);
  BattleEvent ev;
  ev.kind = BattleEvent::Kind::Heal;
  ev.unit = u.id;
  ev.target = t->id;
  ev.side = u.side;
  ev.damage = t->hp - before;
  ev.text = u.name + " treats " + t->name;
  events_.push_back(std::move(ev));
  return ActionError::None;
}

ActionError Battle::reload(int unit_id) {
  if (const auto e = check_actor(unit_id); e != ActionError::None) {
    return e;
  }
  Unit& u = *mut_unit(unit_id);
  if (u.ammo >= u.weapon.magazine) {
    return ActionError::FullAmmo;
  }
  u.ap -= 1;
  u.ammo = u.weapon.magazine;
  BattleEvent ev;
  ev.kind = BattleEvent::Kind::Reload;
  ev.unit = u.id;
  ev.side = u.side;
  ev.text = u.name + " reloads";
  events_.push_back(std::move(ev));
  return ActionError::None;
}

// --- turns -------------------------------------------------------------------

bool Battle::side_has_units(Side s) const {
  return std::any_of(units_.begin(), units_.end(), [&](const Unit& u) {
    return u.side == s && u.active();
  });
}

bool Battle::team_alive(bool friendly_team) const {
  return std::any_of(units_.begin(), units_.end(), [&](const Unit& u) {
    return friendly(u.side) == friendly_team && u.active();
  });
}

void Battle::start_side_turn() {
  for (auto& u : units_) {
    if (u.side == active_ && u.active()) {
      u.ap = 2;
      u.overwatch = false;
    }
    // Suppression lasts until the suppressor's side moves again.
    if (u.suppressed_by >= 0) {
      const Unit* s = unit(u.suppressed_by);
      if (s == nullptr || !s->active() || s->side == active_) {
        u.suppressed_by = -1;
      }
    }
  }
  BattleEvent ev;
  ev.kind = BattleEvent::Kind::TurnStart;
  ev.side = active_;
  events_.push_back(ev);
}

void Battle::end_turn() {
  if (finished_) {
    return;
  }
  for (auto& u : units_) {
    if (u.side == active_) {
      u.ap = 0;
    }
  }
  for (int guard = 0; guard < 3; ++guard) {
    if (active_ == Side::Player) {
      active_ = Side::Allied;
    } else if (active_ == Side::Allied) {
      active_ = Side::Enemy;
    } else {
      active_ = Side::Player;
      ++turn_;
    }
    if (side_has_units(active_)) {
      break;
    }
  }
  if (turn_ > 20 && !setup_.patrol) {
    const float t = territory_secured01();
    const bool attacker_holds = t >= 0.67f;
    const bool defender_holds = t <= 0.34f;
    finish(attacker_holds   ? Outcome::AttackerWon
           : defender_holds ? Outcome::DefenderWon
                            : Outcome::Inconclusive);
    return;
  }
  start_side_turn();
}

void Battle::check_morale() {
  int lost_friendly = 0;
  int lost_enemy = 0;
  for (const auto& u : units_) {
    if (!u.alive) {
      (friendly(u.side) ? lost_friendly : lost_enemy) += 1;
    }
  }
  const ForceDesc& mine = setup_.player_is_attacker ? setup_.attacker
                                                    : setup_.defender;
  const ForceDesc& theirs = setup_.player_is_attacker ? setup_.defender
                                                      : setup_.attacker;
  auto breaks = [](int lost, int start, float morale) {
    const float threshold = 0.5f + 0.4f * std::clamp(morale, 0.f, 1.f);
    return start > 0 && static_cast<float>(lost) >=
                            threshold * static_cast<float>(start);
  };
  auto rout = [&](bool friendly_team) {
    for (auto& u : units_) {
      if (friendly(u.side) == friendly_team && u.active()) {
        u.routed = true;
      }
    }
    BattleEvent ev;
    ev.kind = BattleEvent::Kind::Routed;
    ev.side = friendly_team ? Side::Player : Side::Enemy;
    ev.text = friendly_team ? "Our forces break and fall back"
                            : "The enemy breaks and retreats";
    events_.push_back(ev);
  };
  if (!routed_enemy_ && breaks(lost_enemy, start_enemy_, theirs.morale01)) {
    routed_enemy_ = true;
    rout(false);
  } else if (!routed_friendly_ &&
             breaks(lost_friendly, start_friendly_, mine.morale01)) {
    routed_friendly_ = true;
    rout(true);
  }
}

void Battle::check_end() {
  if (finished_ || setup_.patrol) {
    return;
  }
  const bool friendly_up = team_alive(true);
  const bool enemy_up = team_alive(false);
  if (friendly_up && enemy_up) {
    return;
  }
  const bool player_team_won = friendly_up && !enemy_up;
  if (!friendly_up && !enemy_up) {
    finish(Outcome::Inconclusive);
    return;
  }
  const bool attacker_won = player_team_won == setup_.player_is_attacker;
  finish(attacker_won ? Outcome::AttackerWon : Outcome::DefenderWon);
}

void Battle::retreat_player() {
  if (finished_) {
    return;
  }
  for (auto& u : units_) {
    if (friendly(u.side) && u.active()) {
      u.routed = true;
    }
  }
  routed_friendly_ = true;
  BattleEvent ev;
  ev.kind = BattleEvent::Kind::Routed;
  ev.side = Side::Player;
  ev.text = "Withdrawal ordered";
  events_.push_back(ev);
  finish(setup_.player_is_attacker ? Outcome::DefenderWon : Outcome::AttackerWon);
}

void Battle::finish(Outcome outcome) {
  finished_ = true;
  outcome_ = outcome;
  BattleEvent ev;
  ev.kind = BattleEvent::Kind::BattleOver;
  ev.text = outcome == Outcome::AttackerWon   ? "Attacker takes the ground"
            : outcome == Outcome::DefenderWon ? "Defender holds the ground"
                                              : "The fighting dies down";
  events_.push_back(ev);
}

std::vector<int> Battle::control_state() const {
  std::vector<int> out;
  for (const auto& cp : map_.control_points) {
    bool f = false;
    bool e = false;
    for (const auto& u : units_) {
      if (!u.active() || tile_dist(u.pos, cp.at) > 3.5f) {
        continue;
      }
      (friendly(u.side) ? f : e) = true;
    }
    out.push_back(f && !e ? 1 : e && !f ? -1 : 0);
  }
  return out;
}

float Battle::territory_secured01() const {
  const auto state = control_state();
  if (state.empty()) {
    return 0.f;
  }
  // +1 = player team holds it. Contested points (both sides present) count
  // half; empty points stay with the defender.
  float attacker = 0.f;
  for (std::size_t i = 0; i < state.size(); ++i) {
    const int s = setup_.player_is_attacker ? state[i] : -state[i];
    if (s > 0) {
      attacker += 1.f;
      continue;
    }
    if (state[i] != 0) {
      continue;
    }
    bool f = false;
    bool e = false;
    for (const auto& u : units_) {
      if (u.active() && tile_dist(u.pos, map_.control_points[i].at) <= 3.5f) {
        (friendly(u.side) ? f : e) = true;
      }
    }
    if (f && e) {
      attacker += 0.5f;
    }
  }
  return attacker / static_cast<float>(state.size());
}

EngagementResult Battle::result(bool played_manually) const {
  EngagementResult r;
  r.engagement_id = setup_.engagement_id;
  r.played_manually = played_manually;
  r.turns = turn_;
  r.outcome = outcome_;
  if (!finished_) {
    r.outcome = Outcome::Inconclusive;
  }
  // Territory: a decisive win takes the whole sector.
  float territory = territory_secured01();
  if (finished_ && r.outcome == Outcome::AttackerWon) {
    territory = std::max(territory, 1.f);
  } else if (finished_ && r.outcome == Outcome::DefenderWon) {
    territory = std::min(territory, 0.f);
  }
  r.territory_secured01 = territory;

  struct Tally {
    int infantry = 0;
    int killed = 0;
    int wounded = 0;
    int vehicles_lost = 0;
    float dead_units = 0.f;
    float hurt_units = 0.f;
  };
  Tally friendly_t;
  Tally enemy_t;
  for (const auto& u : units_) {
    Tally& t = friendly(u.side) ? friendly_t : enemy_t;
    if (u.is_vehicle()) {
      if (!u.alive) {
        ++t.vehicles_lost;
      }
      continue;
    }
    ++t.infantry;
    if (!u.alive) {
      t.dead_units += 1.f;
    } else {
      t.hurt_units += 1.f - static_cast<float>(u.hp) /
                                static_cast<float>(std::max(1, u.max_hp));
      if (u.routed) {
        t.hurt_units += 0.15f;  // stragglers lost in the retreat
      }
    }
  }
  const ForceDesc& mine = setup_.player_is_attacker ? setup_.attacker
                                                    : setup_.defender;
  const ForceDesc& theirs = setup_.player_is_attacker ? setup_.defender
                                                      : setup_.attacker;
  auto scale = [](Tally& t, const ForceDesc& f) {
    // The battlefield is the sharp end of a company engagement: the rest of
    // the company fights at lower intensity, so each battlefield unit stands
    // for a bit under half its share of the company's men.
    const float men = 0.45f * static_cast<float>(f.troops) /
                      static_cast<float>(std::max(1, t.infantry));
    // A destroyed fire team: about a third killed, the rest wounded.
    t.killed = static_cast<int>(std::lround(t.dead_units * men * 0.35f));
    t.wounded = static_cast<int>(std::lround(t.dead_units * men * 0.65f +
                                             t.hurt_units * men * 0.6f));
    const int total = t.killed + t.wounded;
    if (total > f.troops) {
      t.wounded = std::max(0, f.troops - t.killed);
    }
    t.vehicles_lost = std::min(t.vehicles_lost, f.vehicles);
  };
  scale(friendly_t, mine);
  scale(enemy_t, theirs);
  const Tally& att = setup_.player_is_attacker ? friendly_t : enemy_t;
  const Tally& def = setup_.player_is_attacker ? enemy_t : friendly_t;
  r.attacker_killed = att.killed;
  r.attacker_wounded = att.wounded;
  r.attacker_vehicles_lost = att.vehicles_lost;
  r.defender_killed = def.killed;
  r.defender_wounded = def.wounded;
  r.defender_vehicles_lost = def.vehicles_lost;

  // Experience: every fight teaches something; trading well and winning
  // teach more (fix log item 7).
  int friendly_kills = 0;
  int enemy_kills = 0;
  for (const auto& u : units_) {
    (friendly(u.side) ? friendly_kills : enemy_kills) += u.kills;
  }
  auto gain = [](int kills, int units, bool won) {
    const float rate = static_cast<float>(kills) / static_cast<float>(std::max(1, units));
    return 0.02f + 0.06f * std::min(1.f, rate) + (won ? 0.02f : 0.f);
  };
  const bool attacker_won = r.outcome == Outcome::AttackerWon;
  const bool defender_won = r.outcome == Outcome::DefenderWon;
  const float g_mine = gain(friendly_kills, start_friendly_,
                            setup_.player_is_attacker ? attacker_won : defender_won);
  const float g_theirs = gain(enemy_kills, start_enemy_,
                              setup_.player_is_attacker ? defender_won : attacker_won);
  r.attacker_experience_gain = setup_.player_is_attacker ? g_mine : g_theirs;
  r.defender_experience_gain = setup_.player_is_attacker ? g_theirs : g_mine;

  // Damage: share of the destructible cover reduced to rubble.
  int rubble = 0;
  for (int y = 0; y < map_.height; ++y) {
    for (int x = 0; x < map_.width; ++x) {
      if (map_.at(Point{x, y}).kind == TileKind::Rubble) {
        ++rubble;
      }
    }
  }
  r.damage01 = std::clamp(static_cast<float>(rubble - start_rubble_) /
                              static_cast<float>(std::max(1, start_destructible_)),
                          0.f, 1.f);

  // The commanded lead squad as it walks off the field.
  r.lead_squad_is_attacker = setup_.player_is_attacker;
  for (const auto& u : units_) {
    if (u.side != Side::Player || !u.alive) {
      continue;
    }
    SquadMember m;
    m.name = u.name;
    m.role = u.role;
    m.health01 = std::clamp(static_cast<float>(u.hp) /
                                static_cast<float>(std::max(1, u.max_hp)),
                            0.1f, 1.f);
    m.experience01 = std::min(1.f, u.experience01 + 0.04f + 0.04f * static_cast<float>(u.kills));
    r.lead_squad.push_back(std::move(m));
  }
  return r;
}

}  // namespace gsg::tactical
