#pragma once

// Tactical battle rules: grid, cover, line of sight, action points, actions,
// reaction fire and turn order. No rendering. Deterministic from the setup.

#include "gsg/tactical/engagement.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace gsg::tactical {

struct Point {
  int x = 0;
  int y = 0;
  friend bool operator==(Point a, Point b) noexcept {
    return a.x == b.x && a.y == b.y;
  }
  friend bool operator!=(Point a, Point b) noexcept { return !(a == b); }
};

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

enum class Cover : std::uint8_t { None = 0, Half = 1, Full = 2 };

/// What stands on a tile. Obstacles give cover to units next to them.
enum class TileKind : std::uint8_t {
  Ground,
  Road,
  Rubble,      ///< walkable, from destroyed cover
  Building,    ///< blocks movement and sight; full cover
  Wall,        ///< compound wall; blocks sight; full cover
  LowWall,     ///< half cover, does not block sight
  Sandbags,    ///< half cover; grenades destroy it
  Crate,       ///< half cover; grenades destroy it
  Barrels,     ///< half cover; grenades destroy it
  Container,   ///< shipping container: full cover, blocks sight
  Barrier,     ///< concrete jersey barrier: half cover
  Wreck,       ///< burnt-out car: half cover
  Tree,        ///< palm or tree: half cover
  Rock,        ///< full cover, blocks sight
  Water,       ///< impassable, no cover
};

/// Desert-type biomes (technicals and wheeled APCs rather than tracked IFVs).
[[nodiscard]] bool arid_terrain(Terrain t) noexcept;

[[nodiscard]] bool tile_walkable(TileKind kind) noexcept;
[[nodiscard]] bool tile_blocks_sight(TileKind kind) noexcept;
[[nodiscard]] Cover tile_cover(TileKind kind) noexcept;
[[nodiscard]] bool tile_destructible(TileKind kind) noexcept;

struct Tile {
  TileKind kind = TileKind::Ground;
  std::uint8_t height = 0;   ///< building floors (visual), 0 otherwise
  std::uint8_t variant = 0;  ///< visual variety
  std::int16_t building = -1;  ///< index into BattleMap::buildings
};

/// A rectangular building footprint (for the renderer).
struct BuildingInfo {
  int x = 0, y = 0, w = 1, h = 1;
  int floors = 1;
  std::uint8_t style = 0;
};

/// A sector objective; held by whoever stands near it unopposed.
struct ControlPoint {
  Point at;
  std::string name;
};

struct BattleMap {
  int width = 0;
  int height = 0;
  Terrain terrain = Terrain::Urban;
  std::vector<Tile> tiles;
  std::vector<BuildingInfo> buildings;
  std::vector<ControlPoint> control_points;
  /// Decoration only (no rules effect): palms, scrub, debris. Tile coords
  /// scaled by 4 (sub-tile placement), kind in `type`.
  struct Decor {
    int x4 = 0, y4 = 0;
    std::uint8_t type = 0;
    std::uint8_t variant = 0;
  };
  std::vector<Decor> decor;

  [[nodiscard]] bool in_bounds(Point p) const noexcept {
    return p.x >= 0 && p.y >= 0 && p.x < width && p.y < height;
  }
  [[nodiscard]] const Tile& at(Point p) const { return tiles[idx(p)]; }
  [[nodiscard]] Tile& at(Point p) { return tiles[idx(p)]; }
  [[nodiscard]] std::size_t idx(Point p) const noexcept {
    return static_cast<std::size_t>(p.y * width + p.x);
  }
};

/// Build the battlefield for a terrain family. Deterministic from `seed`.
[[nodiscard]] BattleMap generate_map(Terrain terrain, std::uint64_t seed,
                                     int width = 24, int height = 24);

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
  int optimal_range = 8;  ///< tiles; aim falls off beyond it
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
  Point pos;
  int hp = 7;
  int max_hp = 7;
  int ap = 2;
  int ammo = 4;
  int aim = 65;
  int mobility = 6;     ///< tiles per AP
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
  std::vector<Point> path;  ///< Move: tiles walked (first = start)
  Point at;                 ///< Grenade / CoverDestroyed tile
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

struct PathPlan {
  std::vector<Point> path;  ///< includes start; empty if unreachable
  int ap_cost = 0;          ///< 1 or 2 (or 0 if unreachable)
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
  [[nodiscard]] const std::vector<Unit>& units() const noexcept { return units_; }
  [[nodiscard]] const Unit* unit(int id) const noexcept;
  [[nodiscard]] const Unit* unit_at(Point p) const noexcept;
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

  // --- queries -------------------------------------------------------------
  [[nodiscard]] bool line_of_sight(Point from, Point to) const;
  /// Cover a unit at `defender` gets against fire from `attacker`.
  [[nodiscard]] Cover cover_against(Point defender, Point attacker) const;
  /// Best cover a tile offers from any direction (for the move preview).
  [[nodiscard]] Cover best_cover_at(Point p) const;
  [[nodiscard]] HitChance hit_chance(int attacker, int target) const;
  [[nodiscard]] HitChance hit_chance_from(int attacker, Point from,
                                          int target) const;
  [[nodiscard]] PathPlan plan_move(int unit, Point dest) const;
  /// AP cost (1 or 2) to reach each tile, 0 = not reachable. Row-major.
  [[nodiscard]] std::vector<std::uint8_t> reachable(int unit) const;
  [[nodiscard]] std::vector<int> visible_targets(int unit) const;
  [[nodiscard]] int sight_range() const noexcept { return 20; }
  [[nodiscard]] int grenade_range() const noexcept { return 8; }

  // --- actions (current side's units only) ----------------------------------
  ActionError move(int unit, Point dest);
  ActionError fire(int unit, int target);
  ActionError set_overwatch(int unit);
  ActionError suppress(int unit, int target);
  ActionError throw_grenade(int unit, Point at);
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
  void reaction_fire(Unit& mover, std::vector<Point>& walked);
  void start_side_turn();
  void check_morale();
  void check_end();
  void finish(Outcome outcome);
  [[nodiscard]] bool side_has_units(Side s) const;
  [[nodiscard]] bool team_alive(bool friendly_team) const;
  [[nodiscard]] std::vector<std::uint16_t> distance_field(const Unit& u) const;

  EngagementSetup setup_;
  BattleMap map_;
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
