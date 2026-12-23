#pragma once

// Tactical battle rules: movement, cover, line of sight, action points,
// actions, reaction fire and turn order. No rendering. Deterministic from the
// setup. Battles are turn based, but there is no movement grid: a unit has a
// distance it can cover each turn and spends it going anywhere it can walk.

#include "gsg/tactical/engagement.hpp"
#include "gsg/tactical/ground.hpp"
#include "gsg/tactical/map.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace gsg::tactical {

/// Small deterministic generator (splitmix64). Same stream on every platform.
class Rng {
public:
  explicit Rng(std::uint64_t seed = 1) noexcept : state_(seed) {}
  [[nodiscard]] std::uint64_t next() noexcept;
  /// Uniform integer in [lo, hi].
  [[nodiscard]] int range(int lo, int hi) noexcept;
  /// Uniform float in [0, 1).
  [[nodiscard]] float unit() noexcept;
  /// True with `percent` / 100 probability.
  [[nodiscard]] bool roll(int percent) noexcept;

private:
  std::uint64_t state_;
};

/// Who controls a unit. Player and Allied are one team (friendly).
enum class Side : std::uint8_t { Player, Allied, Enemy };
[[nodiscard]] inline bool friendly(Side s) noexcept { return s != Side::Enemy; }
[[nodiscard]] inline bool hostile(Side a, Side b) noexcept {
  return friendly(a) != friendly(b);
}

struct Weapon {
  const char* name = "RIFLE";
  int damage_min = 3;
  int damage_max = 5;
  int optimal_range = 8;  ///< aim falls off beyond it
  int magazine = 4;       ///< shots per reload
  int aim_bonus = 0;
  int vehicle_damage_bonus = 0;
};

[[nodiscard]] Weapon weapon_for(UnitRole role, bool militia) noexcept;

struct Unit {
  int id = 0;
  Side side = Side::Player;
  UnitRole role = UnitRole::Rifleman;
  std::string name;     ///< "CPL. COULIBALY"
  std::string group;    ///< allied/enemy group label, "" for the lead squad
  int number = 0;       ///< roster slot 1..n for the lead squad
  Pos pos;
  int hp = 7;
  int max_hp = 7;
  int ap = 2;
  int ammo = 4;
  int aim = 65;
  float mobility = 6.f;  ///< distance covered per AP
  /// Distance left from action points already spent moving. A short walk
  /// does not burn the whole action: the rest can be used later this turn.
  float stride = 0.f;
  int armor = 0;        ///< subtracted from each hit
  int grenades = 1;
  int medkits = 0;
  bool militia = false;
  bool overwatch = false;
  int suppressed_by = -1;  ///< unit id suppressing this one, or -1
  bool alive = true;
  bool routed = false;
  int kills = 0;
  float experience01 = 0.f;  ///< lead-squad members: carried experience
  Weapon weapon;

  [[nodiscard]] bool active() const noexcept { return alive && !routed; }
  [[nodiscard]] bool is_vehicle() const noexcept {
    return role == UnitRole::Vehicle;
  }
  [[nodiscard]] float radius() const noexcept {
    return is_vehicle() ? k_vehicle_radius : k_infantry_radius;
  }
};

/// Things that happened, in order, for the screen to animate and log.
struct BattleEvent {
  enum class Kind : std::uint8_t {
    TurnStart,
    Move,
    Shot,
    Grenade,
    Heal,
    Reload,
    Overwatch,
    Suppress,
    Routed,
    CoverDestroyed,
    BattleOver,
  };
  Kind kind = Kind::Move;
  int unit = -1;
  int target = -1;
  Side side = Side::Player;
  std::vector<Pos> path;    ///< Move: the way walked (first = start)
  Pos at;                   ///< Grenade / CoverDestroyed position
  bool hit = false;
  bool crit = false;
  bool killed = false;
  bool reaction = false;    ///< overwatch / suppression reaction shot
  int damage = 0;
  int chance = 0;           ///< hit chance rolled against
  std::string text;         ///< one-line log text
};

