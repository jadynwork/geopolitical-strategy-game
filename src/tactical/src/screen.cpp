#include "gsg/tactical/screen.hpp"

#include "gsg/tactical/battle.hpp"
#include "battle_hud.hpp"
#include "hud.hpp"
#include "models.hpp"
#include "reach_outline.hpp"
#include "scene.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <deque>
#include <string>
#include <vector>

namespace gsg::tactical {

using gfx::Col;
using gfx::Mesh;
using gfx::V3;
using gfx::Xf;
using hud::RectI;
using gsg::draw::Image;
using gsg::draw::Rgba;
namespace tone = hud::tone;

namespace {

constexpr float k_pi = 3.14159265f;
constexpr float k_zoom_levels[] = {64.f, 84.f, 104.f, 124.f, 142.f, 164.f};

enum class Mode : std::uint8_t { Move, Fire, Suppress, Grenade, Medkit };

enum class Action : std::uint8_t {
  Move,
  Fire,
  Overwatch,
  Suppress,
  Grenade,
  Medkit,
  Reload,
  EndTurn,
  Count
};

struct ActionFace {
  const char* label;
  char key;
  hud::Icon icon;
};

/// How each order looks on the bar; also the keys that give it.
constexpr ActionFace k_action_faces[static_cast<int>(Action::Count)] = {
    {"Move", 'M', hud::Icon::Arrow},      {"Shoot", 'F', hud::Icon::Crosshair},
    {"Watch", 'W', hud::Icon::Eye},       {"Pin down", 'P', hud::Icon::Burst},
    {"Grenade", 'G', hud::Icon::Grenade}, {"Heal", 'H', hud::Icon::Medkit},
    {"Reload", 'R', hud::Icon::Reload},   {"End turn", '\r', hud::Icon::Skip},
};

const char* role_text(const Unit& u) {
  switch (u.role) {
    case UnitRole::Lead: return "squad leader";
    case UnitRole::Rifleman: return "rifleman";
    case UnitRole::Heavy: return "machine gunner";
    case UnitRole::Medic: return "medic";
    case UnitRole::Marksman: return "marksman";
    case UnitRole::Assault: return "assault soldier";
    case UnitRole::AntiTank: return "anti-tank soldier";
    case UnitRole::Vehicle: return u.armor >= 3 ? "tank" : u.militia ? "gun truck" : "armored vehicle";
  }
  return "";
}

std::string counted(int n, const char* one) {
  return std::to_string(n) + " " + one + (n == 1 ? "" : "s");
}

Rgba with_alpha(Rgba c, int a) {
  c.a = static_cast<std::uint8_t>(std::clamp(a, 0, 255));
  return c;
}

/// Battlefield position on the ground plane of the 3D view.
V3 world(Pos p, float y = 0.f) { return {p.x, y, p.y}; }

void ground_ring(Mesh& m, V3 c, float r, float w, Col col, int segs = 40) {
  for (int i = 0; i < segs; ++i) {
    const float a0 = 2.f * k_pi * static_cast<float>(i) / static_cast<float>(segs);
    const float a1 = 2.f * k_pi * static_cast<float>(i + 1) / static_cast<float>(segs);
    const V3 d0{std::cos(a0), 0.f, std::sin(a0)};
    const V3 d1{std::cos(a1), 0.f, std::sin(a1)};
    const V3 i0 = c + d0 * (r - w);
    const V3 o0 = c + d0 * (r + w);
    const V3 i1 = c + d1 * (r - w);
    const V3 o1 = c + d1 * (r + w);
    m.tri(i0, o0, o1, col, gfx::Mat::Flat);
    m.tri(i0, o1, i1, col, gfx::Mat::Flat);
  }
}

void ground_disc(Mesh& m, V3 c, float r, Col col, int segs = 40) {
  for (int i = 0; i < segs; ++i) {
    const float a0 = 2.f * k_pi * static_cast<float>(i) / static_cast<float>(segs);
    const float a1 = 2.f * k_pi * static_cast<float>(i + 1) / static_cast<float>(segs);
    m.tri(c, c + V3{std::cos(a0) * r, 0.f, std::sin(a0) * r},
          c + V3{std::cos(a1) * r, 0.f, std::sin(a1) * r}, col, gfx::Mat::Flat);
  }
}

/// A walked path with its corners rounded off, for drawing.
std::vector<V3> rounded_path(const std::vector<Pos>& path, float y) {
  std::vector<V3> out;
  for (std::size_t i = 0; i < path.size(); ++i) {
    const V3 p = world(path[i], y);
    if (i == 0 || i + 1 == path.size()) {
      out.push_back(p);
      continue;
    }
    const V3 a = world(path[i - 1], y);
    const V3 b = world(path[i + 1], y);
    const float cut = std::min({0.45f, gfx::length(p - a) * 0.5f, gfx::length(b - p) * 0.5f});
    const V3 in = p + gfx::normalize(a - p) * cut;
    const V3 to = p + gfx::normalize(b - p) * cut;
    for (int k = 0; k <= 5; ++k) {
      const float t = static_cast<float>(k) / 5.f;
      out.push_back(gfx::lerp(gfx::lerp(in, p, t), gfx::lerp(p, to, t), t));
    }
  }
  return out;
}

void ground_strip(Mesh& m, V3 a, V3 b, float w, Col col) {
  const V3 d = gfx::normalize(b - a);
  const V3 n{-d.z * w, 0.f, d.x * w};
  m.tri(a - n, b - n, b + n, col, gfx::Mat::Flat);
  m.tri(a - n, b + n, a + n, col, gfx::Mat::Flat);
  // Both windings: strips run in any direction and must never be culled.
  m.tri(a - n, b + n, b - n, col, gfx::Mat::Flat);
  m.tri(a - n, a + n, b + n, col, gfx::Mat::Flat);
}

}  // namespace

struct BattleScreen::Impl {
  EngagementSetup setup;
  Battle battle;
  gfx::BattleRenderer renderer;
  hud::TextCache text;

  struct DUnit {
    float x = 0.f, z = 0.f;
    float y = 0.f;  ///< lifted while climbing over low cover
    float yaw = 0.f;
    float yaw_to = 0.f;  ///< heading it is turning to
    float gun = 0.f;     ///< where a vehicle's turret points
    float gun_to = 0.f;
    float aim = 1.f;     ///< weapon at the shoulder, or held ready
    float aim_to = 1.f;
    float run = 0.f;
    bool moving = false;
    float recoil = 0.f;
    int hp = 0;
    bool alive = true;
    bool routed = false;
    float dead_t = 0.f;
    float walk = 0.f;
    float crouch = 0.f;
    float crouch_target = 0.f;
    float fade = 1.f;
  };
  std::vector<DUnit> du;

  std::deque<BattleEvent> queue;
  float ev_t = 0.f;
  bool ev_begun = false;

  struct Tracer {
    V3 a, b;
    float t = 0.f;
    float delay = 0.f;
    bool hostile = false;
  };
  struct Floater {
    V3 p;
    std::string text;
    Rgba c;
    float t = 0.f;
  };
  struct Blast {
    V3 p;
    float t = 0.f;
  };
  struct Flash {
    V3 p;
    float t = 0.f;
  };
  std::vector<Tracer> tracers;
  std::vector<Floater> floaters;
  std::vector<Blast> blasts;
  std::vector<Flash> flashes;

  Mode mode = Mode::Move;
  int selected = -1;
  int target = -1;
  Pos hover{-1.f, -1.f};   ///< ground under the mouse
  bool hover_on = false;   ///< the mouse is over the battlefield
  int hover_unit = -1;
  int mouse_x = 0;
  int mouse_y = 0;
  bool show_menu = false;
  bool is_done = false;
  bool auto_resolved = false;
  Side turn_side = Side::Player;  ///< whose turn is being shown
  int turn_shown = 1;
  bool hurry = false;             ///< the player skips through the others' turns
  float banner_t = 0.f;           ///< seconds the turn banner has left
  std::string toast;
  float toast_t = 0.f;
  float clock = 0.f;
  int zoom_level = 1;
  bool follow = false;
  V3 follow_to;

  // Where the selected unit can walk this turn, the outlines drawn for it
  // and the cover worth pointing out. Rebuilt when the unit or its actions
  // change.
  MoveField field;
  gfx::ReachOutline reach_near;  ///< and still act afterwards
  gfx::ReachOutline reach_far;   ///< using every action
  std::vector<std::pair<Pos, Cover>> cover_marks;
  int reach_unit = -2;
  int reach_ap = -1;
  std::size_t reach_stamp = 0;
  // The move under the mouse: where the unit would stop, and the way there.
  PathPlan route;
  Pos route_hover{-9.f, -9.f};
  std::size_t route_stamp = 0;
  int route_unit = -2;
  std::size_t action_stamp = 1;

  std::vector<Image> portraits;  // by roster slot
  // Where things were in the last frame drawn: what a click can hit, and
  // the panels that tips and markers keep clear of.
  std::vector<hud::Hit> top_hits;
  std::vector<hud::Hit> squad_hits;
  std::vector<hud::Hit> order_hits;
  std::vector<hud::Hit> card_hits;
  std::vector<RectI> covered;
  int ui_w = 1280, ui_h = 720;

  explicit Impl(const EngagementSetup& s) : setup(s), battle(s) {
    renderer.set_map(battle.map(), setup.seed);
    renderer.camera.yaw = -0.62f;
    renderer.camera.pitch = 0.68f;
    renderer.camera.zoom = k_zoom_levels[zoom_level];
    for (const auto& u : battle.units()) {
      DUnit d;
      d.x = u.pos.x;
      d.z = u.pos.y;
      d.yaw = d.yaw_to = d.gun = d.gun_to = friendly(u.side) ? -0.75f : 2.4f;
      d.hp = u.hp;
      d.crouch = d.crouch_target = battle.best_cover_at(u.pos) != Cover::None ? 1.f : 0.f;
      du.push_back(d);
    }
    battle.clear_events();
    for (const auto& u : battle.units()) {
      look_at_threat(u.id);
      settle_heading(u.id);
      DUnit& d = du[static_cast<std::size_t>(u.id)];
      d.yaw = d.yaw_to;
      d.gun = d.gun_to;
      d.aim = d.aim_to;
    }
    const auto squad = battle.player_squad();
    if (!squad.empty()) {
      selected = squad.front();
    }
    center_on_squad();
    build_portraits();
  }

  // --- helpers -----------------------------------------------------------------

  [[nodiscard]] gfx::Camo squad_camo() const {
    return gfx::biome_style(battle.setup().terrain).camo;
  }

  [[nodiscard]] gfx::SoldierLook soldier_look(const Unit& u) const {
    gfx::SoldierLook look;
    look.militia = u.militia;
    look.role = u.role;
    look.seed = static_cast<std::uint32_t>(u.id * 13 + 5);
    look.camo = squad_camo();
    look.opfor = u.side == Side::Enemy;
    return look;
  }

