// Tactical AI: one shared brain for allied, enemy and auto-resolved player
// units. It scores shots, grenades, heals and the places it could walk to
// (cover vs visible hostiles, shots it would get, pull toward the objective),
// then acts. The places are spots against every piece of cover in range plus
// a loose scatter over open ground.

#include "gsg/tactical/battle.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace gsg::tactical {

class BattleAi {
public:
  explicit BattleAi(Battle& b) : b_(b) {}

  void play_side() {
    const Side side = b_.active_;
    // Act in a stable order: vehicles and heavies first (they suppress).
    std::vector<int> order;
    for (const auto& u : b_.units_) {
      if (u.side == side && u.active()) {
        order.push_back(u.id);
      }
    }
    std::stable_sort(order.begin(), order.end(), [&](int a, int c) {
      return priority(b_.units_[static_cast<std::size_t>(a)]) >
             priority(b_.units_[static_cast<std::size_t>(c)]);
    });
    for (int id : order) {
      for (int guard = 0; guard < 4 && !b_.finished_; ++guard) {
        const Unit& u = b_.units_[static_cast<std::size_t>(id)];
        if (!u.active() || u.ap <= 0) {
          break;
        }
        if (!act(id)) {
          break;
        }
      }
      if (b_.finished_) {
        return;
      }
    }
  }

private:
  static int priority(const Unit& u) {
    switch (u.role) {
      case UnitRole::Vehicle: return 3;
      case UnitRole::Heavy: return 2;
      case UnitRole::Marksman: return 1;
      default: return 0;
    }
  }

  [[nodiscard]] std::vector<const Unit*> hostiles(const Unit& u) const {
    std::vector<const Unit*> out;
    for (const auto& t : b_.units_) {
      if (t.active() && hostile(u.side, t.side)) {
        out.push_back(&t);
      }
    }
    return out;
  }

  // Where this unit should head when it has nothing to shoot.
  [[nodiscard]] Pos goal_for(const Unit& u) const {
    const bool attacking = friendly(u.side) == b_.setup_.player_is_attacker;
    const auto state = b_.control_state();
    const int my_team = friendly(u.side) ? 1 : -1;
    Pos best = u.pos;
    float best_d = std::numeric_limits<float>::max();
    for (std::size_t i = 0; i < b_.map_.control_points.size(); ++i) {
      const Pos p = center_of(b_.map_.control_points[i].at);
      // Attackers go for points they don't hold; defenders hold the nearest.
      const float d = dist(u.pos, p) +
                      (attacking && state[i] == my_team ? 8.f : 0.f);
      if (d < best_d) {
        best_d = d;
        best = p;
      }
    }
    if (best == u.pos) {
      // Nothing to take: close on the nearest hostile.
      for (const Unit* t : hostiles(u)) {
        const float d = dist(u.pos, t->pos);
        if (d < best_d) {
          best_d = d;
          best = t->pos;
        }
      }
    }
    return best;
  }

  struct ShotPick {
    int target = -1;
    float value = 0.f;
    int chance = 0;
  };

  [[nodiscard]] ShotPick best_shot_from(const Unit& u, Pos from) const {
    ShotPick pick;
    float unused = 0.f;
    survey(u, from, hostiles(u), pick, unused);
    return pick;
  }

  // Best shot from a spot, and how badly the hostiles in view could hit back
  // there. One pass, since both need the same sight lines.
  void survey(const Unit& u, Pos from, const std::vector<const Unit*>& targets, ShotPick& pick,
              float& exposed) const {
    for (const Unit* t : targets) {
      const HitChance h = b_.hit_chance_from(u.id, from, t->id);
      if (!h.visible) {
        continue;
      }
      const Cover c = u.is_vehicle() ? Cover::None : b_.cover_against(from, t->pos);
      exposed += c == Cover::Full ? 0.25f : c == Cover::Half ? 0.8f : 2.2f;
      const float avg = 0.5f * static_cast<float>(u.weapon.damage_min +
                                                  u.weapon.damage_max) +
                        (t->is_vehicle() ? static_cast<float>(
                                               u.weapon.vehicle_damage_bonus)
                                         : 0.f) -
                        static_cast<float>(t->armor);
      float value = static_cast<float>(h.percent) / 100.f * std::max(1.f, avg);
      if (avg >= static_cast<float>(t->hp)) {
        value *= 1.8f;  // likely kill
      }
      if (t->overwatch) {
        value *= 1.15f;
      }
      if (value > pick.value) {
        pick = {t->id, value, h.percent};
      }
    }
  }