/// Hit chance and why, for the targeting preview.
struct HitChance {
  int percent = 0;
  int base_aim = 0;
  int range_mod = 0;
  int cover_mod = 0;
  int height_mod = 0;
  int suppression_mod = 0;
  int crit_percent = 0;
  Cover cover = Cover::None;
  bool flanked = false;
  bool visible = false;
};

/// How far everything is on foot (or on tracks) for one unit right now:
/// walking distance to each fine cell of the ground, any angle, around
/// obstacles and other units.
struct MoveField {
  static constexpr float k_unreachable = 1e9f;
  int unit = -1;
  Pos origin;
  float stride = 0.f;    ///< distance left before another AP is needed
  float per_ap = 6.f;
  int ap = 0;
  std::vector<float> cost;          ///< per cell; k_unreachable if out of range
  std::vector<std::int32_t> from;   ///< previous corner (cell), -1 = origin
  std::vector<std::uint8_t> pass;   ///< 0 blocked, 1 open, 2 climbing over cover
  std::vector<float> room;          ///< space to spare around a body there, < 0 = none
  float need = 0.f;                 ///< clearance the unit walks with
  struct Blocker {
    Pos at;
    float radius = 0.f;
  };
  std::vector<Blocker> blockers;    ///< units it has to walk around

  /// Furthest the unit can go this turn.
  [[nodiscard]] float range() const noexcept {
    return stride + per_ap * static_cast<float>(ap);
  }
  /// Furthest it can go and still act afterwards (0 when it can't).
  [[nodiscard]] float action_range() const noexcept {
    return ap > 0 ? stride + per_ap * static_cast<float>(ap - 1) : 0.f;
  }
  /// Action points a walk of `length` takes on top of the stride left.
  [[nodiscard]] int ap_for(float length) const noexcept;
};

struct PathPlan {
  std::vector<Pos> path;   ///< corners from start to end; empty if unreachable
  float length = 0.f;      ///< distance spent (climbing costs extra)
  int ap_cost = 0;         ///< 0 if it fits in the stride left
  [[nodiscard]] bool ok() const noexcept { return path.size() >= 2; }
};

enum class ActionError : std::uint8_t {
  None,
  NotYourTurn,
  NoAp,
  NoAmmo,
  OutOfRange,
  NoLineOfSight,
  InvalidTarget,
  Unreachable,
  NoGrenades,
  NoMedkits,
  FullAmmo,
  BattleOver,
};

[[nodiscard]] const char* action_error_text(ActionError error) noexcept;

class Battle {
public:
  explicit Battle(const EngagementSetup& setup);

  // --- state ---------------------------------------------------------------
  [[nodiscard]] const EngagementSetup& setup() const noexcept { return setup_; }
  [[nodiscard]] const BattleMap& map() const noexcept { return map_; }
  [[nodiscard]] const Ground& ground() const noexcept { return ground_; }
  [[nodiscard]] const std::vector<Unit>& units() const noexcept { return units_; }
  [[nodiscard]] const Unit* unit(int id) const noexcept;
  /// Whoever stands on `p`, if anyone.
  [[nodiscard]] const Unit* unit_at(Pos p) const noexcept;
  [[nodiscard]] Side active_side() const noexcept { return active_; }
  [[nodiscard]] int turn() const noexcept { return turn_; }
  [[nodiscard]] bool finished() const noexcept { return finished_; }
  [[nodiscard]] const std::vector<BattleEvent>& events() const noexcept {
    return events_;
  }
  /// Squad of the player (lead squad, roster order).
  [[nodiscard]] std::vector<int> player_squad() const;
  [[nodiscard]] Side player_force_side() const noexcept { return Side::Player; }
  /// Holder of each control point now: +1 player team, -1 enemy, 0 contested
  /// or empty.
  [[nodiscard]] std::vector<int> control_state() const;
  /// Share of control points the attacker holds (counts contested as half).
  [[nodiscard]] float territory_secured01() const;
  /// A side runs once it has lost this share of the units it came with.
  [[nodiscard]] float break_share(bool friendly_team) const;
  /// After this turn the fight ends by who holds the control points.
  static constexpr int k_last_turn = 20;