  [[nodiscard]] gfx::VehicleLook vehicle_look(const Unit& u) const {
    const bool arid = arid_terrain(battle.setup().terrain);
    gfx::VehicleLook look;
    if (u.armor >= 3) {
      look.kind = gfx::VehicleKind::Tank;
    } else if (u.militia || u.name.find("TECHNICAL") != std::string::npos) {
      look.kind = gfx::VehicleKind::Pickup;
    } else if (arid || u.side == Side::Enemy) {
      look.kind = gfx::VehicleKind::Btr;
    } else {
      look.kind = gfx::VehicleKind::Bmp;
    }
    look.camo = squad_camo();
    look.opfor = u.side == Side::Enemy;
    look.insurgent = u.side == Side::Enemy && u.militia;
    look.seed = static_cast<std::uint32_t>(u.id);
    return look;
  }

  [[nodiscard]] const Unit& U(int id) const { return battle.units()[static_cast<std::size_t>(id)]; }

  void center_on_squad() {
    float x = 0.f, z = 0.f;
    int n = 0;
    for (int id : battle.player_squad()) {
      if (U(id).active()) {
        x += du[static_cast<std::size_t>(id)].x;
        z += du[static_cast<std::size_t>(id)].z;
        ++n;
      }
    }
    if (n > 0) {
      // Look a little ahead of the squad, toward the enemy.
      float ex = 0.f, ez = 0.f;
      int ne = 0;
      for (const auto& u : battle.units()) {
        if (u.side == Side::Enemy && u.active()) {
          ex += u.pos.x;
          ez += u.pos.y;
          ++ne;
        }
      }
      V3 c{x / static_cast<float>(n), 0.f, z / static_cast<float>(n)};
      if (ne > 0) {
        const V3 e{ex / static_cast<float>(ne), 0.f, ez / static_cast<float>(ne)};
        c = gfx::lerp(c, e, 0.5f);
      }
      // Slide the view so the squad sits above the order bar and the ground
      // it can reach stays visible.
      const gfx::Camera& cam = renderer.camera;
      const V3 toward_viewer{std::sin(cam.yaw), 0.f, std::cos(cam.yaw)};
      const float du_px = gfx::dot(toward_viewer, cam.up()) * cam.zoom;
      if (std::fabs(du_px) > 1e-3f) {
        const float lift = static_cast<float>(cam.height) * 0.05f;
        c = c + toward_viewer * (-lift / du_px);
      }
      renderer.camera.target = c;
    }
  }

  void build_portraits() {
    const auto squad = battle.player_squad();
    portraits.clear();
    for (int id : squad) {
      const Unit& u = U(id);
      gfx::RenderTarget rt;
      const int sz = 128;
      rt.resize(sz, sz);
      // Dark blue-grey backdrop with a vertical gradient.
      for (int y = 0; y < sz; ++y) {
        const float t = static_cast<float>(y) / static_cast<float>(sz);
        for (int x = 0; x < sz; ++x) {
          rt.color[static_cast<std::size_t>(y * sz + x)] = gfx::mix(gfx::rgb(70, 86, 100), gfx::rgb(24, 32, 42), t);
        }
      }
      gfx::Camera cam;
      cam.width = sz;
      cam.height = sz;
      Mesh m;
      if (u.is_vehicle()) {
        gfx::VehicleLook look = vehicle_look(u);
        look.turret = 0.25f;
        gfx::build_vehicle(m, look);
        cam.yaw = 1.0f;
        cam.pitch = 0.35f;
        cam.zoom = 44.f;
        cam.target = {0.05f, 0.42f, 0.f};
      } else {
        gfx::SoldierPose pose;
        pose.aim = 0.f;
        gfx::build_soldier(m, soldier_look(u), pose);
        cam.yaw = 1.2f;
        cam.pitch = 0.1f;
        cam.zoom = 400.f;
        cam.target = {0.02f, 0.86f, 0.f};
      }
      gfx::Light light;
      light.to_sun = gfx::normalize(V3{0.6f, 0.6f, 0.5f});
      light.sun = light.sun * 0.88f;
      light.sky = gfx::rgb(150, 165, 185) * 0.95f;
      gfx::ShadeContext ctx{&light, nullptr, nullptr};
      std::vector<const Mesh*> meshes{&m};
      gfx::render(rt, cam, meshes, ctx, 1);
      Image img(sz, sz);
      gfx::resolve(rt, img, 0, 0, false);
      portraits.push_back(std::move(img));
    }
  }

  void say(std::string msg) {
    toast = std::move(msg);
    toast_t = 2.2f;
  }

  [[nodiscard]] bool player_input_open() const {
    return queue.empty() && !battle.finished() && battle.active_side() == Side::Player &&
           !show_menu && !auto_resolved;
  }

  /// Allies or enemies are playing out their turn.
  [[nodiscard]] bool others_moving() const {
    return !queue.empty() && !battle.finished() && turn_side != Side::Player && !show_menu;
  }

  void ensure_reach() {
    if (selected < 0) {
      field = {};
      reach_unit = -2;
      return;
    }
    const Unit& u = U(selected);
    if (reach_unit == selected && reach_ap == u.ap && reach_stamp == action_stamp) {
      return;
    }
    reach_unit = selected;
    reach_ap = u.ap;
    reach_stamp = action_stamp;
    field = battle.move_field(selected);
    reach_near = gfx::build_reach_outline(battle.ground(), field, field.action_range());
    reach_far = gfx::build_reach_outline(battle.ground(), field, field.range());
    // Mark cover the unit can take and still act from, best first, thinned
    // out so the shields don't pile up along a wall.
    cover_marks.clear();
    if (u.is_vehicle()) {
      return;
    }
    const float limit = field.ap > 1 || field.stride > 0.5f ? field.action_range() : field.range();
    for (const Cover want : {Cover::Full, Cover::Half}) {
      for (const Pos p : battle.ground().cover_spots()) {
        if (battle.best_cover_at(p) != want || dist(p, u.pos) < 0.8f ||
            field.cost.empty() ||
            field.cost[static_cast<std::size_t>(battle.ground().cell_of(p))] > limit ||
            !battle.can_stand(selected, p) ||
            std::any_of(cover_marks.begin(), cover_marks.end(),
                        [&](const auto& m) { return dist(m.first, p) < 1.3f; })) {
          continue;
        }
        cover_marks.push_back({p, want});
      }
    }
  }

  // Where the selected unit would stop for a click at `p`: pressed up against
  // cover when there is some right there, else on the spot, else the nearest
  // place it fits.
  [[nodiscard]] Pos stop_for(Pos p) const {
    const Unit& u = U(selected);
    if (!u.is_vehicle()) {
      const Pos c = battle.ground().snap_to_cover(p, u.radius(), 0.35f);
      if (c != p && battle.can_stand(selected, c)) {
        return c;
      }
    }
    if (battle.can_stand(selected, p)) {
      return p;
    }
    for (int ring = 1; ring <= 5; ++ring) {
      for (int k = 0; k < 16; ++k) {
        const float a = 2.f * k_pi * static_cast<float>(k) / 16.f;
        const float r = 0.16f * static_cast<float>(ring);
        const Pos q{p.x + std::cos(a) * r, p.y + std::sin(a) * r};
        if (battle.can_stand(selected, q)) {
          return q;
        }
      }
    }
    return p;
  }

  // The move a click would make now. Not ok() when there is none.
  const PathPlan& hover_route() {
    static const PathPlan none;
    if (!hover_on || hover_unit >= 0 || mode != Mode::Move || selected < 0 ||
        !player_input_open()) {
      return none;
    }
    ensure_reach();
    if (route_unit != selected || route_stamp != action_stamp || route_hover != hover) {
      route = battle.plan_move(field, stop_for(hover));
      route_unit = selected;
      route_stamp = action_stamp;
      route_hover = hover;
    }
    return route;
  }

  [[nodiscard]] static int metres(float units) {
    return static_cast<int>(std::lround(units * k_metres_per_unit));
  }

  void select_next() {
    const auto squad = battle.player_squad();
    if (squad.empty()) {
      return;
    }
    auto it = std::find(squad.begin(), squad.end(), selected);
    std::size_t start = it == squad.end() ? 0 : static_cast<std::size_t>(it - squad.begin()) + 1;
    for (std::size_t k = 0; k < squad.size(); ++k) {
      const int id = squad[(start + k) % squad.size()];
      if (U(id).active() && U(id).ap > 0) {
        select(id);
        return;
      }
    }
  }

  void after_action(ActionError err) {
    if (err != ActionError::None) {
      say(action_error_text(err));
      return;
    }
    ++action_stamp;
    pull_events();
    if (selected >= 0 && (U(selected).ap <= 0 || !U(selected).active())) {
      select_next();
    }
    mode = Mode::Move;
    target = -1;
  }

  void pull_events() {
    for (auto& e : battle.events()) {
      queue.push_back(e);
    }
    battle.clear_events();
  }

  void end_player_turn() {
    if (battle.active_side() != Side::Player || battle.finished()) {
      return;
    }
    battle.end_turn();
    int guard = 0;
    while (!battle.finished() && battle.active_side() != Side::Player && guard++ < 100) {
      battle.run_ai_turn();
    }
    ++action_stamp;
    pull_events();
    mode = Mode::Move;
    target = -1;
  }

  void do_action(Action a) {
    if (a == Action::EndTurn) {
      if (player_input_open()) {
        end_player_turn();
      } else if (others_moving()) {
        hurry = true;
      }
      return;
    }
    if (!player_input_open() || selected < 0) {
      return;
    }
    if (a != Action::Move && U(selected).ap <= 0) {
      say(action_error_text(ActionError::NoAp));
      return;
    }
    if ((a == Action::Fire || a == Action::Suppress) && U(selected).ammo <= 0) {
      say(action_error_text(ActionError::NoAmmo));
      return;
    }
    switch (a) {
      case Action::Move:
        mode = Mode::Move;
        break;
      case Action::Fire:
        mode = Mode::Fire;
        if (target >= 0) {
          after_action(battle.fire(selected, target));
        } else {
          // Aim at the best shot; a click picks another.
          int best = -1;
          for (const int id : battle.visible_targets(selected)) {
            const int odds = battle.hit_chance(selected, id).percent;
            if (odds > best) {
              best = odds;
              target = id;
            }
          }
          if (target < 0) {
            say("No enemies in sight");
            mode = Mode::Move;
          } else {
            maybe_follow(unit_world(target, 0.f));
          }
        }
        break;
      case Action::Overwatch:
        after_action(battle.set_overwatch(selected));
        break;
      case Action::Suppress:
        mode = Mode::Suppress;
        target = -1;
        if (battle.visible_targets(selected).empty()) {
          say("No enemies in sight");
          mode = Mode::Move;
        }
        break;
      case Action::Grenade:
        if (U(selected).grenades <= 0) {
          say("No grenades left");
          mode = Mode::Move;
        } else {
          mode = Mode::Grenade;
        }
        break;
      case Action::Medkit: {
        if (U(selected).medkits <= 0) {
          say("No medkits left");
          break;
        }
        // Heal the most hurt adjacent ally (or self).
        int best = -1;
        float worst = 1.01f;
        for (const auto& o : battle.units()) {
          if (!o.active() || hostile(o.side, U(selected).side) || o.is_vehicle()) {
            continue;
          }
          if (dist(o.pos, U(selected).pos) > battle.treat_range()) {
            continue;
          }
          const float f = static_cast<float>(o.hp) / static_cast<float>(o.max_hp);
          if (f < worst && o.hp < o.max_hp) {
            worst = f;
            best = o.id;
          }
        }
        if (best < 0) {
          say("No wounded soldier next to this unit");
        } else {
          after_action(battle.use_medkit(selected, best));
        }
        break;
      }
      case Action::Reload:
        after_action(battle.reload(selected));
        break;
      default:
        break;
    }
  }