  [[nodiscard]] bool try_heal(int id) {
    const Unit& u = b_.units_[static_cast<std::size_t>(id)];
    if (u.medkits <= 0) {
      return false;
    }
    for (const auto& t : b_.units_) {
      if (t.active() && !hostile(u.side, t.side) && !t.is_vehicle() &&
          t.hp * 2 <= t.max_hp &&
          dist(t.pos, u.pos) <= b_.treat_range()) {
        return b_.use_medkit(id, t.id) == ActionError::None;
      }
    }
    return false;
  }

  [[nodiscard]] bool try_grenade(int id) {
    const Unit& u = b_.units_[static_cast<std::size_t>(id)];
    if (u.grenades <= 0) {
      return false;
    }
    Pos best{-1.f, -1.f};
    float best_value = 0.f;
    for (const Unit* t : hostiles(u)) {
      if (dist(u.pos, t->pos) > b_.grenade_range() ||
          !b_.line_of_sight(u.pos, t->pos)) {
        continue;
      }
      float value = 0.f;
      bool friend_hit = false;
      for (const auto& o : b_.units_) {
        if (!o.active() || dist(o.pos, t->pos) > b_.blast_radius()) {
          continue;
        }
        if (hostile(u.side, o.side)) {
          value += 1.f + (b_.best_cover_at(o.pos) != Cover::None ? 0.5f : 0.f);
        } else {
          friend_hit = true;
        }
      }
      if (!friend_hit && value > best_value) {
        best_value = value;
        best = t->pos;
      }
    }
    if (best.x >= 0.f && best_value >= 2.f) {
      return b_.throw_grenade(id, best) == ActionError::None;
    }
    return false;
  }

  // One decision. Returns false when the unit is done.
  bool act(int id) {
    const Unit& u = b_.units_[static_cast<std::size_t>(id)];
    if (u.ammo <= 0) {
      return b_.reload(id) == ActionError::None;
    }
    if (try_heal(id)) {
      return true;
    }
    ShotPick here;
    float exposed = 0.f;
    survey(u, u.pos, hostiles(u), here, exposed);
    if (try_grenade(id)) {
      return true;
    }
    const bool flanked_now = exposed >= 2.f;
    // Good shot and not badly exposed: take it.
    if (here.target >= 0 && (here.chance >= 60 || (u.ap == 1 && here.chance >= 30) ||
                             (!flanked_now && here.chance >= 45))) {
      return b_.fire(id, here.target) == ActionError::None;
    }
    if (u.ap >= 1) {
      if (move_to_best(id)) {
        return true;
      }
    }
    // Could not improve position: shoot, suppress or watch.
    const Unit& v = b_.units_[static_cast<std::size_t>(id)];
    const ShotPick now = best_shot_from(v, v.pos);
    if (now.target >= 0 && now.chance >= 25) {
      return b_.fire(id, now.target) == ActionError::None;
    }
    if (now.target >= 0 && v.role == UnitRole::Heavy && v.ammo >= 2) {
      return b_.suppress(id, now.target) == ActionError::None;
    }
    (void)b_.set_overwatch(id);
    return false;
  }