  // --- queries -------------------------------------------------------------
  [[nodiscard]] bool line_of_sight(Pos from, Pos to) const {
    return ground_.line_of_sight(from, to);
  }
  /// Cover a unit at `defender` gets against fire from `attacker`.
  [[nodiscard]] Cover cover_against(Pos defender, Pos attacker) const {
    return ground_.cover_against(defender, attacker);
  }
  /// Best cover a spot offers from any direction (for the move preview).
  [[nodiscard]] Cover best_cover_at(Pos p) const { return ground_.best_cover_at(p); }
  [[nodiscard]] HitChance hit_chance(int attacker, int target) const;
  [[nodiscard]] HitChance hit_chance_from(int attacker, Pos from, int target) const;
  /// Everywhere the unit can walk this turn.
  [[nodiscard]] MoveField move_field(int unit) const;
  /// Room for the unit to stop at `p`: clear of obstacles and other units.
  [[nodiscard]] bool can_stand(int unit, Pos p) const;
  /// Shortest way to `dest`, straight wherever the ground allows.
  [[nodiscard]] PathPlan plan_move(const MoveField& field, Pos dest) const;
  [[nodiscard]] PathPlan plan_move(int unit, Pos dest) const;
  [[nodiscard]] std::vector<int> visible_targets(int unit) const;
  [[nodiscard]] float sight_range() const noexcept { return 20.f; }
  [[nodiscard]] float grenade_range() const noexcept { return 8.f; }
  /// Everyone within this distance of the burst is hit.
  [[nodiscard]] float blast_radius() const noexcept { return 1.6f; }
  /// How close a medic has to be.
  [[nodiscard]] float treat_range() const noexcept { return 1.5f; }

  // --- actions (current side's units only) ----------------------------------
  ActionError move(int unit, Pos dest);
  ActionError fire(int unit, int target);
  ActionError set_overwatch(int unit);
  ActionError suppress(int unit, int target);
  ActionError throw_grenade(int unit, Pos at);
  ActionError use_medkit(int unit, int target);
  ActionError reload(int unit);
  /// End the current side's turn; advances to the next side with units.
  void end_turn();

  /// Let the AI play the current side's whole turn (and end it).
  void run_ai_turn();
  /// Run every side with AI until the battle ends or `max_turns` pass.
  void auto_resolve_remaining(int max_turns = 24);

  /// The player orders a withdrawal: the friendly team routs and the battle
  /// ends as a loss for the player's side.
  void retreat_player();

  /// Result scaled from the battlefield to the whole companies.
  [[nodiscard]] EngagementResult result(bool played_manually) const;

  /// Clear the event log (the screen calls this after consuming events).
  void clear_events() { events_.clear(); }

private:
  friend class BattleAi;

  void spawn_forces();
  void add_unit(Unit u);
  [[nodiscard]] Unit* mut_unit(int id) noexcept;
  [[nodiscard]] ActionError check_actor(int unit) const;
  void resolve_shot(Unit& shooter, Unit& target, bool reaction,
                    int aim_penalty, BattleEvent::Kind kind);
  void apply_damage(Unit& shooter, Unit& target, int damage,
                    BattleEvent& ev);
  /// Carry out a planned move.
  ActionError walk(int unit, const PathPlan& plan);
  void reaction_fire(Unit& mover, std::vector<Pos>& walked);
  void start_side_turn();
  void check_morale();
  void check_end();
  void finish(Outcome outcome);
  [[nodiscard]] bool side_has_units(Side s) const;
  [[nodiscard]] bool team_alive(bool friendly_team) const;
  /// Distance to `dest` and the cell its last leg starts from.
  [[nodiscard]] float reach_cost(const MoveField& field, Pos dest, std::int32_t& last) const;

  EngagementSetup setup_;
  BattleMap map_;
  Ground ground_;
  std::vector<Unit> units_;
  std::vector<BattleEvent> events_;
  Rng rng_;
  Side active_ = Side::Player;
  int turn_ = 1;
  bool finished_ = false;
  Outcome outcome_ = Outcome::Inconclusive;
  int start_friendly_ = 0;
  int start_enemy_ = 0;
  bool routed_friendly_ = false;
  bool routed_enemy_ = false;
  /// Destructible tiles on the map at the start (for the damage share).
  int start_destructible_ = 0;
  int start_rubble_ = 0;
};

}  // namespace gsg::tactical