  // --- input -----------------------------------------------------------------

  void pick_world(int mx, int my) {
    const auto& cam = renderer.frame_camera();
    hover_unit = -1;
    float best = 1e9f;
    for (const auto& u : battle.units()) {
      const DUnit& d = du[static_cast<std::size_t>(u.id)];
      if (!d.alive || d.routed || d.fade <= 0.f) {
        continue;
      }
      const float hgt = u.is_vehicle() ? 0.7f : 0.55f - 0.15f * d.crouch;
      const V3 s = cam.project({d.x, hgt * 0.5f, d.z});
      const float rx = (u.is_vehicle() ? 0.9f : 0.32f) * cam.zoom;
      const float ry = (u.is_vehicle() ? 0.6f : 0.55f) * cam.zoom;
      const float dx = (static_cast<float>(mx) - s.x) / rx;
      const float dy = (static_cast<float>(my) - s.y) / ry;
      const float dist = dx * dx + dy * dy;
      if (dist < 1.f && dist < best) {
        best = dist;
        hover_unit = u.id;
      }
    }
    const V3 g = cam.unproject_ground(static_cast<float>(mx), static_cast<float>(my));
    hover = {g.x, g.z};
    hover_on = battle.map().in_bounds(tile_of(hover));
    if (on_panel(mx, my)) {
      hover_on = false;
      hover_unit = -1;
    }
  }

  // Ids of the buttons on the pause and result cards.
  enum CardId { k_resume = 1, k_auto, k_leave, k_finish };

  static int hit_at(const std::vector<hud::Hit>& hits, int mx, int my) {
    for (const auto& h : hits) {
      if (h.r.contains(mx, my)) {
        return h.id;
      }
    }
    return -1;
  }

  void press_card(int id) {
    switch (id) {
      case k_resume:
        show_menu = false;
        break;
      case k_auto:
        show_menu = false;
        auto_resolve_now();
        break;
      case k_leave:
        show_menu = false;
        if (setup.patrol) {
          is_done = true;  // nothing to concede: just go back to the map
          break;
        }
        battle.retreat_player();
        pull_events();
        break;
      case k_finish:
        is_done = true;
        break;
      default:
        break;
    }
  }

  [[nodiscard]] bool over() const { return battle.finished() && queue.empty(); }

  bool click_hud(int mx, int my) {
    if (over() || show_menu) {
      press_card(hit_at(card_hits, mx, my));
      return true;
    }
    if (hit_at(top_hits, mx, my) == hud::k_hit_menu) {
      show_menu = true;
      return true;
    }
    if (const int id = hit_at(order_hits, mx, my); id >= 0) {
      do_action(static_cast<Action>(id));
      return true;
    }
    if (const int id = hit_at(squad_hits, mx, my); id >= 0) {
      if (U(id).active()) {
        select(id);
        follow = true;
        follow_to = {du[static_cast<std::size_t>(id)].x, 0.f, du[static_cast<std::size_t>(id)].z};
      }
      return true;
    }
    // Panels swallow clicks.
    return on_panel(mx, my);
  }

  [[nodiscard]] bool on_panel(int mx, int my) const {
    return std::any_of(covered.begin(), covered.end(), [&](const RectI& r) { return r.contains(mx, my); });
  }

  void select(int id) {
    selected = id;
    mode = Mode::Move;
    target = -1;
  }

  void auto_resolve_now() {
    if (battle.finished()) {
      return;
    }
    queue.clear();
    battle.clear_events();
    battle.auto_resolve_remaining();
    auto_resolved = true;
    // Snap the display to the final state.
    for (const auto& u : battle.units()) {
      DUnit& d = du[static_cast<std::size_t>(u.id)];
      d.x = u.pos.x;
      d.z = u.pos.y;
      d.hp = u.hp;
      d.alive = u.alive;
      d.routed = u.routed;
      d.dead_t = u.alive ? 0.f : 1.f;
      d.fade = u.routed ? 0.f : 1.f;
    }
    battle.clear_events();
    renderer.rebuild(battle.map());
    tracers.clear();
    floaters.clear();
  }

  void click_world() {
    if (!player_input_open() || selected < 0) {
      return;
    }
    const Unit& me = U(selected);
    if (hover_unit >= 0) {
      const Unit& h = U(hover_unit);
      if (h.side == Side::Player && mode != Mode::Medkit) {
        select(h.id);
        return;
      }
      if (hostile(me.side, h.side)) {
        if (mode == Mode::Suppress) {
          after_action(battle.suppress(selected, h.id));
          return;
        }
        if (mode == Mode::Grenade) {
          after_action(battle.throw_grenade(selected, h.pos));
          return;
        }
        if (mode == Mode::Fire && target == h.id) {
          after_action(battle.fire(selected, h.id));
          return;
        }
        // First click aims, second click fires.
        mode = Mode::Fire;
        target = h.id;
        return;
      }
    }
    if (!hover_on) {
      return;
    }
    if (mode == Mode::Grenade) {
      after_action(battle.throw_grenade(selected, hover));
      return;
    }
    if (mode == Mode::Move) {
      const PathPlan plan = hover_route();
      after_action(plan.ok() ? battle.move(selected, plan.path.back()) : ActionError::Unreachable);
    }
  }

  // Zoom levels are tuned for a 900-pixel-tall view; scale with the window so
  // the battlefield fills the same share of a 1440p or 4K screen.
  [[nodiscard]] float view_zoom() const {
    const int h = renderer.camera.height > 0 ? renderer.camera.height : 900;
    return k_zoom_levels[zoom_level] * std::clamp(static_cast<float>(h) / 900.f, 0.6f, 2.6f);
  }

  // Panels are laid out for 1280 x 720 and grow with the window in quarter
  // steps, like the strategy screens (gsg::ui::scale_for_window).
  float ui_scale() const {
    const float fit = std::min(static_cast<float>(ui_w) / 1280.f, static_cast<float>(ui_h) / 720.f);
    return std::clamp(std::floor(fit * 4.f) / 4.f, 1.f, 4.f);
  }

  void update(const BattleInput& in, double dt_d) {
    const float dt = static_cast<float>(std::min(dt_d, 0.1));
    clock += dt;
    mouse_x = in.mouse_x;
    mouse_y = in.mouse_y;
    auto& cam = renderer.camera;
    // Camera: wheel zoom, drag pan, Q/E rotate.
    if (in.wheel != 0.f) {
      zoom_level = std::clamp(zoom_level + (in.wheel > 0.f ? 1 : -1), 0,
                              static_cast<int>(std::size(k_zoom_levels)) - 1);
      cam.zoom = view_zoom();
    }
    if (in.dragging && (in.drag_dx != 0.f || in.drag_dy != 0.f)) {
      const V3 r = cam.right();
      const V3 f = cam.forward();
      const V3 fh = gfx::normalize(V3{f.x, 0.f, f.z});
      const float dy_per_unit = -gfx::dot(fh, cam.up()) * cam.zoom;
      cam.target = cam.target - r * (in.drag_dx / cam.zoom);
      if (std::fabs(dy_per_unit) > 1e-3f) {
        cam.target = cam.target - fh * (in.drag_dy / dy_per_unit) * -1.f;
      }
      follow = false;
    }
    for (char k : in.keys) {
      if (k == 'Q') {
        cam.yaw += k_pi * 0.5f;
      } else if (k == 'E') {
        cam.yaw -= k_pi * 0.5f;
      } else if (k == '\t') {
        select_next();
      } else if (k == '\r') {
        if (over()) {
          press_card(k_finish);
        } else if (show_menu) {
          press_card(k_resume);
        } else {
          do_action(Action::EndTurn);
        }
      } else if (k == 27) {
        if (mode != Mode::Move) {
          mode = Mode::Move;
          target = -1;
        } else {
          show_menu = !show_menu;
        }
      } else if (k >= '1' && k <= '8') {
        do_action(static_cast<Action>(k - '1'));
      } else if (k == 'C') {
        center_on_squad();
      } else {
        for (int i = 0; i < static_cast<int>(Action::Count); ++i) {
          if (k_action_faces[i].key == k) {
            do_action(static_cast<Action>(i));
          }
        }
      }
    }
    if (follow) {
      cam.target = gfx::lerp(cam.target, follow_to, std::min(1.f, dt * 5.f));
      if (gfx::length(cam.target - follow_to) < 0.05f) {
        follow = false;
      }
    }
    pick_world(in.mouse_x, in.mouse_y);
    if (in.click) {
      if (!click_hud(in.mouse_x, in.mouse_y)) {
        click_world();
      }
    }
    animate(dt);
  }

  // --- animation ---------------------------------------------------------------

  static constexpr float k_run_speed = 5.2f;   // units per second
  static constexpr float k_drive_speed = 5.f;

  static float path_length(const std::vector<Pos>& path) {
    float len = 0.f;
    for (std::size_t i = 0; i + 1 < path.size(); ++i) {
      len += dist(path[i], path[i + 1]);
    }
    return len;
  }

  float event_duration(const BattleEvent& e) const {
    switch (e.kind) {
      case BattleEvent::Kind::TurnStart: return 0.75f;
      case BattleEvent::Kind::Move:
        return std::max(0.12f, path_length(e.path) / (U(e.unit).is_vehicle() ? k_drive_speed : k_run_speed));
      case BattleEvent::Kind::Shot:
        if (e.reaction && e.chance == 100) {
          return 0.25f;  // blast damage
        }
        return 0.8f;
      case BattleEvent::Kind::Grenade: return 1.0f;
      case BattleEvent::Kind::Heal: return 0.6f;
      case BattleEvent::Kind::Reload:
      case BattleEvent::Kind::Overwatch: return 0.45f;
      case BattleEvent::Kind::Suppress: return 0.9f;
      case BattleEvent::Kind::Routed: return 1.0f;
      case BattleEvent::Kind::CoverDestroyed: return 0.f;
      case BattleEvent::Kind::BattleOver: return 0.3f;
    }
    return 0.3f;
  }