  bool move_to_best(int id) {
    const Unit& u = b_.units_[static_cast<std::size_t>(id)];
    const MoveField field = b_.move_field(id);
    const std::vector<const Unit*> enemies = hostiles(u);
    const Pos goal = goal_for(u);
    const float here_goal = dist(u.pos, goal);
    ShotPick here;
    float exposed = 0.f;
    survey(u, u.pos, enemies, here, exposed);
    const bool engaged = here.target >= 0;
    float best_score = score_spot(u, u.pos, goal, 0, enemies) + 0.5f;
    Pos best = u.pos;
    Pos dash = u.pos;
    float dash_d = here_goal;
    for (const Pos p : spots(u, field)) {
      // Going by way of the middle of its cell is never shorter than the
      // real walk, so a spot that passes here can be reached.
      const int cell = b_.ground_.cell_of(p);
      const float length = field.cost[static_cast<std::size_t>(cell)] +
                           dist(b_.ground_.cell_center(cell), p);
      if (length > field.range() || !b_.can_stand(id, p)) {
        continue;
      }
      const int cost = field.ap_for(length);
      const float d = dist(p, goal) - 0.4f * static_cast<float>(static_cast<int>(b_.best_cover_at(p)));
      if (d < dash_d) {
        dash_d = d;
        dash = p;
      }
      // Keep an action for shooting once in contact.
      if (engaged && cost >= u.ap) {
        continue;
      }
      const float s = score_spot(u, p, goal, cost, enemies);
      if (s > best_score) {
        best_score = s;
        best = p;
      }
    }
    if (best != u.pos) {
      return b_.walk(id, b_.plan_move(field, best)) == ActionError::None;
    }
    // Out of contact and nothing better: dash toward the goal.
    if (!engaged && here_goal > 2.f && dash != u.pos) {
      return b_.walk(id, b_.plan_move(field, dash)) == ActionError::None;
    }
    return false;
  }

  // Places worth walking to: against cover, and one spot per square of open
  // ground, shifted about so nobody lines up.
  [[nodiscard]] std::vector<Pos> spots(const Unit& u, const MoveField& field) const {
    std::vector<Pos> out;
    const float range = field.range();
    auto in_range = [&](Pos p) {
      return dist(p, u.pos) <= range &&
             field.cost[static_cast<std::size_t>(b_.ground_.cell_of(p))] < MoveField::k_unreachable;
    };
    if (!u.is_vehicle()) {
      for (const Pos p : b_.ground_.cover_spots()) {
        if (in_range(p)) {
          out.push_back(p);
        }
      }
    }
    for (int y = 0; y < b_.map_.height; ++y) {
      for (int x = 0; x < b_.map_.width; ++x) {
        const std::uint32_t k = static_cast<std::uint32_t>(x * 73856093) ^
                                static_cast<std::uint32_t>(y * 19349663);
        const Pos p{static_cast<float>(x) + 0.25f + 0.5f * static_cast<float>(k % 17u) / 16.f,
                    static_cast<float>(y) + 0.25f + 0.5f * static_cast<float>((k >> 5) % 17u) / 16.f};
        if (in_range(p)) {
          out.push_back(p);
        }
      }
    }
    return out;
  }

  [[nodiscard]] float score_spot(const Unit& u, Pos p, Pos goal, int cost,
                                 const std::vector<const Unit*>& enemies) const {
    ShotPick shot;
    float exposed = 0.f;
    survey(u, p, enemies, shot, exposed);
    const float offense = shot.value * 6.f;
    const float expo = exposed * 5.f;
    const float approach = -dist(p, goal) * 0.8f;
    const float cover = static_cast<float>(static_cast<int>(b_.best_cover_at(p))) * 1.5f;
    const float travel = -static_cast<float>(cost) * 0.6f;
    return offense - expo + approach + cover + travel;
  }

  Battle& b_;
};

void Battle::run_ai_turn() {
  if (finished_) {
    return;
  }
  BattleAi ai{*this};
  ai.play_side();
  check_morale();
  check_end();
  if (!finished_) {
    end_turn();
  }
}

void Battle::auto_resolve_remaining(int max_turns) {
  const int stop_turn = turn_ + max_turns;
  while (!finished_ && turn_ < stop_turn) {
    run_ai_turn();
  }
  if (!finished_) {
    const float t = territory_secured01();
    finish(t >= 0.67f   ? Outcome::AttackerWon
           : t <= 0.34f ? Outcome::DefenderWon
                        : Outcome::Inconclusive);
  }
}

}  // namespace gsg::tactical
