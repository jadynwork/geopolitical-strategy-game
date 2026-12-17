// Tactical AI: one shared brain for allied, enemy and auto-resolved player
// units. It scores shots, grenades, heals and every reachable tile (cover vs
// visible hostiles, shots it would get, pull toward the objective), then acts.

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
  [[nodiscard]] Point goal_for(const Unit& u) const {
    const bool attacking = friendly(u.side) == b_.setup_.player_is_attacker;
    const auto state = b_.control_state();
    const int my_team = friendly(u.side) ? 1 : -1;
    Point best = u.pos;
    float best_d = std::numeric_limits<float>::max();
    for (std::size_t i = 0; i < b_.map_.control_points.size(); ++i) {
      const Point p = b_.map_.control_points[i].at;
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

  static float dist(Point a, Point c) {
    const float dx = static_cast<float>(a.x - c.x);
    const float dy = static_cast<float>(a.y - c.y);
    return std::sqrt(dx * dx + dy * dy);
  }

  struct ShotPick {
    int target = -1;
    float value = 0.f;
    int chance = 0;
  };

  [[nodiscard]] ShotPick best_shot_from(const Unit& u, Point from) const {
    ShotPick pick;
    for (const Unit* t : hostiles(u)) {
      const HitChance h = b_.hit_chance_from(u.id, from, t->id);
      if (!h.visible) {
        continue;
      }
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
    return pick;
  }

  // Exposure of a tile: how badly visible hostiles could hit us there.
  [[nodiscard]] float exposure(const Unit& u, Point at) const {
    float e = 0.f;
    for (const Unit* t : hostiles(u)) {
      if (dist(at, t->pos) > static_cast<float>(b_.sight_range()) ||
          !b_.line_of_sight(t->pos, at)) {
        continue;
      }
      const Cover c = u.is_vehicle() ? Cover::None : b_.cover_against(at, t->pos);
      e += c == Cover::Full ? 0.25f : c == Cover::Half ? 0.8f : 2.2f;
    }
    return e;
  }

  [[nodiscard]] bool try_heal(int id) {
    const Unit& u = b_.units_[static_cast<std::size_t>(id)];
    if (u.medkits <= 0) {
      return false;
    }
    for (const auto& t : b_.units_) {
      if (t.active() && !hostile(u.side, t.side) && !t.is_vehicle() &&
          t.hp * 2 <= t.max_hp &&
          std::max(std::abs(t.pos.x - u.pos.x), std::abs(t.pos.y - u.pos.y)) <= 1) {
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
    Point best{-1, -1};
    float best_value = 0.f;
    for (const Unit* t : hostiles(u)) {
      if (dist(u.pos, t->pos) > static_cast<float>(b_.grenade_range()) ||
          !b_.line_of_sight(u.pos, t->pos)) {
        continue;
      }
      float value = 0.f;
      bool friend_hit = false;
      for (const auto& o : b_.units_) {
        if (!o.active() || std::abs(o.pos.x - t->pos.x) > 1 ||
            std::abs(o.pos.y - t->pos.y) > 1) {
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
    if (best.x >= 0 && best_value >= 2.f) {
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
    const ShotPick here = best_shot_from(u, u.pos);
    if (try_grenade(id)) {
      return true;
    }
    const bool flanked_now = exposure(u, u.pos) >= 2.f;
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
    const auto reach = b_.reachable(id);
    const Point goal = goal_for(u);
    const float here_goal = dist(u.pos, goal);
    const bool engaged = best_shot_from(u, u.pos).target >= 0;
    float best_score = score_tile(u, u.pos, goal, 0) + 0.5f;
    Point best = u.pos;
    for (std::size_t i = 0; i < reach.size(); ++i) {
      const int cost = reach[i];
      if (cost == 0) {
        continue;
      }
      // Keep an action for shooting once in contact.
      if (engaged && cost >= u.ap) {
        continue;
      }
      const Point p{static_cast<int>(i) % b_.map_.width,
                    static_cast<int>(i) / b_.map_.width};
      const float s = score_tile(u, p, goal, cost);
      if (s > best_score) {
        best_score = s;
        best = p;
      }
    }
    if (best == u.pos) {
      // Out of contact and nothing better: dash toward the goal.
      if (!engaged && here_goal > 2.f) {
        Point dash = u.pos;
        float dash_d = here_goal;
        for (std::size_t i = 0; i < reach.size(); ++i) {
          if (reach[i] == 0) {
            continue;
          }
          const Point p{static_cast<int>(i) % b_.map_.width,
                        static_cast<int>(i) / b_.map_.width};
          const float d = dist(p, goal) - 0.4f * static_cast<float>(
                                                    static_cast<int>(b_.best_cover_at(p)));
          if (d < dash_d) {
            dash_d = d;
            dash = p;
          }
        }
        if (dash != u.pos) {
          return b_.move(id, dash) == ActionError::None;
        }
      }
      return false;
    }
    return b_.move(id, best) == ActionError::None;
  }

  [[nodiscard]] float score_tile(const Unit& u, Point p, Point goal,
                                 int cost) const {
    const ShotPick shot = best_shot_from(u, p);
    const float offense = shot.value * 6.f;
    const float expo = exposure(u, p) * 5.f;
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