  V3 unit_world(int id, float h) const {
    const DUnit& d = du[static_cast<std::size_t>(id)];
    return {d.x, h, d.z};
  }

  // Infantry reads a touch larger than life, as in the reference art.
  static constexpr float k_soldier_scale = 1.15f;

  /// Muzzle of the unit's weapon as it is drawn, once it has turned to fire.
  V3 muzzle(int id) const {
    const DUnit& d = du[static_cast<std::size_t>(id)];
    Xf xf;
    xf.pos = {d.x, d.y, d.z};
    if (U(id).is_vehicle()) {
      xf.yaw = d.yaw;
      return xf.point(gfx::vehicle_muzzle(vehicle_look(U(id)).kind, d.gun_to - d.yaw));
    }
    xf.yaw = d.yaw_to;
    xf.scale = k_soldier_scale;
    return xf.point({0.56f, gfx::soldier_muzzle_height(d.crouch), 0.05f});
  }

  void face(int id, V3 to) {
    DUnit& d = du[static_cast<std::size_t>(id)];
    const float dx = to.x - d.x;
    const float dz = to.z - d.z;
    if (std::fabs(dx) + std::fabs(dz) > 1e-3f) {
      d.yaw_to = std::atan2(-dz, dx);
    }
  }

  // Point the weapon at something: soldiers turn, vehicles swing the turret.
  void take_aim(int id, V3 to) {
    DUnit& d = du[static_cast<std::size_t>(id)];
    if (!U(id).is_vehicle()) {
      face(id, to);
      d.aim_to = 1.f;
      return;
    }
    const float dx = to.x - d.x;
    const float dz = to.z - d.z;
    if (std::fabs(dx) + std::fabs(dz) > 1e-3f) {
      d.gun_to = std::atan2(-dz, dx);
    }
  }

  void begin_event(const BattleEvent& e) {
    switch (e.kind) {
      case BattleEvent::Kind::TurnStart:
        turn_side = e.side;
        if (e.side != Side::Allied) {
          banner_t = k_banner_time;
        }
        if (e.side == Side::Player) {
          if (selected < 0 || !U(selected).active()) {
            select_next();
          }
          turn_shown = battle.turn();
          hurry = false;
          if (selected >= 0) {
            maybe_follow(unit_world(selected, 0.f));
          }
        }
        break;
      case BattleEvent::Kind::Move: {
        if (e.side != Side::Player && e.unit >= 0) {
          const V3 p = unit_world(e.unit, 0.f);
          maybe_follow(p);
        }
        du[static_cast<std::size_t>(e.unit)].crouch_target = 0.f;
        break;
      }
      case BattleEvent::Kind::Shot:
        if (!(e.reaction && e.chance == 100)) {
          take_aim(e.unit, unit_world(e.target, 0.f));
          if (e.side != Side::Player) {
            maybe_follow(unit_world(e.unit, 0.f));
          }
        }
        break;
      case BattleEvent::Kind::Grenade:
        take_aim(e.unit, world(e.at));
        break;
      case BattleEvent::Kind::Suppress:
        take_aim(e.unit, unit_world(e.target, 0.f));
        break;
      case BattleEvent::Kind::Overwatch:
        floaters.push_back({unit_world(e.unit, 1.1f), "On watch", tone::own, 0.f});
        break;
      case BattleEvent::Kind::Reload:
        floaters.push_back({unit_world(e.unit, 1.1f), "Reloading", tone::bright, 0.f});
        break;
      case BattleEvent::Kind::Heal:
        floaters.push_back({unit_world(e.target, 1.1f), "+" + std::to_string(e.damage), tone::good, 0.f});
        du[static_cast<std::size_t>(e.target)].hp += e.damage;
        break;
      case BattleEvent::Kind::Routed:
        say(e.text);
        for (const auto& u : battle.units()) {
          if (u.routed) {
            du[static_cast<std::size_t>(u.id)].routed = true;
          }
        }
        break;
      case BattleEvent::Kind::CoverDestroyed:
        renderer.rebuild(battle.map());
        break;
      case BattleEvent::Kind::BattleOver:
        break;
    }
  }

  void maybe_follow(V3 p) {
    const auto& cam = renderer.frame_camera();
    const V3 s = cam.project(p);
    const float mx = static_cast<float>(cam.width) * 0.22f;
    const float my = static_cast<float>(cam.height) * 0.25f;
    if (s.x < mx || s.x > static_cast<float>(cam.width) - mx || s.y < my ||
        s.y > static_cast<float>(cam.height) - my) {
      follow = true;
      follow_to = p;
    }
  }

  void step_event(const BattleEvent& e, float t, float dur) {
    const float k = dur > 0.f ? std::clamp(t / dur, 0.f, 1.f) : 1.f;
    switch (e.kind) {
      case BattleEvent::Kind::Move: {
        DUnit& d = du[static_cast<std::size_t>(e.unit)];
        const float total = path_length(e.path);
        const float before_x = d.x, before_z = d.z;
        float left = k * total;
        std::size_t i = 0;
        while (i + 2 < e.path.size() && left > dist(e.path[i], e.path[i + 1])) {
          left -= dist(e.path[i], e.path[i + 1]);
          ++i;
        }
        const float seg = std::max(1e-4f, dist(e.path[i], e.path[i + 1]));
        const Pos at = e.path[i] + (e.path[i + 1] - e.path[i]) * std::min(1.f, left / seg);
        d.x = at.x;
        d.z = at.y;
        face(e.unit, world(e.path[i + 1]));
        d.moving = true;
        if (U(e.unit).is_vehicle()) {
          d.gun_to = d.yaw_to;
        }
        // Steps follow the ground covered.
        const float moved = std::sqrt((d.x - before_x) * (d.x - before_x) + (d.z - before_z) * (d.z - before_z));
        d.walk += moved * 3.f;
        d.y = U(e.unit).is_vehicle() ? 0.f : 0.46f * battle.ground().climb01(at);
        if (follow) {
          follow_to = {d.x, 0.f, d.z};
        }
        break;
      }
      default:
        break;
    }
  }

  // Heading a parked vehicle can keep without its bow or stern standing in a
  // wall: the smallest turn from the one it arrived with.
  void settle_heading(int id) {
    if (!U(id).is_vehicle()) {
      return;
    }
    DUnit& d = du[static_cast<std::size_t>(id)];
    const auto room = [&](float yaw) {
      float least = 1.f;
      for (float reach : {-0.8f, 0.8f}) {
        const Pos p{d.x + std::cos(yaw) * reach, d.z - std::sin(yaw) * reach};
        least = std::min(least, battle.ground().clearance(p, 1.f));
      }
      return least;
    };
    constexpr float k_enough = 0.6f;
    float best_room = room(d.yaw_to);
    float best = d.yaw_to;
    for (int step = 1; step <= 9 && best_room < k_enough; ++step) {
      for (float way : {1.f, -1.f}) {
        const float yaw = d.yaw_to + way * 0.175f * static_cast<float>(step);
        const float r = room(yaw);
        if (r > best_room + 0.02f) {
          best_room = r;
          best = yaw;
        }
      }
    }
    d.yaw_to = best;
  }

  // Stopped: turn to the nearest hostile in sight, or lower the weapon when
  // there is none.
  void look_at_threat(int id) {
    const Unit& u = U(id);
    du[static_cast<std::size_t>(id)].aim_to = 0.f;
    float best = battle.sight_range();
    for (const auto& o : battle.units()) {
      const DUnit& od = du[static_cast<std::size_t>(o.id)];
      const Pos at{od.x, od.z};
      const float d = dist(at, u.pos);
      if (hostile(o.side, u.side) && od.alive && !od.routed && d < best &&
          battle.line_of_sight(u.pos, at)) {
        best = d;
        take_aim(id, world(at));
      }
    }
  }

  void finish_event(const BattleEvent& e) {
    switch (e.kind) {
      case BattleEvent::Kind::Move: {
        DUnit& d = du[static_cast<std::size_t>(e.unit)];
        d.x = e.path.back().x;
        d.z = e.path.back().y;
        d.y = 0.f;
        d.moving = false;
        settle_heading(e.unit);
        look_at_threat(e.unit);
        d.crouch_target = battle.best_cover_at(e.path.back()) != Cover::None ? 1.f : 0.f;
        break;
      }
      case BattleEvent::Kind::Shot: {
        DUnit& td = du[static_cast<std::size_t>(e.target)];
        if (e.hit) {
          td.hp = std::max(0, td.hp - e.damage);
          td.alive = !e.killed && td.alive;
          const std::string s = e.killed ? std::string("Down")
                                         : (e.crit ? "Critical -" : "-") + std::to_string(e.damage);
          floaters.push_back({unit_world(e.target, 1.0f), s, e.crit && !e.killed ? tone::warn : tone::bad, 0.f});
        } else {
          floaters.push_back({unit_world(e.target, 1.0f), "Missed", tone::bright, 0.f});
        }
        break;
      }
      default:
        break;
    }
  }

  void spawn_shot_fx(const BattleEvent& e) {
    const Unit& s = U(e.unit);
    const int bursts = s.role == UnitRole::Heavy || s.is_vehicle() ? 5 : 3;
    const V3 from = muzzle(e.unit);
    const V3 to = unit_world(e.target, 0.5f);
    for (int i = 0; i < bursts; ++i) {
      V3 end = to;
      if (!e.hit) {
        const float a = static_cast<float>(i) * 1.7f + static_cast<float>(e.chance);
        end = end + V3{std::cos(a) * 0.7f, 0.3f * std::sin(a * 1.3f), std::sin(a) * 0.7f};
      }
      tracers.push_back({from, end, 0.f, static_cast<float>(i) * 0.07f, e.side == Side::Enemy});
    }
    flashes.push_back({from, 0.f});
    du[static_cast<std::size_t>(e.unit)].recoil = 1.f;
  }

  static constexpr float k_banner_time = 1.3f;

