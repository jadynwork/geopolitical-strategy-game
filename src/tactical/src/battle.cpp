#include "gsg/tactical/battle.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <limits>
#include <optional>
#include <utility>

namespace gsg::tactical {

bool arid_terrain(Terrain t) noexcept {
  return t == Terrain::Urban || t == Terrain::Desert || t == Terrain::Coast;
}

const char* action_error_text(ActionError error) noexcept {
  switch (error) {
    case ActionError::None: return "";
    case ActionError::NotYourTurn: return "Wait for your turn";
    case ActionError::NoAp: return "No actions left this turn";
    case ActionError::NoAmmo: return "Out of ammo, reload first";
    case ActionError::OutOfRange: return "Out of range";
    case ActionError::NoLineOfSight: return "Can't see them from here";
    case ActionError::InvalidTarget: return "Can't do that there";
    case ActionError::Unreachable: return "Can't get there this turn";
    case ActionError::NoGrenades: return "No grenades left";
    case ActionError::NoMedkits: return "No medkits left";
    case ActionError::FullAmmo: return "Already loaded";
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
  ground_.build(map_);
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

const Unit* Battle::unit_at(Pos p) const noexcept {
  const Unit* best = nullptr;
  float best_d = 1e9f;
  for (const auto& u : units_) {
    const float d = dist(u.pos, p);
    if (u.active() && d < u.radius() && d < best_d) {
      best = &u;
      best_d = d;
    }
  }
  return best;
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

/// Cells of the largest connected area where a body of `radius` fits.
std::vector<std::uint8_t> largest_area(const Ground& g, float radius) {
  const auto& clear = g.clearance_cells();
  const int w = g.cells_w();
  const int h = g.cells_h();
  std::vector<std::int32_t> area(clear.size(), 0);
  std::vector<int> stack;
  std::int32_t next = 0;
  std::int32_t best = 0;
  int best_n = 0;
  for (std::size_t i = 0; i < clear.size(); ++i) {
    if (area[i] != 0 || clear[i] < radius) {
      continue;
    }
    ++next;
    int n = 0;
    area[i] = next;
    stack.push_back(static_cast<int>(i));
    while (!stack.empty()) {
      const int c = stack.back();
      stack.pop_back();
      ++n;
      const int x = c % w;
      const int y = c / w;
      auto visit = [&](int qx, int qy) {
        if (qx < 0 || qy < 0 || qx >= w || qy >= h) {
          return;
        }
        const auto q = static_cast<std::size_t>(qy * w + qx);
        if (area[q] == 0 && clear[q] >= radius) {
          area[q] = next;
          stack.push_back(static_cast<int>(q));
        }
      };
      visit(x + 1, y);
      visit(x - 1, y);
      visit(x, y + 1);
      visit(x, y - 1);
    }
    if (n > best_n) {
      best_n = n;
      best = next;
    }
  }
  std::vector<std::uint8_t> out(clear.size(), 0);
  for (std::size_t i = 0; i < out.size(); ++i) {
    out[i] = best != 0 && area[i] == best ? 1 : 0;
  }
  return out;
}

}  // namespace

void Battle::spawn_forces() {
  const ForceDesc& mine = setup_.player_is_attacker ? setup_.attacker
                                                    : setup_.defender;
  const ForceDesc& theirs = setup_.player_is_attacker ? setup_.defender
                                                      : setup_.attacker;
  Rng pick{setup_.seed ^ 0xA11CE5ULL};

  // Open ground every vehicle spot can be driven to from the others: the
  // largest connected area with room for one.
  const std::vector<std::uint8_t> drivable = largest_area(ground_, k_vehicle_radius);

  // Free spots in a zone, preferring ones right up against cover.
  struct Taken {
    Pos p;
    float r;
  };
  std::vector<Taken> taken;
  const Pos mid{static_cast<float>(map_.width) * 0.5f, static_cast<float>(map_.height) * 0.5f};
  auto fits = [&](Pos p, float r) {
    if (ground_.clearance(p, r + 0.1f) < r ||
        (r > k_infantry_radius && drivable[static_cast<std::size_t>(ground_.cell_of(p))] == 0)) {
      return false;
    }
    return std::none_of(taken.begin(), taken.end(),
                        [&](const Taken& t) { return dist(t.p, p) < t.r + r + 0.05f; });
  };
  auto place = [&](auto in_zone, bool prefer_cover, float pull_to_middle = 0.f) -> Pos {
    const float r = prefer_cover ? k_infantry_radius : k_vehicle_radius;
    Pos best{-1.f, -1.f};
    float best_score = -1e9f;
    for (int tries = 0; tries < 400; ++tries) {
      Pos p{pick.unit() * static_cast<float>(map_.width),
            pick.unit() * static_cast<float>(map_.height)};
      if (!in_zone(tile_of(p))) {
        continue;
      }
      if (prefer_cover) {
        p = ground_.snap_to_cover(p, r);
      }
      if (!fits(p, r)) {
        continue;
      }
      float score = 6.f * pick.unit();
      if (prefer_cover) {
        score += 10.f * static_cast<float>(static_cast<int>(best_cover_at(p)));
      }
      // Spread out: grenades punish clusters.
      for (const Taken& t : taken) {
        if (dist(t.p, p) < 1.6f) {
          score -= 7.f;
        }
      }
      score -= pull_to_middle * dist(p, mid);
      if (score > best_score) {
        best_score = score;
        best = p;
      }
    }
    if (best.x < 0.f) {
      // Fallback: the first spot with room, anywhere.
      const int n = ground_.cells_w() * ground_.cells_h();
      for (int i = 0; i < n; ++i) {
        if (fits(ground_.cell_center(i), r)) {
          best = ground_.cell_center(i);
          break;
        }
      }
    }
    if (best.x < 0.f) {
      best = mid;
    }
    taken.push_back({best, r});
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
  // A company whose units are known brings what it has (fix log item 6):
  // no rocket team without anti-tank teams, no marksman without recon, and
  // its vehicle is a tank when it has tanks but no IFVs.
  const bool mine_mix = mine.mix.known();
  const bool lead_tank = mine_mix && mine.mix.tank > 0 && mine.mix.mechanized == 0;
  // Whoever came through the last battle fights again, with their wounds and
  // experience. The company fills the places of the dead, as far as it has
  // the men: a full squad from 56, four from a company worn down to 28.
  struct Slot {
    UnitRole role;
    int number;
    std::optional<SquadMember> who;
  };
  std::vector<Slot> slots;
  int number = 0;
  for (UnitRole role : k_default_roles) {
    ++number;
    if (role == UnitRole::Vehicle && mine.vehicles <= 0) {
      continue;
    }
    if (mine_mix && role == UnitRole::AntiTank && mine.mix.antitank <= 0) {
      role = UnitRole::Rifleman;
    }
    if (mine_mix && role == UnitRole::Marksman && mine.mix.recon <= 0) {
      role = UnitRole::Rifleman;
    }
    slots.push_back({role, number, std::nullopt});
  }
  std::vector<SquadMember> veterans = mine.lead_squad;
  auto seat = [&](Slot& slot, auto suits) {
    const auto it = std::find_if(veterans.begin(), veterans.end(), suits);
    if (!slot.who && it != veterans.end()) {
      slot.who = std::move(*it);
      veterans.erase(it);
    }
  };
  for (Slot& slot : slots) {
    seat(slot, [&](const SquadMember& m) { return m.role == slot.role; });
  }
  // Then those whose own job the company no longer has.
  for (Slot& slot : slots) {
    if (slot.role != UnitRole::Vehicle) {
      seat(slot, [](const SquadMember& m) { return m.role != UnitRole::Vehicle; });
    }
  }
  auto taken_name = [&](const std::string& surname) {
    return std::any_of(slots.begin(), slots.end(), [&](const Slot& o) {
      return o.who && o.who->name.substr(o.who->name.rfind(' ') + 1) == surname;
    });
  };
  const int base = pick.range(0, 23);
  const int room = std::clamp(mine.troops / 7, 4, 8);
  int soldiers = static_cast<int>(std::count_if(slots.begin(), slots.end(), [](const Slot& o) {
    return o.who && o.who->role != UnitRole::Vehicle;
  }));
  auto recruit = [&](Slot& slot) {
    if (slot.who || (slot.role != UnitRole::Vehicle && soldiers++ >= room)) {
      return;
    }
    SquadMember m;
    m.role = slot.role;
    m.experience01 = std::clamp(mine.experience01, 0.f, 1.f);
    if (slot.role == UnitRole::Vehicle) {
      m.name = mine.company_id.empty() ? "TECHNICAL"
               : lead_tank ? "T-72 TANK"
               : arid_terrain(setup_.terrain) ? "BTR-60 APC" : "BMP-2 IFV";
    } else {
      int n = base + slot.number * 7;
      while (taken_name(k_surnames[n % 24])) {
        ++n;  // 24 names for 9 places: always one free
      }
      m.name = std::string(rank_for(slot.role, slot.number)) + " " + k_surnames[n % 24];
    }
    slot.who = std::move(m);
  };
  // The specialists' places first.
  for (Slot& slot : slots) {
    if (slot.role != UnitRole::Rifleman) {
      recruit(slot);
    }
  }
  for (Slot& slot : slots) {
    recruit(slot);
  }
  std::vector<SquadMember> squad;
  for (Slot& slot : slots) {
    if (slot.who) {
      squad.push_back(std::move(*slot.who));
    }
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
        (militia ? 44.f : 47.f) + quality * 15.f + exp01 * 24.f));
    if (role == UnitRole::Vehicle && tank && !militia) {
      // Main battle tank: tougher and slower than an IFV.
      u.max_hp = 22;
      u.armor = 3;
      u.mobility = 6.f;
      u.grenades = 0;
    } else if (role == UnitRole::Vehicle) {
      u.max_hp = militia ? 10 : 16;
      u.armor = militia ? 1 : 2;
      u.mobility = 8.f;
      u.grenades = 0;
    } else {
      u.max_hp = static_cast<int>(
          std::lround((militia ? 7.f : 8.f) + quality * 4.f + exp01 * 3.f));
      u.mobility = role == UnitRole::Assault ? 7.f : role == UnitRole::Heavy ? 5.f : 6.f;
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
    u.pos = place(player_zone, !u.is_vehicle());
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

// --- shooting ----------------------------------------------------------------

HitChance Battle::hit_chance(int attacker, int target) const {
  const Unit* a = unit(attacker);
  if (a == nullptr) {
    return {};
  }
  return hit_chance_from(attacker, a->pos, target);
}

HitChance Battle::hit_chance_from(int attacker, Pos from, int target) const {
  HitChance h;
  const Unit* a = unit(attacker);
  const Unit* t = unit(target);
  if (a == nullptr || t == nullptr || !t->active() || !hostile(a->side, t->side)) {
    return h;
  }
  const float range = dist(from, t->pos);
  if (range > sight_range() || !line_of_sight(from, t->pos)) {
    return h;
  }
  h.visible = true;
  h.base_aim = a->aim + a->weapon.aim_bonus;
  const float over = range - static_cast<float>(a->weapon.optimal_range);
  if (over > 0.f) {
    h.range_mod = -static_cast<int>(std::lround(over * 3.f));
  } else if (a->role == UnitRole::Assault) {
    h.range_mod = std::min(15, static_cast<int>(std::lround(-over * 3.f)));
  } else if (a->role == UnitRole::Marksman && range < 4.f) {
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
// Paths may brush an obstacle by this much: the fine cells are coarser than
// the exact footprints, and a gap a soldier fits through must stay open.
constexpr float k_brush = 0.06f;
// Climbing over low cover is this much slower than walking.
constexpr float k_climb = 2.5f;
}  // namespace

int MoveField::ap_for(float length) const noexcept {
  const float extra = length - stride;
  return extra <= 1e-3f ? 0 : static_cast<int>(std::ceil((extra - 1e-3f) / per_ap));
}

bool Battle::can_stand(int unit_id, Pos p) const {
  const Unit* u = unit(unit_id);
  if (u == nullptr || ground_.clearance(p, u->radius() + 0.1f) < u->radius() - 0.01f) {
    return false;
  }
  return std::none_of(units_.begin(), units_.end(), [&](const Unit& o) {
    return o.active() && o.id != u->id && dist(o.pos, p) < o.radius() + u->radius() - 0.02f;
  });
}

namespace {

/// Straight walk between two points over open ground only. Strides ahead by
/// the room to spare around each point, so open ground costs little; close to
/// something, where the fine cells are too coarse, it measures exactly.
bool walkable_line(const Ground& g, const MoveField& f, Pos a, Pos b) {
  constexpr float k_min_step = 0.2f;
  const float len = dist(a, b);
  if (len < 1e-4f) {
    return true;
  }
  const Pos d = (b - a) * (1.f / len);
  for (float t = k_min_step;;) {
    const bool last = t >= len;
    const Pos p = last ? b : a + d * t;
    const int cell = g.cell_of(p);
    const float slack = dist(p, g.cell_center(cell));
    float room = f.room[static_cast<std::size_t>(cell)] - slack;  // at least this much
    if (room < 0.f) {
      if (room + 2.f * slack < 0.f) {
        return false;
      }
      room = g.clearance(p, f.need + 0.1f) - f.need;
      for (const auto& o : f.blockers) {
        room = std::min(room, dist(p, o.at) - o.radius);
      }
      if (room < 0.f) {
        return false;
      }
    }
    if (last) {
      return true;
    }
    t += std::max(k_min_step, room);
  }
}

}  // namespace

// Lazy Theta*: Dijkstra over the fine cells, but each cell's way back is the
// last corner it can walk straight to, so distances are true walking
// distances at any angle rather than counts of steps.
MoveField Battle::move_field(int unit_id) const {
  MoveField f;
  const Unit* u = unit(unit_id);
  if (u == nullptr || !u->active()) {
    return f;
  }
  f.unit = unit_id;
  f.origin = u->pos;
  f.stride = u->stride;
  f.per_ap = u->mobility;
  f.ap = u->ap;
  const float budget = f.range();
  const int w = ground_.cells_w();
  const int h = ground_.cells_h();
  const auto n = static_cast<std::size_t>(w * h);
  f.cost.assign(n, MoveField::k_unreachable);
  f.from.assign(n, -1);
  f.pass.assign(n, 0);
  f.room.assign(n, -1.f);
  if (budget <= 0.f) {
    return f;
  }
  const float need = u->radius() - k_brush;
  f.need = need;
  const auto& all = ground_.clearance_cells();
  const auto& hard = ground_.hard_clearance_cells();
  for (std::size_t i = 0; i < n; ++i) {
    f.room[i] = all[i] - need;
    f.pass[i] = all[i] >= need ? 1 : !u->is_vehicle() && hard[i] >= need ? 2 : 0;
  }
  // Soldiers slip past their own, but not through the enemy or a hull.
  constexpr float res = static_cast<float>(Ground::k_res);
  for (const auto& o : units_) {
    if (!o.active() || o.id == u->id ||
        (!o.is_vehicle() && !u->is_vehicle() && !hostile(o.side, u->side))) {
      continue;
    }
    const float r = (o.radius() + u->radius()) * 0.85f;
    f.blockers.push_back({o.pos, r});
    const float reach = r + Ground::k_clear_cap - need;  // as far as `room` looks
    const int x0 = std::max(0, static_cast<int>((o.pos.x - reach) * res));
    const int x1 = std::min(w - 1, static_cast<int>((o.pos.x + reach) * res));
    const int y0 = std::max(0, static_cast<int>((o.pos.y - reach) * res));
    const int y1 = std::min(h - 1, static_cast<int>((o.pos.y + reach) * res));
    for (int y = y0; y <= y1; ++y) {
      for (int x = x0; x <= x1; ++x) {
        const auto i = static_cast<std::size_t>(y * w + x);
        const float gap = dist(ground_.cell_center(y * w + x), o.pos) - r;
        f.room[i] = std::min(f.room[i], gap);
        if (gap < 0.f) {
          f.pass[i] = 0;
        }
      }
    }
  }

  const int start = ground_.cell_of(u->pos);
  // Where a cell's way back leads: a corner cell, or the unit itself.
  auto point_of = [&](std::int32_t c) { return c < 0 ? u->pos : ground_.cell_center(c); };
  auto cost_of = [&](std::int32_t c) { return c < 0 ? 0.f : f.cost[static_cast<std::size_t>(c)]; };
  static constexpr int k_dx[] = {1, -1, 0, 0, 1, 1, -1, -1};
  static constexpr int k_dy[] = {0, 0, 1, -1, 1, -1, 1, -1};
  constexpr float cell = 1.f / res;
  constexpr float diag = 1.41421356f / res;
  // No squeezing diagonally past a corner.
  auto cuts_corner = [&](int x, int y, int k) {
    return k >= 4 && (f.pass[static_cast<std::size_t>(y * w + x + k_dx[k])] == 0 ||
                      f.pass[static_cast<std::size_t>((y + k_dy[k]) * w + x)] == 0);
  };
  std::vector<std::uint8_t> done(n, 0);
  // Bucket queue: cells wait in bands of distance narrower than one step, so
  // taking them band by band is as good as sorting them.
  constexpr float k_band = 0.125f;
  std::vector<std::vector<std::int32_t>> bands(static_cast<std::size_t>(budget / k_band) + 2);
  std::size_t band = 0;
  auto push = [&](float c, std::int32_t q) {
    bands[std::max(band, static_cast<std::size_t>(c / k_band))].push_back(q);
  };
  f.cost[static_cast<std::size_t>(start)] = dist(u->pos, ground_.cell_center(start));
  f.pass[static_cast<std::size_t>(start)] = 1;
  push(0.f, start);
  while (band < bands.size()) {
    if (bands[band].empty()) {
      ++band;
      continue;
    }
    const std::int32_t s = bands[band].back();
    bands[band].pop_back();
    const auto si = static_cast<std::size_t>(s);
    if (done[si] != 0) {
      continue;
    }
    const int x = s % w;
    const int y = s / w;
    if (s != start && f.pass[si] == 1 &&
        !walkable_line(ground_, f, point_of(f.from[si]), ground_.cell_center(s))) {
      // The shortcut runs into something: step from the best neighbour.
      f.cost[si] = MoveField::k_unreachable;
      for (int k = 0; k < 8; ++k) {
        const int qx = x + k_dx[k];
        const int qy = y + k_dy[k];
        if (qx < 0 || qy < 0 || qx >= w || qy >= h) {
          continue;
        }
        const std::int32_t q = qy * w + qx;
        const auto qi = static_cast<std::size_t>(q);
        if (done[qi] == 0 || cuts_corner(x, y, k)) {
          continue;
        }
        const float c = f.cost[qi] + (k >= 4 ? diag : cell);
        if (c < f.cost[si]) {
          f.cost[si] = c;
          f.from[si] = q;
        }
      }
      if (f.cost[si] > budget) {
        f.cost[si] = MoveField::k_unreachable;
        continue;
      }
    }
    done[si] = 1;
    // From open ground, look back past this cell to the corner before it.
    // While climbing, go cell by cell.
    const bool climbing = f.pass[si] == 2;
    const bool from_climb = f.from[si] >= 0 && f.pass[static_cast<std::size_t>(f.from[si])] == 2;
    const std::int32_t corner = s == start ? -1 : climbing || from_climb ? s : f.from[si];
    const Pos corner_p = point_of(corner);
    const float corner_c = cost_of(corner);
    for (int k = 0; k < 8; ++k) {
      const int qx = x + k_dx[k];
      const int qy = y + k_dy[k];
      if (qx < 0 || qy < 0 || qx >= w || qy >= h) {
        continue;
      }
      const std::int32_t q = qy * w + qx;
      const auto qi = static_cast<std::size_t>(q);
      if (done[qi] != 0 || f.pass[qi] == 0 || cuts_corner(x, y, k)) {
        continue;
      }
      float c;
      std::int32_t back;
      if (f.pass[qi] == 2) {
        c = f.cost[si] + (k >= 4 ? diag : cell) * k_climb;
        back = s;
      } else {
        c = corner_c + dist(corner_p, ground_.cell_center(q));
        back = corner;
      }
      if (c < f.cost[qi] && c <= budget) {
        f.cost[qi] = c;
        f.from[qi] = back;
        push(c, q);
      }
    }
  }
  // Cells queued on a shortcut that was never confirmed are out of range.
  for (std::size_t i = 0; i < n; ++i) {
    if (done[i] == 0) {
      f.cost[i] = MoveField::k_unreachable;
    }
  }
  return f;
}

float Battle::reach_cost(const MoveField& f, Pos dest, std::int32_t& last) const {
  float best = MoveField::k_unreachable;
  last = -1;
  if (f.unit < 0 || f.cost.empty()) {
    return best;
  }
  if (walkable_line(ground_, f, f.origin, dest)) {
    return dist(f.origin, dest);
  }
  const int w = ground_.cells_w();
  const int h = ground_.cells_h();
  const int c = ground_.cell_of(dest);
  auto consider = [&](std::int32_t from, float base, Pos p) {
    const float d = base + dist(p, dest);
    if (d < best && walkable_line(ground_, f, p, dest)) {
      best = d;
      last = from;
    }
  };
  for (int dy = -1; dy <= 1; ++dy) {
    for (int dx = -1; dx <= 1; ++dx) {
      const int x = c % w + dx;
      const int y = c / w + dy;
      if (x < 0 || y < 0 || x >= w || y >= h) {
        continue;
      }
      const std::int32_t q = y * w + x;
      const auto qi = static_cast<std::size_t>(q);
      if (f.cost[qi] >= MoveField::k_unreachable) {
        continue;
      }
      consider(q, f.cost[qi], ground_.cell_center(q));
      const std::int32_t b = f.from[qi];
      if (b >= 0 && f.pass[qi] == 1) {
        consider(b, f.cost[static_cast<std::size_t>(b)], ground_.cell_center(b));
      }
    }
  }
  return best;
}

PathPlan Battle::plan_move(const MoveField& f, Pos dest) const {
  PathPlan plan;
  if (f.unit < 0 || dist(f.origin, dest) < 0.05f || !can_stand(f.unit, dest)) {
    return plan;
  }
  std::int32_t last = -1;
  const float length = reach_cost(f, dest, last);
  if (length > f.range() + 1e-3f) {
    return plan;
  }
  plan.length = length;
  plan.ap_cost = f.ap_for(length);
  plan.path.push_back(dest);
  for (std::int32_t c = last; c >= 0; c = f.from[static_cast<std::size_t>(c)]) {
    plan.path.push_back(ground_.cell_center(c));
  }
  plan.path.push_back(f.origin);
  std::reverse(plan.path.begin(), plan.path.end());
  return plan;
}

PathPlan Battle::plan_move(int unit_id, Pos dest) const {
  return plan_move(move_field(unit_id), dest);
}

std::vector<int> Battle::visible_targets(int unit_id) const {
  std::vector<int> out;
  const Unit* u = unit(unit_id);
  if (u == nullptr) {
    return out;
  }
  for (const auto& t : units_) {
    if (t.active() && hostile(u->side, t.side) &&
        dist(u->pos, t.pos) <= sight_range() &&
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

ActionError Battle::move(int unit_id, Pos dest) {
  // A unit out of action points can still walk off what is left of its stride.
  if (const auto e = check_actor(unit_id);
      e != ActionError::None &&
      !(e == ActionError::NoAp && unit(unit_id)->stride > 0.05f)) {
    return e;
  }
  return walk(unit_id, plan_move(unit_id, dest));
}

ActionError Battle::walk(int unit_id, const PathPlan& plan) {
  if (!plan.ok()) {
    return ActionError::Unreachable;
  }
  Unit& u = *mut_unit(unit_id);
  u.ap -= plan.ap_cost;
  u.stride = std::max(0.f, u.stride + static_cast<float>(plan.ap_cost) * u.mobility - plan.length);
  u.overwatch = false;
  // Walk it in short steps: anyone on overwatch fires the moment the unit
  // comes into view, wherever along the way that is.
  constexpr float k_step = 0.5f;
  std::vector<Pos> walked{plan.path.front()};
  for (std::size_t i = 1; i < plan.path.size() && u.active(); ++i) {
    const Pos a = plan.path[i - 1];
    const Pos b = plan.path[i];
    const int steps = std::max(1, static_cast<int>(std::ceil(dist(a, b) / k_step)));
    for (int k = 1; k <= steps && u.active(); ++k) {
      u.pos = k == steps ? b : a + (b - a) * (static_cast<float>(k) / static_cast<float>(steps));
      reaction_fire(u, walked);
    }
    if (walked.back() != u.pos) {
      walked.push_back(u.pos);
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

void Battle::reaction_fire(Unit& mover, std::vector<Pos>& walked) {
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
    if (walked.back() != mover.pos) {
      walked.push_back(mover.pos);
    }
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
  u.stride = 0.f;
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
  u.stride = 0.f;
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
  u.stride = 0.f;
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

ActionError Battle::throw_grenade(int unit_id, Pos at) {
  if (const auto e = check_actor(unit_id); e != ActionError::None) {
    return e;
  }
  Unit& u = *mut_unit(unit_id);
  if (u.grenades <= 0) {
    return ActionError::NoGrenades;
  }
  if (!map_.in_bounds(tile_of(at)) || dist(u.pos, at) > grenade_range()) {
    return ActionError::OutOfRange;
  }
  if (!line_of_sight(u.pos, at) && !tile_blocks_sight(map_.at(tile_of(at)).kind)) {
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
  // Loose cover inside the blast is blown apart.
  const Point c = tile_of(at);
  bool broke = false;
  for (int dy = -2; dy <= 2; ++dy) {
    for (int dx = -2; dx <= 2; ++dx) {
      const Point p{c.x + dx, c.y + dy};
      if (!map_.in_bounds(p) || !tile_destructible(map_.at(p).kind) ||
          dist(center_of(p), at) > blast_radius()) {
        continue;
      }
      map_.at(p).kind = TileKind::Rubble;
      broke = true;
      BattleEvent ce;
      ce.kind = BattleEvent::Kind::CoverDestroyed;
      ce.at = center_of(p);
      ce.unit = u.id;
      events_.push_back(ce);
    }
  }
  if (broke) {
    ground_.build(map_);
  }
  for (auto& t : units_) {
    // A vehicle is caught when the burst reaches its hull.
    if (!t.active() ||
        dist(t.pos, at) > blast_radius() + (t.is_vehicle() ? 0.4f : 0.f)) {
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
      dist(t->pos, u.pos) > treat_range()) {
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
      u.stride = 0.f;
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
      u.stride = 0.f;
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
  if (turn_ > k_last_turn && !setup_.patrol) {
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

float Battle::break_share(bool friendly_team) const {
  const ForceDesc& side =
      friendly_team == setup_.player_is_attacker ? setup_.attacker : setup_.defender;
  return 0.5f + 0.4f * std::clamp(side.morale01, 0.f, 1.f);
}

void Battle::check_morale() {
  int lost_friendly = 0;
  int lost_enemy = 0;
  for (const auto& u : units_) {
    if (!u.alive) {
      (friendly(u.side) ? lost_friendly : lost_enemy) += 1;
    }
  }
  auto breaks = [this](int lost, int start, bool friendly_team) {
    return start > 0 && static_cast<float>(lost) >=
                            break_share(friendly_team) * static_cast<float>(start);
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
  if (!routed_enemy_ && breaks(lost_enemy, start_enemy_, false)) {
    routed_enemy_ = true;
    rout(false);
  } else if (!routed_friendly_ &&
             breaks(lost_friendly, start_friendly_, true)) {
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
      if (!u.active() || dist(u.pos, center_of(cp.at)) > 3.5f) {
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
      if (u.active() && dist(u.pos, center_of(map_.control_points[i].at)) <= 3.5f) {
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