  void animate(float dt) {
    // Units ease into crouch/stand; dying units topple.
    for (auto& d : du) {
      d.crouch += (d.crouch_target - d.crouch) * std::min(1.f, dt * 8.f);
      const float turn = std::remainder(d.yaw_to - d.yaw, 2.f * k_pi);
      d.yaw += turn * std::min(1.f, dt * 12.f);
      d.gun += std::remainder(d.gun_to - d.gun, 2.f * k_pi) * std::min(1.f, dt * 9.f);
      d.aim += (d.aim_to - d.aim) * std::min(1.f, dt * 9.f);
      d.run += ((d.moving ? 1.f : 0.f) - d.run) * std::min(1.f, dt * 14.f);
      d.recoil = std::max(0.f, d.recoil - dt * 7.f);
      if (!d.alive) {
        d.dead_t = std::min(1.f, d.dead_t + dt * 2.5f);
      }
      if (d.routed) {
        d.fade = std::max(0.f, d.fade - dt * 1.2f);
      }
    }
    for (auto& t : tracers) t.t += dt;
    tracers.erase(std::remove_if(tracers.begin(), tracers.end(), [](const Tracer& t) {
                    return (t.t - t.delay) * 70.f > gfx::length(t.b - t.a) + 1.2f;
                  }), tracers.end());
    for (auto& f : floaters) f.t += dt;
    floaters.erase(std::remove_if(floaters.begin(), floaters.end(), [](const Floater& f) { return f.t > 1.3f; }), floaters.end());
    for (auto& b : blasts) b.t += dt;
    blasts.erase(std::remove_if(blasts.begin(), blasts.end(), [](const Blast& b) { return b.t > 0.9f; }), blasts.end());
    for (auto& f : flashes) f.t += dt;
    flashes.erase(std::remove_if(flashes.begin(), flashes.end(), [](const Flash& f) { return f.t > 0.12f; }), flashes.end());
    banner_t = std::max(0.f, banner_t - dt);
    toast_t = std::max(0.f, toast_t - dt);

    // The others' turns play faster than the player's own, and much faster
    // once the player asks to skip them.
    float budget = dt * (hurry ? 8.f : turn_side != Side::Player ? 1.5f : 1.f);
    int guard = 0;
    while (!queue.empty() && budget > 0.f && guard++ < 64) {
      BattleEvent& e = queue.front();
      const float dur = event_duration(e);
      if (!ev_begun) {
        begin_event(e);
        ev_begun = true;
        ev_t = 0.f;
      }
      const float before = ev_t;
      ev_t += budget;
      // Mid-event triggers.
      if (e.kind == BattleEvent::Kind::Shot && !(e.reaction && e.chance == 100)) {
        if (before < 0.2f && ev_t >= 0.2f) {
          spawn_shot_fx(e);
        }
      }
      if (e.kind == BattleEvent::Kind::Suppress && before < 0.15f && ev_t >= 0.15f) {
        BattleEvent fake = e;
        fake.hit = false;
        fake.chance = 37;
        spawn_shot_fx(fake);
        floaters.push_back({unit_world(e.target, 1.1f), "Pinned down", tone::warn, 0.f});
      }
      if (e.kind == BattleEvent::Kind::Grenade && before < 0.5f && ev_t >= 0.5f) {
        blasts.push_back({world(e.at), 0.f});
      }
      if (ev_t < dur) {
        step_event(e, ev_t, dur);
        budget = 0.f;
      } else {
        step_event(e, dur, dur);
        finish_event(e);
        budget = ev_t - dur;
        queue.pop_front();
        ev_begun = false;
      }
    }
  }

  // --- rendering ---------------------------------------------------------------

  // Models are only rebuilt when the pose changes; most units stand still
  // most of the time.
  struct UnitModel {
    std::array<float, 8> pose{};
    Mesh mesh;
  };
  std::vector<UnitModel> unit_models;
  Mesh units_mesh;

  void build_unit_mesh(Mesh& out, const Unit& u, const DUnit& d) {
    // Up close the models are built in full; at battle distance the small
    // stuff is simplified to keep the scene light.
    const bool close_up = renderer.camera.zoom > 150.f;
    unit_models.resize(du.size());
    UnitModel& cached = unit_models[static_cast<std::size_t>(u.id)];
    Mesh& m = cached.mesh;
    Xf xf;
    xf.pos = {d.x, d.y, d.z};
    xf.yaw = d.yaw;
    xf.scale = u.is_vehicle() ? 1.f : k_soldier_scale;
    const std::array<float, 8> pose_now =
        u.is_vehicle()
            ? std::array<float, 8>{std::remainder(d.gun - d.yaw, 2.f * k_pi), d.recoil, 0.f, 0.f,
                                   0.f, 0.f, d.alive ? 1.f : 0.f, close_up ? 2.f : 1.f}
            : std::array<float, 8>{d.crouch, d.aim, d.run, d.run > 0.01f ? d.walk : 0.f,
                                   d.recoil, d.dead_t, 0.f, close_up ? 2.f : 1.f};
    bool same = !m.tris.empty();
    for (std::size_t i = 0; i < pose_now.size() && same; ++i) {
      same = std::fabs(pose_now[i] - cached.pose[i]) < 0.004f;
    }
    if (same) {
      out.append(m, xf);
      return;
    }
    cached.pose = pose_now;
    m.clear();
    if (u.is_vehicle()) {
      gfx::VehicleLook look = vehicle_look(u);
      look.destroyed = !d.alive;
      look.turret = d.gun - d.yaw;
      look.recoil = d.recoil;
      look.close_up = close_up;
      gfx::build_vehicle(m, look);
    } else {
      gfx::SoldierLook look = soldier_look(u);
      look.close_up = close_up;
      gfx::SoldierPose pose;
      pose.crouch = d.crouch;
      pose.walk = d.walk;
      pose.run = d.run;
      pose.aim = d.aim;
      pose.recoil = d.recoil;
      pose.dead = d.dead_t;
      gfx::build_soldier(m, look, pose);
    }
    out.append(m, xf);
  }

  // Whether any of the unit, or the shadow it throws, can be on screen.
  [[nodiscard]] bool near_view(const DUnit& d) const {
    const auto& cam = renderer.frame_camera();
    const V3 s = cam.project({d.x, 0.4f, d.z});
    const float pad = 3.f * cam.zoom;
    return s.x > -pad && s.y > -pad && s.x < static_cast<float>(cam.width) + pad &&
           s.y < static_cast<float>(cam.height) + pad;
  }

  bool framed_once = false;

  void render(Image& out) {
    ui_w = out.width();
    ui_h = out.height();
    if (renderer.camera.width != out.width() || renderer.camera.height != out.height()) {
      renderer.camera.width = out.width();
      renderer.camera.height = out.height();
      renderer.camera.zoom = view_zoom();
      if (!framed_once) {
        center_on_squad();
      }
    }
    framed_once = true;
    renderer.begin_frame(out.width(), out.height());

    draw_ground_overlays();

    units_mesh.clear();  // keeps its memory from frame to frame
    for (const auto& u : battle.units()) {
      const DUnit& d = du[static_cast<std::size_t>(u.id)];
      if (d.fade <= 0.f || !near_view(d)) {
        continue;
      }
      build_unit_mesh(units_mesh, u, d);
    }
    renderer.draw_shadow(units_mesh, 0.58f);
    renderer.draw_lit_outlined(units_mesh);
    renderer.resolve(out);

    draw_effects(out);
    draw_cover_markers(out);
    draw_unit_markers(out);
    draw_floaters(out);
    draw_panels(out);
  }

  [[nodiscard]] bool points_matter() const {
    return !setup.patrol && !over() && turn_shown > Battle::k_last_turn - 5;
  }

  /// Colour of whoever holds a control point.
  static Rgba holder_color(int state) {
    return state > 0 ? tone::own : state < 0 ? tone::foe : tone::quiet;
  }
  static Col to_col(Rgba c) {
    return gfx::rgb(c.r, c.g, c.b);
  }

  void draw_ground_overlays() {
    const Col cyan = gfx::rgb(80, 210, 245);
    // Control points, once the fight is about to be settled by them.
    if (points_matter()) {
      Mesh m;
      const auto state = battle.control_state();
      for (std::size_t i = 0; i < battle.map().control_points.size(); ++i) {
        const V3 cp = world(center_of(battle.map().control_points[i].at), 0.02f);
        ground_ring(m, cp, 0.6f, 0.03f, to_col(holder_color(state[i])), 40);
      }
      renderer.draw_overlay(m, 0.7f, false);
    }
    // Rings under the friendly units.
    {
      Mesh glow;
      Mesh core;
      for (const auto& u : battle.units()) {
        const DUnit& d = du[static_cast<std::size_t>(u.id)];
        if (!d.alive || d.routed) {
          continue;
        }
        const V3 c{d.x, 0.02f, d.z};
        const float r = u.is_vehicle() ? 0.95f : 0.4f;
        if (u.side == Side::Player) {
          const bool sel = u.id == selected;
          if (sel) {
            ground_ring(glow, c, r, 0.09f, cyan);
          }
          ground_ring(core, c, r, sel ? 0.03f : 0.016f, sel ? gfx::rgb(200, 245, 255) : cyan);
        } else if (u.side == Side::Enemy && (mode == Mode::Fire || mode == Mode::Suppress) &&
                   selected >= 0 && battle.hit_chance(selected, u.id).visible) {
          ground_ring(glow, c, r, u.id == target ? 0.08f : 0.05f, gfx::rgb(255, 80, 60));
        }
      }
      renderer.draw_overlay(glow, 0.45f, true);
      renderer.draw_overlay(core, 0.9f, false);
    }
    if (!player_input_open() || selected < 0) {
      return;
    }
    if (mode == Mode::Move) {
      draw_reach();
    } else if (mode == Mode::Grenade) {
      const Unit& me = U(selected);
      const Col orange = gfx::rgb(255, 130, 60);
      Mesh range;
      ground_ring(range, world(me.pos, 0.02f), battle.grenade_range(), 0.02f, orange, 96);
      renderer.draw_overlay(range, 0.35f, false);
      if (hover_on) {
        const bool ok = dist(me.pos, hover) <= battle.grenade_range();
        const Col c = ok ? orange : gfx::rgb(150, 150, 150);
        Mesh area, edge;
        ground_disc(area, world(hover, 0.02f), battle.blast_radius(), c);
        ground_ring(edge, world(hover, 0.022f), battle.blast_radius(), 0.03f, c, 56);
        renderer.draw_overlay(area, 0.22f, false);
        renderer.draw_overlay(edge, 0.9f, false);
      }
    }
  }

  // How far the selected unit can go: a clear edge around the ground it can
  // reach and still act from, a fainter one around everything it can reach.
  void draw_reach() {
    ensure_reach();
    const Col cyan = gfx::rgb(80, 210, 245);
    const bool split = !reach_near.edge.tris.empty();
    renderer.draw_overlay(reach_far.fill, split ? 0.05f : 0.13f, false);
    renderer.draw_overlay(reach_far.edge, split ? 0.4f : 0.85f, false);
    if (split) {
      renderer.draw_overlay(reach_near.fill, 0.13f, false);
      renderer.draw_overlay(reach_near.glow, 0.3f, true);
      renderer.draw_overlay(reach_near.edge, 0.95f, false);
    }
    const PathPlan& plan = hover_route();
    if (!plan.ok()) {
      return;
    }
    // The way there: a dashed line with rounded corners and an arrow head.
    const Unit& me = U(selected);
    const float ring_r = me.is_vehicle() ? 0.95f : 0.42f;
    std::vector<V3> pts = rounded_path(plan.path, 0.09f);
    const Col dash_col = gfx::rgb(225, 250, 255);
    Mesh path, path_glow;
    float total = 0.f;
    for (std::size_t i = 0; i + 1 < pts.size(); ++i) {
      total += gfx::length(pts[i + 1] - pts[i]);
    }
    const float from = ring_r + 0.05f;
    const float to = total - ring_r - 0.22f;
    const float dash = 0.3f, gap = 0.16f;
    float walked = 0.f;
    V3 tip = pts.back();
    V3 tip_dir = gfx::normalize(pts.back() - pts[pts.size() - 2]);
    for (std::size_t i = 0; i + 1 < pts.size(); ++i) {
      const V3 a = pts[i];
      const V3 b = pts[i + 1];
      const float len = gfx::length(b - a);
      if (len < 1e-5f) {
        continue;
      }
      // Cut this stretch into the dashes that fall inside it.
      float t = std::max(0.f, from - walked);
      const float end = std::min(len, to - walked);
      while (t < end) {
        const float phase = std::fmod(walked + t - from, dash + gap);
        if (phase >= dash) {
          t += dash + gap - phase + 1e-4f;
          continue;
        }
        const float t1 = std::min(end, t + dash - phase);
        ground_strip(path, gfx::lerp(a, b, t / len), gfx::lerp(a, b, t1 / len), 0.05f, dash_col);
        ground_strip(path_glow, gfx::lerp(a, b, t / len), gfx::lerp(a, b, t1 / len), 0.11f, cyan);
        t = t1 + 1e-4f;
      }
      if (walked <= to && walked + len >= to) {
        tip = gfx::lerp(a, b, std::clamp((to - walked) / len, 0.f, 1.f));
        tip_dir = gfx::normalize(b - a);
      }
      walked += len;
    }
    if (to > from) {
      const V3 side{-tip_dir.z, 0.f, tip_dir.x};
      const V3 head = tip + tip_dir * 0.2f;
      const V3 back = tip - tip_dir * 0.06f;
      path.tri(head, back + side * 0.17f, back - side * 0.17f, dash_col, gfx::Mat::Flat);
      path.tri(head, back - side * 0.17f, back + side * 0.17f, dash_col, gfx::Mat::Flat);
    }
    renderer.draw_overlay(path_glow, 0.3f, true);
    renderer.draw_overlay(path, 0.95f, false);
    // Where the unit stops.
    const V3 stop = world(plan.path.back(), 0.025f);
    Mesh spot, ring, ring_glow;
    ground_disc(spot, stop, ring_r, cyan);
    ground_ring(ring, stop, ring_r, 0.024f, gfx::rgb(220, 250, 255));
    ground_ring(ring_glow, stop, ring_r, 0.09f, cyan);
    renderer.draw_overlay(spot, 0.28f, false);
    renderer.draw_overlay(ring_glow, 0.4f, true);
    renderer.draw_overlay(ring, 1.f, false);
  }

  bool to_screen(V3 p, float& sx, float& sy) const {
    const V3 s = renderer.frame_camera().project(p);
    sx = s.x;
    sy = s.y;
    return s.x > -200 && s.y > -200 && s.x < static_cast<float>(ui_w) + 200 && s.y < static_cast<float>(ui_h) + 200;
  }

  void draw_effects(Image& out) {
    for (const auto& t : tracers) {
      const float lt = t.t - t.delay;
      if (lt < 0.f) {
        continue;
      }
      float ax, ay, bx, by;
      to_screen(t.a, ax, ay);
      to_screen(t.b, bx, by);
      // A short bright streak travelling from muzzle to target.
      const float len = std::max(0.1f, gfx::length(t.b - t.a));
      const float speed = 70.f;  // world units per second
      const float head = std::clamp(lt * speed / len, 0.f, 1.f);
      const float tail = std::clamp((lt * speed - 1.1f) / len, 0.f, 1.f);
      const float hx = ax + (bx - ax) * head, hy = ay + (by - ay) * head;
      const float tx = ax + (bx - ax) * tail, ty = ay + (by - ay) * tail;
      const Rgba glow = t.hostile ? Rgba{255, 110, 50, 70} : Rgba{255, 190, 90, 70};
      hud::line(out, tx, ty, hx, hy, glow, 7.f);
      hud::line(out, tx, ty, hx, hy, with_alpha(glow, 140), 3.5f);
      hud::line(out, tx, ty, hx, hy, Rgba{255, 248, 220, 255}, 1.5f);
    }
    for (const auto& f : flashes) {
      float x, y;
      to_screen(f.p, x, y);
      const float z = renderer.frame_camera().zoom / 128.f;
      const float r = (9.f + 30.f * f.t) * z;
      hud::disc(out, x, y, r * 1.6f, Rgba{255, 170, 80, 60});
      for (int k = 0; k < 4; ++k) {
        const float a = static_cast<float>(k) * 0.785f + f.p.x;
        hud::line(out, x - std::cos(a) * r * 1.5f, y - std::sin(a) * r * 1.5f, x + std::cos(a) * r * 1.5f,
                  y + std::sin(a) * r * 1.5f, Rgba{255, 220, 140, 150}, 2.f * z + 1.f);
      }
      hud::disc(out, x, y, r * 0.7f, Rgba{255, 210, 120, 170});
      hud::disc(out, x, y, r * 0.35f, Rgba{255, 252, 235, 240});
    }
    for (const auto& b : blasts) {
      float x, y;
      to_screen(b.p, x, y);
      const float z = renderer.frame_camera().zoom;
      const float k = b.t / 0.9f;
      const float r = z * (0.4f + 1.4f * std::sqrt(k));
      hud::disc(out, x, y - z * 0.2f, r, Rgba{90, 80, 70, static_cast<std::uint8_t>(170 * (1.f - k))});
      if (k < 0.4f) {
        hud::disc(out, x, y - z * 0.2f, r * 0.7f, Rgba{255, 170, 60, static_cast<std::uint8_t>(230 * (1.f - k / 0.4f))});
        hud::disc(out, x, y - z * 0.2f, r * 0.35f, Rgba{255, 245, 200, static_cast<std::uint8_t>(255 * (1.f - k / 0.4f))});
      }
    }
  }

  void draw_floaters(Image& out) {
    const int px = static_cast<int>(20.f * ui_scale());
    for (const auto& f : floaters) {
      if (f.t < 0.f) {
        continue;
      }
      float x, y;
      to_screen(f.p, x, y);
      y -= f.t * 40.f * ui_scale();
      const int a = static_cast<int>(255.f * std::clamp((1.3f - f.t) * 2.f, 0.f, 1.f));
      const int left = static_cast<int>(x) - text.width(f.text, px) / 2;
      text.draw(out, left + 1, static_cast<int>(y) + 2, f.text, px, Rgba{0, 0, 0, static_cast<std::uint8_t>(a * 0.7f)}, true);
      text.draw(out, left, static_cast<int>(y), f.text, px, with_alpha(f.c, a), true);
    }
  }

  // Shields on good cover near the pointer, to help pick a spot.
  void draw_cover_markers(Image& out) {
    const PathPlan& plan = hover_route();
    if (!plan.ok() || U(selected).is_vehicle()) {
      return;
    }
    const Pos stop = plan.path.back();
    const float s = ui_scale();
    const auto shield = [&](V3 at, float size, Rgba c) {
      float sx, sy;
      to_screen(at, sx, sy);
      const int sz = static_cast<int>(size * s);
      const int x = static_cast<int>(sx) - sz / 2, y = static_cast<int>(sy) - sz / 2;
      hud::icon(out, hud::Icon::Shield, x - 1, y - 1, sz + 3, Rgba{6, 14, 20, 150});
      hud::icon(out, hud::Icon::Shield, x, y, sz, c);
    };
    for (const auto& [p, c] : cover_marks) {
      const float away = dist(stop, p);
      if (away < 0.9f || away > 3.f) {
        continue;
      }
      shield(world(p, 0.05f), 14.f, with_alpha(c == Cover::Full ? tone::own : tone::bright, 170));
    }
    // Toward whatever shelters the spot itself.
    std::vector<Pos> shown;
    for (const Obstacle& o : battle.ground().obstacles()) {
      const Pos q = o.nearest(stop);
      const float d = dist(q, stop);
      if (o.cover == Cover::None || d > k_cover_reach || d < 1e-3f) {
        continue;
      }
      const Pos dir = (q - stop) * (1.f / d);
      if (std::any_of(shown.begin(), shown.end(), [&](Pos s2) { return s2.x * dir.x + s2.y * dir.y > 0.75f; })) {
        continue;
      }
      shown.push_back(dir);
      shield(world(stop + dir * 0.5f, 0.75f), 22.f, o.cover == Cover::Full ? tone::own : tone::bright);
    }
  }

  // Who is who on the field: a mark over each fighter's head, and health only
  // where it matters. Names are left to the panels and the tip.
  void draw_unit_markers(Image& out) {
    const float s = ui_scale();
    const bool aiming = (mode == Mode::Fire || mode == Mode::Suppress) && player_input_open() && selected >= 0;
    const auto dart = [&](float x, float y, float r, Rgba c) {
      const float o = r + 1.6f * s;
      const float shade[] = {x - o * 1.15f, y - o * 0.85f, x + o * 1.15f, y - o * 0.85f, x, y + o};
      const float body[] = {x - r, y - r * 0.7f, x + r, y - r * 0.7f, x, y + r * 0.75f};
      hud::polygon(out, shade, 3, Rgba{6, 12, 16, static_cast<std::uint8_t>(c.a * 3 / 4)});
      hud::polygon(out, body, 3, c);
    };
    for (const auto& u : battle.units()) {
      const DUnit& d = du[static_cast<std::size_t>(u.id)];
      if (!d.alive || d.routed) {
        continue;
      }
      float sx, sy;
      to_screen({d.x, u.is_vehicle() ? 1.25f : 1.15f - 0.25f * d.crouch, d.z}, sx, sy);
      if (sx < 0.f || sy < 0.f || sx > static_cast<float>(ui_w) || sy > static_cast<float>(ui_h)) {
        continue;
      }
      float y = sy - 8.f * s;
      const bool enemy = u.side == Side::Enemy;
      const bool chosen = u.id == selected || u.id == target || u.id == hover_unit;
      const HitChance shot = enemy && selected >= 0 && U(selected).active() ? battle.hit_chance(selected, u.id) : HitChance{};
      if (enemy && aiming && shot.visible) {
        // Picking a target: the odds take the mark's place.
        const std::string odds = std::to_string(shot.percent) + "%";
        const int px = static_cast<int>((chosen ? 22.f : 17.f) * s);
        const int w = text.width(odds, px) + static_cast<int>(12.f * s);
        const int h = text.height(px) + static_cast<int>(2.f * s);
        const RectI r{static_cast<int>(sx) - w / 2, static_cast<int>(y) - h, w, h};
        hud::fill(out, r, chosen ? Rgba{150, 36, 32, 240} : Rgba{70, 20, 20, 225});
        hud::frame(out, r, chosen ? tone::bright : tone::foe);
        text.draw(out, r.x + static_cast<int>(6.f * s), r.y + static_cast<int>(1.f * s), odds, px, tone::bright, true);
        continue;
      }
      if (enemy) {
        // Fainter while the selected unit can't see them.
        dart(sx, y, (chosen ? 9.f : 7.f) * s, with_alpha(tone::foe, shot.visible || chosen ? 255 : 150));
      } else if (u.id == selected) {
        dart(sx, y, 9.f * s, tone::own);
      } else if (u.side == Side::Allied) {
        dart(sx, y, 5.f * s, with_alpha(tone::ally, 190));
      } else {
        dart(sx, y, 6.f * s, with_alpha(tone::own, 220));
      }
      y -= 13.f * s;
      if (d.hp < u.max_hp && (chosen || u.side != Side::Allied)) {
        const int w = static_cast<int>(34.f * s), h = std::max(3, static_cast<int>(4.f * s));
        const int x = static_cast<int>(sx) - w / 2;
        hud::fill(out, {x - 1, static_cast<int>(y) - 1, w + 2, h + 2}, Rgba{6, 12, 16, 210});
        hud::fill(out, {x, static_cast<int>(y), w * d.hp / std::max(1, u.max_hp), h}, enemy ? tone::foe : tone::good);
        y -= 5.f * s;
      }
      // Who is on watch matters to whoever is about to move.
      const bool threat = enemy ? shot.visible || chosen : turn_side != Side::Player;
      if (u.overwatch && threat) {
        const int sz = static_cast<int>(18.f * s);
        hud::icon(out, hud::Icon::Eye, static_cast<int>(sx) - sz / 2, static_cast<int>(y) - sz, sz, enemy ? tone::foe : tone::own);
      }
    }
    if (points_matter()) {
      const auto state = battle.control_state();
      for (std::size_t i = 0; i < battle.map().control_points.size(); ++i) {
        float sx, sy;
        to_screen(world(center_of(battle.map().control_points[i].at)), sx, sy);
        const int sz = static_cast<int>(34.f * s);
        hud::icon(out, hud::Icon::Flag, static_cast<int>(sx - 0.2f * static_cast<float>(sz)), static_cast<int>(sy) - sz, sz,
                  holder_color(state[i]));
      }
    }
  }

  // --- panels ----------------------------------------------------------------

  [[nodiscard]] std::string place() const { return setup.sector_name.empty() ? "the area" : setup.sector_name; }

  [[nodiscard]] hud::SideView side_view(bool ours) const {
    const bool attacker = ours == setup.player_is_attacker;
    hud::SideView v;
    v.name = (attacker ? setup.attacker : setup.defender).display_name;
    int start = 0;
    for (const auto& u : battle.units()) {
      if (friendly(u.side) != ours) {
        continue;
      }
      ++start;
      const DUnit& d = du[static_cast<std::size_t>(u.id)];
      v.left += d.alive && !d.routed ? 1 : 0;
    }
    v.share01 = start > 0 ? static_cast<float>(v.left) / static_cast<float>(start) : 0.f;
    v.break01 = 1.f - battle.break_share(ours);
    return v;
  }

  /// Portrait of a squad member.
  [[nodiscard]] const Image* face_of(int id) const {
    const auto squad = battle.player_squad();
    const auto it = std::find(squad.begin(), squad.end(), id);
    const auto slot = static_cast<std::size_t>(it - squad.begin());
    return slot < portraits.size() ? &portraits[slot] : nullptr;
  }

  [[nodiscard]] static const char* cover_text(Cover c) {
    return c == Cover::Full ? "Good cover" : c == Cover::Half ? "Some cover" : "No cover";
  }
  [[nodiscard]] static Rgba cover_color(Cover c) {
    return c == Cover::Full ? tone::good : c == Cover::Half ? tone::warn : tone::bad;
  }

  void draw_panels(Image& out) {
    const float s = ui_scale();
    covered.clear();
    top_hits.clear();
    squad_hits.clear();
    order_hits.clear();
    card_hits.clear();
    // Cards sit over everything, so nothing under them lights up.
    const bool card = show_menu || over();
    const int mx = card ? -1 : mouse_x;
    const int my = card ? -1 : mouse_y;

    top_hits = hud::paint_top(out, text, top_view(), s, mx, my, covered);
    squad_hits = hud::paint_squad(out, text, squad_view(), s, mx, my, covered);
    if (selected >= 0) {
      order_hits = hud::paint_order_bar(out, text, order_view(), s, mx, my, covered);
    }
    if (!card) {
      draw_tip(out);
      if (banner_t > 0.f) {
        const bool ours = turn_side == Side::Player;
        const float in = std::clamp((k_banner_time - banner_t) / 0.12f, 0.f, 1.f);
        const float away = std::clamp(banner_t / 0.35f, 0.f, 1.f);
        hud::paint_turn_banner(out, text, ours ? "Your turn" : "Enemy turn", ours ? tone::own : tone::foe,
                               std::min(in, away), s);
      }
      if (toast_t > 0.f && !toast.empty()) {
        hud::paint_hint(out, text, toast, tone::warn, s);
      } else {
        hud::paint_hint(out, text, next_step(), tone::bright, s);
      }
    }
    if (over()) {
      card_hits = hud::paint_card(out, text, result_card(), s, mouse_x, mouse_y);
    } else if (show_menu) {
      card_hits = hud::paint_card(out, text, pause_card(), s, mouse_x, mouse_y);
    }
  }

  [[nodiscard]] hud::TopView top_view() const {
    hud::TopView v;
    v.patrol = setup.patrol;
    v.title = (setup.patrol ? "Patrol in " : setup.player_is_attacker ? "Attack on " : "Defend ") + place();
    v.subtitle = "Turn " + std::to_string(turn_shown);
    if (points_matter()) {
      v.subtitle += ", " + counted(Battle::k_last_turn - turn_shown + 1, "turn") + " left";
    }
    if (setup.patrol) {
      v.turn = "No enemies nearby";
      return v;
    }
    v.turn = turn_side == Side::Player ? "Your turn" : turn_side == Side::Allied ? "Allies' turn" : "Enemy turn";
    v.turn_color = turn_side == Side::Enemy ? tone::foe : tone::own;
    v.mine = side_view(true);
    v.theirs = side_view(false);
    return v;
  }

  [[nodiscard]] std::vector<hud::SquadTile> squad_view() const {
    std::vector<hud::SquadTile> tiles;
    for (const int id : battle.player_squad()) {
      const Unit& u = U(id);
      const DUnit& d = du[static_cast<std::size_t>(id)];
      hud::SquadTile t;
      t.id = id;
      t.portrait = face_of(id);
      t.name = hud::plain_name(u.name);
      if (!u.is_vehicle()) {
        t.name += std::string(", ") + role_text(u);
      }
      t.health01 = static_cast<float>(d.hp) / static_cast<float>(std::max(1, u.max_hp));
      // Actions count only in the player's own turn.
      t.actions = u.ap;
      t.max_actions = turn_side == Side::Player && !d.routed ? 2 : 0;
      t.selected = id == selected;
      t.down = !d.alive;
      t.watching = u.overwatch && queue.empty();
      t.special = true;
      switch (u.role) {
        case UnitRole::Lead: t.badge = hud::Icon::Star; break;
        case UnitRole::Medic: t.badge = hud::Icon::Medkit; break;
        case UnitRole::Marksman: t.badge = hud::Icon::Crosshair; break;
        case UnitRole::Heavy: t.badge = hud::Icon::Burst; break;
        case UnitRole::AntiTank: t.badge = hud::Icon::Rocket; break;
        default: t.special = false; break;
      }
      tiles.push_back(std::move(t));
    }
    return tiles;
  }

  [[nodiscard]] bool squad_spent() const {
    const auto squad = battle.player_squad();
    return std::none_of(squad.begin(), squad.end(), [&](int id) { return U(id).active() && U(id).ap > 0; });
  }

  [[nodiscard]] hud::OrderBarView order_view() const {
    const Unit& u = U(selected);
    const DUnit& d = du[static_cast<std::size_t>(selected)];
    const bool open = player_input_open();
    const bool ready = open && u.active() && u.ap > 0;
    hud::OrderBarView v;
    v.unit.portrait = face_of(selected);
    v.unit.name = hud::plain_name(u.name);
    v.unit.health01 = static_cast<float>(d.hp) / static_cast<float>(std::max(1, u.max_hp));
    if (!d.alive) {
      v.unit.status = "Killed";
      v.unit.status_color = tone::bad;
    } else if (u.suppressed_by >= 0) {
      v.unit.status = "Pinned down, aims worse";
      v.unit.status_color = tone::warn;
    } else if (u.overwatch) {
      v.unit.status = "Watching for movement";
      v.unit.status_color = tone::own;
    } else if (u.is_vehicle()) {
      v.unit.status = "Armored";
      v.unit.status_color = tone::good;
    } else {
      const Cover c = battle.best_cover_at(u.pos);
      v.unit.status = c == Cover::None ? "In the open" : std::string("In ") + (c == Cover::Full ? "good" : "some") + " cover";
      v.unit.status_color = cover_color(c);
    }
    if (d.alive) {
      const std::string shots = u.ammo > 0 ? counted(u.ammo, "shot") : std::string("no shots");
      v.unit.left = turn_side != Side::Player ? shots + " left"
                                              : (u.ap > 0 ? counted(u.ap, "action") : std::string("No actions")) + ", " + shots;
      v.unit.left_color = u.ammo <= 0 ? tone::bad : tone::quiet;
    }

    const auto add = [&](Action a, bool active, bool enabled) {
      const ActionFace& f = k_action_faces[static_cast<int>(a)];
      v.orders.push_back({static_cast<int>(a), f.icon, f.label, std::string(1, f.key), open && active, enabled});
    };
    const bool loaded = ready && u.ammo > 0;
    add(Action::Move, mode == Mode::Move && ready, open && u.active() && (u.ap > 0 || u.stride > 0.5f));
    if (!setup.patrol) {
      add(Action::Fire, mode == Mode::Fire, loaded);
      add(Action::Suppress, mode == Mode::Suppress, loaded);
      add(Action::Overwatch, false, loaded);
      if (!u.is_vehicle()) {
        add(Action::Grenade, mode == Mode::Grenade, ready && u.grenades > 0);
      }
      if (u.medkits > 0) {
        add(Action::Medkit, false, ready);
      }
      add(Action::Reload, false, ready && u.ammo < u.weapon.magazine);
    }
    const ActionFace& end = k_action_faces[static_cast<int>(Action::EndTurn)];
    const bool waiting = others_moving() && !hurry;
    v.end_turn = {static_cast<int>(Action::EndTurn), end.icon, turn_side == Side::Player ? end.label : "Skip ahead", "Enter",
                  open && squad_spent(), open || waiting};
    return v;
  }

  /// The one thing to do next, when it isn't obvious from the screen.
  std::string next_step() {
    if (!player_input_open() || selected < 0) {
      return "";
    }
    if (points_matter() && mode == Mode::Move && hover_unit < 0 && !hover_route().ok()) {
      return "Hold the flags when the last turn ends";
    }
    switch (mode) {
      case Mode::Fire: return target >= 0 ? "Click the target again to shoot" : "Click an enemy to aim at";
      case Mode::Suppress: return "Click an enemy to pin down";
      case Mode::Grenade: return "Click where to throw the grenade";
      default: break;
    }
    if (squad_spent()) {
      return "Everyone has acted. End the turn.";
    }
    if (battle.turn() == 1 && action_stamp == 1) {
      return setup.patrol ? "Click the ground to move" : "Click the ground to move, or an enemy to shoot";
    }
    return "";
  }

  // What a click under the pointer would do.
  void draw_tip(Image& out) {
    hud::TipView v;
    V3 anchor;
    if (mode == Mode::Grenade && player_input_open() && selected >= 0) {
      if (!hover_on) {
        return;
      }
      const Pos at = hover_unit >= 0 && U(hover_unit).side == Side::Enemy ? U(hover_unit).pos : hover;
      int foes = 0, friends = 0;
      for (const auto& u : battle.units()) {
        if (u.active() && dist(u.pos, at) <= battle.blast_radius()) {
          (u.side == Side::Enemy ? foes : friends) += 1;
        }
      }
      const bool reach = dist(U(selected).pos, at) <= battle.grenade_range();
      v.icon = hud::Icon::Grenade;
      v.title = !reach ? "Too far to throw"
                : foes == 0 ? "Hits no enemy"
                : foes == 1 ? "Hits 1 enemy"
                            : "Hits " + std::to_string(foes) + " enemies";
      v.color = !reach ? tone::quiet : friends > 0 ? tone::bad : foes > 0 ? tone::good : tone::warn;
      if (reach && friends > 0) {
        v.note = "And " + std::to_string(friends) + " of your own";
      }
      anchor = world(at, 1.3f);
    } else if (hover_unit >= 0 && (hover_unit != selected || !player_input_open())) {
      const Unit& u = U(hover_unit);
      const bool foe = u.side == Side::Enemy;
      const std::string who = foe ? std::string(u.militia ? "Rebel " : "Enemy ") + role_text(u)
                              : u.side == Side::Allied ? std::string("Allied ") + role_text(u)
                                                       : hud::plain_name(u.name);
      v.title = who;
      v.icon = foe ? hud::Icon::Crosshair : hud::Icon::Shield;
      v.color = foe ? tone::foe : tone::own;
      if (foe && player_input_open() && selected >= 0) {
        const auto h = battle.hit_chance(selected, hover_unit);
        if (h.visible) {
          v.figure = std::to_string(h.percent) + "%";
          v.color = h.percent >= 60 ? tone::good : h.percent >= 35 ? tone::warn : tone::bad;
          v.note = u.is_vehicle()             ? "to hit"
                   : h.flanked                ? "to hit, from the side"
                   : h.cover == Cover::Full   ? "to hit, in good cover"
                   : h.cover == Cover::Half   ? "to hit, in some cover"
                                              : "to hit, in the open";
        } else {
          v.color = tone::quiet;
          v.note = "Can't see them from here";
        }
      } else if (u.side == Side::Allied) {
        v.note = "Fights on their own";
      } else if (u.side == Side::Player) {
        v.note = u.ap > 0 ? counted(u.ap, "action") + " left" : "No actions left";
      }
      const DUnit& d = du[static_cast<std::size_t>(hover_unit)];
      anchor = {d.x, 1.3f, d.z};
    } else if (const PathPlan& plan = hover_route(); plan.ok()) {
      const Pos stop = plan.path.back();
      const Unit& me = U(selected);
      const std::string way = std::to_string(std::max(1, metres(plan.length))) + " m";
      if (me.is_vehicle()) {
        v.icon = hud::Icon::Arrow;
        v.title = "Drive here";
      } else {
        const Cover c = battle.best_cover_at(stop);
        v.title = cover_text(c);
        v.color = cover_color(c);
      }
      const int left = me.ap - plan.ap_cost;
      v.note = way + ", " + (left > 0 ? counted(left, "action") + " left" : std::string("then no actions left"));
      anchor = world(stop, 0.9f);
    } else {
      return;
    }
    const float s = ui_scale();
    float sx, sy;
    to_screen(anchor, sx, sy);
    const RectI size = hud::tip_size(text, v, s);
    const int gap = static_cast<int>(26.f * s);
    const int edge = static_cast<int>(8.f * s);
    const auto clear = [&](int x, int y) {
      return y >= edge && y + size.h <= ui_h - edge &&
             std::none_of(covered.begin(), covered.end(), [&](const RectI& o) {
               return x < o.x + o.w && o.x < x + size.w && y < o.y + o.h && o.y < y + size.h;
             });
    };
    const int mid = static_cast<int>(sx) - size.w / 2;
    const int tries[][2] = {{mid, static_cast<int>(sy) - gap - size.h},
                            {static_cast<int>(sx) + 2 * gap, static_cast<int>(sy) - size.h / 2},
                            {static_cast<int>(sx) - 2 * gap - size.w, static_cast<int>(sy) - size.h / 2},
                            {mid, static_cast<int>(sy) + 3 * gap}};
    int x = tries[0][0], y = tries[0][1];
    for (const auto& t : tries) {
      const int tx = std::clamp(t[0], edge, std::max(edge, ui_w - edge - size.w));
      if (clear(tx, t[1])) {
        x = tx;
        y = t[1];
        break;
      }
    }
    hud::paint_tip(out, text, v, x, y, s);
  }

  [[nodiscard]] hud::CardView pause_card() const {
    hud::CardView v;
    v.title = "Paused";
    v.buttons.push_back({k_resume, "Keep playing", "", true});
    if (setup.patrol) {
      v.buttons.push_back({k_leave, "Back to the map", "", false});
      return v;
    }
    v.buttons.push_back({k_auto, "Auto-resolve", "Your officers finish the battle", false});
    v.buttons.push_back({k_leave, "Retreat", setup.player_is_attacker ? "Call off the attack" : "Give up " + place(), false});
    return v;
  }

  [[nodiscard]] hud::CardView result_card() const {
    const EngagementResult r = battle.result(!auto_resolved);
    const bool attacking = setup.player_is_attacker;
    const bool draw = r.outcome == Outcome::Inconclusive;
    const bool won = !draw && (r.outcome == Outcome::AttackerWon) == attacking;
    hud::CardView v;
    v.sides = true;
    v.title = won ? "Victory" : draw ? "Stalemate" : "Defeat";
    v.color = won ? tone::good : draw ? tone::warn : tone::foe;
    v.subtitle = draw        ? "Neither side gave way"
                 : won       ? (attacking ? "You took " : "You held ") + place()
                 : attacking ? "The attack on " + place() + " failed"
                             : "You lost " + place();
    const hud::ResultSide a{setup.attacker.display_name, r.attacker_killed, r.attacker_wounded, r.attacker_vehicles_lost};
    const hud::ResultSide d{setup.defender.display_name, r.defender_killed, r.defender_wounded, r.defender_vehicles_lost};
    v.mine = attacking ? a : d;
    v.theirs = attacking ? d : a;
    v.buttons.push_back({k_finish, "Back to the map", "", true});
    return v;
  }
};

BattleScreen::BattleScreen(const EngagementSetup& setup)
    : impl_(std::make_unique<Impl>(setup)) {}

BattleScreen::~BattleScreen() = default;

void BattleScreen::update(const BattleInput& input, double dt) { impl_->update(input, dt); }

void BattleScreen::render(gsg::draw::Image& out) { impl_->render(out); }

void BattleScreen::set_gpu_mode(bool on) { impl_->renderer.set_gpu_record(on); }

bool BattleScreen::gpu_mode() const { return impl_->renderer.gpu_record(); }

const GpuStaticScene& BattleScreen::gpu_static_scene() { return impl_->renderer.gpu_static(); }

const GpuFrame& BattleScreen::gpu_frame() const { return impl_->renderer.gpu_frame(); }

bool BattleScreen::animating() const {
  return !impl_->queue.empty() || !impl_->tracers.empty() || !impl_->floaters.empty() ||
         !impl_->blasts.empty() || impl_->follow || impl_->toast_t > 0.f || impl_->banner_t > 0.f;
}

bool BattleScreen::done() const { return impl_->is_done; }

EngagementResult BattleScreen::result() const {
  return impl_->battle.result(!impl_->auto_resolved);
}

void BattleScreen::debug_select(int roster_slot) {
  const auto squad = impl_->battle.player_squad();
  if (roster_slot >= 1 && roster_slot <= static_cast<int>(squad.size())) {
    impl_->selected = squad[static_cast<std::size_t>(roster_slot - 1)];
  }
}

void BattleScreen::debug_hover(float x, float y) {
  impl_->hover = {x, y};
  impl_->hover_on = true;
  impl_->hover_unit = -1;
  // Place the virtual mouse over that spot.
  const auto& cam = impl_->renderer.frame_camera();
  const V3 s = cam.project(world({x, y}));
  impl_->mouse_x = static_cast<int>(s.x);
  impl_->mouse_y = static_cast<int>(s.y);
}

void BattleScreen::debug_center_on_squad() { impl_->center_on_squad(); }

void BattleScreen::debug_hover_cover() {
  Impl& m = *impl_;
  m.ensure_reach();
  float best = -1e9f;
  Pos pick{-1.f, -1.f};
  const Unit& su = m.U(m.selected);
  for (const auto& [p, c] : m.cover_marks) {
    const float d = dist(p, su.pos);
    const float score = static_cast<float>(static_cast<int>(c)) * 4.f + std::min(d, 6.f) * 1.5f + (p.x - p.y) * 0.1f;
    if (score > best) {
      best = score;
      pick = p;
    }
  }
  if (pick.x >= 0.f) {
    debug_hover(pick.x, pick.y);
  }
}

}  // namespace gsg::tactical
