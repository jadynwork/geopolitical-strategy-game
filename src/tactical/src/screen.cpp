#include "gsg/tactical/screen.hpp"

#include "gsg/tactical/battle.hpp"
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
namespace hc = hud::color;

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

const char* action_label(Action a, int fire_ap) {
  static char buf[32];
  switch (a) {
    case Action::Move: return "MOVE";
    case Action::Fire:
      std::snprintf(buf, sizeof(buf), "FIRE (%d AP)", std::max(1, fire_ap));
      return buf;
    case Action::Overwatch: return "OVERWATCH";
    case Action::Suppress: return "SUPPRESS";
    case Action::Grenade: return "FRAG GRENADE";
    case Action::Medkit: return "MEDKIT";
    case Action::Reload: return "RELOAD";
    case Action::EndTurn: return "END TURN";
    default: return "";
  }
}

hud::Icon action_icon(Action a) {
  switch (a) {
    case Action::Move: return hud::Icon::Arrow;
    case Action::Fire: return hud::Icon::Crosshair;
    case Action::Overwatch: return hud::Icon::Eye;
    case Action::Suppress: return hud::Icon::Burst;
    case Action::Grenade: return hud::Icon::Grenade;
    case Action::Medkit: return hud::Icon::Medkit;
    case Action::Reload: return hud::Icon::Reload;
    default: return hud::Icon::Clock;
  }
}

std::string upper(std::string s) {
  for (auto& c : s) {
    if (c >= 'a' && c <= 'z') {
      c = static_cast<char>(c - 'a' + 'A');
    }
  }
  return s;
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
  BattleScreenOptions opt;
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
  bool show_squad = false;
  bool show_menu = false;
  bool is_done = false;
  bool auto_resolved = false;
  std::string banner = "PLAYER TURN - SQUAD ACTIONS";
  float banner_flash = 0.f;
  std::string toast;
  float toast_t = 0.f;
  float clock = 0.f;
  int zoom_level = 1;
  float ambient_timer = 0.5f;
  std::uint32_t ambient_seed = 12345u;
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
  double frame_ms = 0.0;
  double fps = 60.0;
  std::chrono::steady_clock::time_point last_frame = std::chrono::steady_clock::now();

  // Hit rectangles from the last render.
  RectI btn_auto, btn_squad, btn_menu;
  // This frame's HUD panels and the unit labels placed so far: labels keep
  // clear of both (draw_unit_labels).
  std::vector<RectI> hud_rects;
  std::vector<RectI> placed_labels;
  // While set, draw_tooltip only measures its box (into tooltip_box) so unit
  // labels can step around it instead of peeking out from under it.
  bool tooltip_measure_only = false;
  RectI tooltip_box{};
  RectI action_btn[static_cast<int>(Action::Count)];
  std::vector<std::pair<RectI, int>> roster_btns;
  RectI menu_resume, menu_retreat, menu_auto, result_btn;
  int ui_w = 1280, ui_h = 720;

  Impl(const EngagementSetup& s, BattleScreenOptions o)
      : setup(s), opt(std::move(o)), battle(s) {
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
        c = gfx::lerp(c, e, 0.32f);
      }
      // Slide the view so the squad sits above the roster bar and its move
      // grid stays visible.
      const gfx::Camera& cam = renderer.camera;
      const V3 toward_viewer{std::sin(cam.yaw), 0.f, std::cos(cam.yaw)};
      const float du_px = gfx::dot(toward_viewer, cam.up()) * cam.zoom;
      if (std::fabs(du_px) > 1e-3f) {
        const float lift = static_cast<float>(cam.height) * 0.075f;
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
      const int sz = 96;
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
        cam.zoom = 33.f;
        cam.target = {0.05f, 0.42f, 0.f};
      } else {
        gfx::SoldierPose pose;
        pose.aim = 0.f;
        gfx::build_soldier(m, soldier_look(u), pose);
        cam.yaw = 1.2f;
        cam.pitch = 0.1f;
        cam.zoom = 262.f;
        cam.target = {0.02f, 0.83f, 0.f};
      }
      gfx::Light light;
      light.to_sun = gfx::normalize(V3{0.6f, 0.6f, 0.5f});
      light.sun = light.sun * 0.78f;
      light.sky = gfx::rgb(150, 165, 185) * 0.85f;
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
        selected = id;
        mode = Mode::Move;
        target = -1;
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
      }
      return;
    }
    if (!player_input_open() || selected < 0) {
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
          auto vis = battle.visible_targets(selected);
          if (vis.empty()) {
            say("No targets in sight");
            mode = Mode::Move;
          } else {
            target = vis.front();
          }
        }
        break;
      case Action::Overwatch:
        after_action(battle.set_overwatch(selected));
        break;
      case Action::Suppress:
        mode = Mode::Suppress;
        if (battle.visible_targets(selected).empty()) {
          say("No targets in sight");
          mode = Mode::Move;
        }
        break;
      case Action::Grenade:
        if (U(selected).grenades <= 0) {
          say("No grenades left");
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
  }

  bool click_hud(int mx, int my) {
    if (battle.finished() && queue.empty()) {
      if (result_btn.contains(mx, my)) {
        is_done = true;
      }
      return true;
    }
    if (show_menu) {
      if (menu_resume.contains(mx, my)) {
        show_menu = false;
      } else if (menu_retreat.contains(mx, my)) {
        show_menu = false;
        if (setup.patrol) {
          is_done = true;  // nothing to concede: just go back to the map
          return true;
        }
        battle.retreat_player();
        pull_events();
      } else if (menu_auto.contains(mx, my)) {
        show_menu = false;
        auto_resolve_now();
      }
      return true;
    }
    if (btn_auto.contains(mx, my)) {
      auto_resolve_now();
      return true;
    }
    if (btn_squad.contains(mx, my)) {
      show_squad = !show_squad;
      return true;
    }
    if (btn_menu.contains(mx, my)) {
      show_menu = true;
      return true;
    }
    for (int i = 0; i < static_cast<int>(Action::Count); ++i) {
      if (action_btn[i].contains(mx, my)) {
        do_action(static_cast<Action>(i));
        return true;
      }
    }
    for (const auto& [r, id] : roster_btns) {
      if (r.contains(mx, my)) {
        if (U(id).active()) {
          selected = id;
          mode = Mode::Move;
          target = -1;
          follow = true;
          follow_to = {du[static_cast<std::size_t>(id)].x, 0.f, du[static_cast<std::size_t>(id)].z};
        }
        return true;
      }
    }
    // Panels swallow clicks.
    return my < static_cast<int>(40.f * ui_scale()) ||
           my > ui_h - static_cast<int>(150.f * ui_scale());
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
        selected = h.id;
        mode = Mode::Move;
        target = -1;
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

  // Panels and text keep the same share of the screen at any window size,
  // up to 4K and beyond, like the strategy screens (gsg::ui::scale_for_window).
  float ui_scale() const {
    return std::clamp(static_cast<float>(ui_h) / 930.f, 0.74f, 3.2f);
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
        do_action(Action::EndTurn);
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
        banner = e.side == Side::Player ? "PLAYER TURN - SQUAD ACTIONS"
                 : e.side == Side::Allied ? "ALLIED TURN - 3RD INF. CO. (AI)"
                                          : "ENEMY ACTIVITY";
        banner_flash = 1.f;
        if (e.side == Side::Player) {
          const auto squad = battle.player_squad();
          if (selected < 0 || !U(selected).active()) {
            select_next();
          }
          // Re-centre on the squad when the player's turn comes back.
          (void)squad;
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
        floaters.push_back({unit_world(e.unit, 1.1f), "OVERWATCH", hc::cyan, 0.f});
        break;
      case BattleEvent::Kind::Reload:
        floaters.push_back({unit_world(e.unit, 1.1f), "RELOADING", hc::text, 0.f});
        break;
      case BattleEvent::Kind::Heal:
        floaters.push_back({unit_world(e.target, 1.1f), "+" + std::to_string(e.damage) + " HP", hc::green, 0.f});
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
          std::string s = (e.crit ? "CRIT -" : "-") + std::to_string(e.damage);
          floaters.push_back({unit_world(e.target, 1.0f), s, e.crit ? hc::amber : hc::red, 0.f});
          if (e.killed) {
            td.alive = false;
            floaters.push_back({unit_world(e.target, 1.3f), "KIA", hc::red, -0.15f});
          }
        } else {
          floaters.push_back({unit_world(e.target, 1.0f), "MISSED", hc::text, 0.f});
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

  // Cosmetic fire from the rest of the company battle around the squad
  // (allied and enemy AI units trading shots). No rules effect.
  void ambient_fire() {
    std::vector<int> shooters;
    for (const auto& u : battle.units()) {
      if (u.active() && u.side != Side::Player && du[static_cast<std::size_t>(u.id)].alive) {
        shooters.push_back(u.id);
      }
    }
    if (shooters.empty()) {
      return;
    }
    ambient_seed = ambient_seed * 1664525u + 1013904223u;
    const int id = shooters[(ambient_seed >> 8) % shooters.size()];
    const auto vis = battle.visible_targets(id);
    if (vis.empty()) {
      return;
    }
    BattleEvent e;
    e.unit = id;
    e.target = vis[(ambient_seed >> 16) % vis.size()];
    e.side = U(id).side;
    e.hit = false;
    e.chance = static_cast<int>(ambient_seed % 97);
    take_aim(id, unit_world(e.target, 0.f));
    spawn_shot_fx(e);
  }

  void animate(float dt) {
    ambient_timer -= dt;
    if (ambient_timer <= 0.f && !battle.finished()) {
      ambient_fire();
      ambient_seed = ambient_seed * 1664525u + 1013904223u;
      ambient_timer = 0.35f + static_cast<float>((ambient_seed >> 10) % 700) / 1000.f;
    }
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
    banner_flash = std::max(0.f, banner_flash - dt * 1.5f);
    toast_t = std::max(0.f, toast_t - dt);

    float budget = dt;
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
        floaters.push_back({unit_world(e.target, 1.1f), "SUPPRESSED", hc::amber, 0.f});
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
    const auto now = std::chrono::steady_clock::now();
    const double since = std::chrono::duration<double, std::milli>(now - last_frame).count();
    last_frame = now;
    if (since > 0.0) {
      fps = fps * 0.9 + (1000.0 / since) * 0.1;
    }
    const auto t0 = std::chrono::steady_clock::now();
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
    draw_floaters(out);
    // Panels first, then the unit labels placed around them, then anything
    // that pops up over both (tooltips, lists, menus).
    draw_hud(out);
    tooltip_box = {};
    tooltip_measure_only = true;
    draw_tooltip(out);
    tooltip_measure_only = false;
    if (tooltip_box.w > 0) {
      hud_rects.push_back(tooltip_box);
    }
    draw_unit_labels(out);
    draw_hud_overlays(out);
    frame_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  }

  void draw_ground_overlays() {
    const Col cyan = gfx::rgb(80, 210, 245);
    // Control points.
    {
      Mesh m;
      const auto state = battle.control_state();
      for (std::size_t i = 0; i < battle.map().control_points.size(); ++i) {
        const Col c = state[i] > 0 ? gfx::rgb(80, 210, 245) : state[i] < 0 ? gfx::rgb(240, 80, 60) : gfx::rgb(220, 220, 220);
        const V3 cp = world(center_of(battle.map().control_points[i].at), 0.02f);
        ground_ring(m, cp, 0.55f, 0.03f, c, 32);
        ground_ring(m, cp, 0.38f, 0.02f, c, 32);
      }
      renderer.draw_overlay(m, 0.5f, false);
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
          ground_ring(glow, c, r, sel ? 0.09f : 0.06f, cyan);
          ground_ring(core, c, r, 0.018f, gfx::rgb(200, 245, 255));
          if (sel) {
            ground_ring(core, c, r + 0.12f, 0.012f, cyan);
          }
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
    const float s = ui_scale();
    for (const auto& f : floaters) {
      if (f.t < 0.f) {
        continue;
      }
      float x, y;
      to_screen(f.p, x, y);
      y -= f.t * 40.f;
      const int a = static_cast<int>(255.f * std::clamp(1.3f - f.t, 0.f, 1.f));
      const int px = static_cast<int>(18.f * s);
      const int w = text.width(f.text, px);
      text.draw(out, static_cast<int>(x) - w / 2 + 1, static_cast<int>(y) + 1, f.text, px, Rgba{0, 0, 0, static_cast<std::uint8_t>(a * 0.7f)}, true);
      text.draw(out, static_cast<int>(x) - w / 2, static_cast<int>(y), f.text, px, with_alpha(f.c, a), true);
    }
  }

  // Name plate with an icon tile on the left, like the reference: dark plate,
  // coloured icon block.
  void plate(Image& out, int x, int y, const std::string& l1, const std::string& l2,
             hud::Icon ic, Rgba accent, Rgba plate_bg, Rgba text_c, bool strong,
             bool icon_block = true) {
    const float s = ui_scale();
    const int px1 = static_cast<int>(15.f * s);
    const int px2 = static_cast<int>(13.f * s);
    const int pad = static_cast<int>(6.f * s);
    const int lh1 = text.height(px1);
    const int lh2 = l2.empty() ? 0 : text.height(px2);
    const int h = pad + lh1 + lh2 + pad - 2;
    const int iw = h;
    const int tw = std::max(text.width(l1, px1), l2.empty() ? 0 : text.width(l2, px2));
    const int w = iw + pad + tw + pad + 2;
    x = std::clamp(x, 4, std::max(4, out.width() - w - 4));
    y = std::clamp(y, static_cast<int>(40.f * s), std::max(0, out.height() - h - 4));
    // Keep clear of the HUD panels and of labels already placed: try the
    // spot, then a step below and above; a label with nowhere to go is left
    // out unless it is the selected or targeted unit (fix log audit: labels
    // were drawn under the panels and on top of each other).
    {
      const auto hits = [&](int ty) {
        const RectI r{x, ty, w, h};
        const auto overlap = [&](const RectI& o) {
          return r.x < o.x + o.w && o.x < r.x + r.w && r.y < o.y + o.h && o.y < r.y + r.h;
        };
        return std::any_of(hud_rects.begin(), hud_rects.end(), overlap) ||
               std::any_of(placed_labels.begin(), placed_labels.end(), overlap);
      };
      const int step = h + static_cast<int>(3.f * s);
      const int tries[] = {0, step, -step, 2 * step, -2 * step};
      bool found = false;
      for (const int dy : tries) {
        const int ty = y + dy;
        if (ty < 0 || ty + h > out.height()) {
          continue;
        }
        if (!hits(ty)) {
          y = ty;
          found = true;
          break;
        }
      }
      if (!found && !strong) {
        return;
      }
      placed_labels.push_back({x, y, w, h});
    }
    hud::fill(out, {x, y, w, h}, plate_bg);
    hud::frame(out, {x, y, w, h}, with_alpha(accent, strong ? 255 : 150));
    if (icon_block) {
      hud::fill(out, {x, y, iw, h}, with_alpha(accent, 235));
      hud::icon(out, ic, x + iw / 5, y + h / 5, iw * 3 / 5, Rgba{10, 18, 26, 255});
    } else {
      hud::icon(out, ic, x + iw / 8, y + h / 8, iw * 3 / 4, accent);
    }
    text.draw(out, x + iw + pad, y + pad - 2, l1, px1, text_c, true);
    if (!l2.empty()) {
      text.draw(out, x + iw + pad, y + pad - 2 + lh1, l2, px2, with_alpha(text_c, 200));
    }
  }

  // Shields on the cover the selected unit can take this action, so good
  // positions read at a glance.
  void draw_cover_markers(Image& out) {
    if (mode != Mode::Move || !player_input_open() || selected < 0) {
      return;
    }
    ensure_reach();
    const PathPlan& plan = hover_route();
    const float z = renderer.frame_camera().zoom;
    for (const auto& [p, c] : cover_marks) {
      if (plan.ok() && dist(plan.path.back(), p) < 0.9f) {
        continue;  // the destination has its own markers
      }
      float sx, sy;
      to_screen(world(p, 0.05f), sx, sy);
      const int sz = std::max(10, static_cast<int>(z * (c == Cover::Full ? 0.27f : 0.22f)));
      const Rgba col = c == Cover::Full ? Rgba{150, 230, 255, 235} : Rgba{215, 235, 245, 180};
      hud::icon(out, hud::Icon::Shield, static_cast<int>(sx) - sz / 2 + 1, static_cast<int>(sy) - sz / 2 + 1, sz,
                Rgba{0, 20, 30, 110});
      hud::icon(out, hud::Icon::Shield, static_cast<int>(sx) - sz / 2, static_cast<int>(sy) - sz / 2, sz, col);
    }
  }

  void draw_unit_labels(Image& out) {
    placed_labels.clear();
    std::vector<std::string> groups_done;
    const float zoom = renderer.frame_camera().zoom;
    for (const auto& u : battle.units()) {
      const DUnit& d = du[static_cast<std::size_t>(u.id)];
      if (!d.alive || d.routed) {
        continue;
      }
      float sx, sy;
      const float hgt = u.is_vehicle() ? 1.1f : 1.05f - 0.25f * d.crouch;
      to_screen({d.x, hgt, d.z}, sx, sy);
      // Only label units that are on screen.
      if (sx < 0.f || sy < 0.f || sx > static_cast<float>(ui_w) || sy > static_cast<float>(ui_h)) {
        continue;
      }
      const int x = static_cast<int>(sx + zoom * 0.18f);
      const int y = static_cast<int>(sy - zoom * 0.5f);
      char num[8];
      if (u.side == Side::Player) {
        std::snprintf(num, sizeof(num), "%02d ", u.number);
        const hud::Icon ic = u.role == UnitRole::Medic ? hud::Icon::Medic
                             : u.role == UnitRole::Marksman ? hud::Icon::Crosshair
                                                            : hud::Icon::Shield;
        const bool sel = u.id == selected;
        plate(out, x, y, num + u.name, "(" + std::string(role_name(u.role)) + ")", ic,
              sel ? hc::cyan : Rgba{120, 190, 220, 255}, Rgba{10, 22, 32, 215}, hc::text, sel);
      } else if (u.side == Side::Allied) {
        if (std::find(groups_done.begin(), groups_done.end(), u.group) != groups_done.end()) {
          continue;
        }
        groups_done.push_back(u.group);
        const std::string l1 = u.is_vehicle() ? u.group : "3RD INF. CO. //";
        const std::string l2 = u.is_vehicle() ? "(FIRE SUPPORT)" : u.group + " (AI)";
        plate(out, x, y, l1, l2, u.is_vehicle() ? hud::Icon::Truck : hud::Icon::Chevrons,
              hc::ally_green, Rgba{8, 26, 22, 215}, Rgba{200, 245, 215, 255}, false, false);
      } else {
        std::string l1 = u.group;
        std::string l2;
        if (u.group == "REBEL MILITIA" || u.group == "ENEMY INFANTRY") {
          l2 = "[" + std::string(role_name(u.role)) + "]";
        }
        const bool targeted = u.id == target || u.id == hover_unit;
        plate(out, x, y, l1, l2, hud::Icon::Warning, hc::red,
              targeted ? Rgba{70, 14, 12, 235} : Rgba{36, 10, 10, 215}, Rgba{255, 150, 140, 255},
              targeted, false);
      }
    }
  }

  // --- HUD -------------------------------------------------------------------

  void button(Image& out, RectI r, const std::string& label, bool active, bool hot,
              int px, hud::Icon* ic = nullptr, bool enabled = true) {
    const Rgba bg = active ? Rgba{22, 70, 96, 235} : hot ? Rgba{24, 44, 60, 235} : Rgba{12, 24, 36, 225};
    hud::fill(out, r, bg);
    hud::frame(out, r, active ? hc::edge_bright : hot ? Rgba{110, 170, 200, 255} : hc::edge);
    const int th = text.height(px);
    int x = r.x + 10;
    if (ic != nullptr) {
      const int isz = static_cast<int>(static_cast<float>(th) * 0.95f);
      hud::icon(out, *ic, x, r.y + (r.h - isz) / 2, isz, enabled ? hc::cyan : hc::muted);
      x += isz + 8;
    } else {
      x = r.x + (r.w - text.width(label, px)) / 2;
    }
    text.draw(out, x, r.y + (r.h - th) / 2, label, px, enabled ? hc::text : hc::muted);
  }

  void draw_hud(Image& out) {
    const float s = ui_scale();
    const int W = out.width();
    const int H = out.height();
    const int px = static_cast<int>(15.f * s);
    const int px_big = static_cast<int>(17.f * s);
    const auto result = battle.result(!auto_resolved);
    const bool attacker = setup.player_is_attacker;
    const ForceDesc& mine = attacker ? setup.attacker : setup.defender;
    const int my_killed = attacker ? result.attacker_killed : result.defender_killed;
    const int my_wounded = attacker ? result.attacker_wounded : result.defender_wounded;
    const int my_veh_lost = attacker ? result.attacker_vehicles_lost : result.defender_vehicles_lost;
    const float territory = attacker ? result.territory_secured01 : 1.f - result.territory_secured01;

    // Top bar.
    const int top_h = static_cast<int>(34.f * s);
    hud_rects.clear();
    hud_rects.push_back({0, 0, W, top_h});
    hud::fill(out, {0, 0, W, top_h}, Rgba{8, 16, 24, 240});
    hud::fill(out, {0, top_h - 1, W, 1}, hc::edge);
    const int ty = (top_h - text.height(px)) / 2;
    text.draw(out, static_cast<int>(14 * s), ty, opt.build_label, px, hc::text);
    static const char* const k_setting[] = {"CITY STREETS",       "OPEN DESERT",     "WOODLAND",
                                             "FARMLAND",           "MOUNTAIN PASS",   "INDUSTRIAL OUTSKIRTS",
                                             "JUNGLE",             "ARCTIC TUNDRA",   "COASTLINE"};
    const auto ti = static_cast<std::size_t>(setup.terrain);
    const std::string setting = ti < std::size(k_setting) ? k_setting[ti] : "OPEN GROUND";
    const std::string center = upper(setup.sector_name) + " // " + setting + (setup.patrol ? " // PATROL - NO CONTACT" : " // COMPANY ENGAGEMENT");
    text.draw(out, (W - text.width(center, px)) / 2, ty, center, px, hc::text);
    char right[160];
    std::snprintf(right, sizeof(right), "CPU %.1f ms // %d FPS // PLAYER: %s", frame_ms,
                  static_cast<int>(std::lround(std::min(fps, 999.0))), opt.player_label.c_str());
    text.draw(out, W - text.width(right, px) - static_cast<int>(14 * s), ty, right, px, hc::text);

    // Turn banner (trapezoid tab under the top bar).
    {
      const int bw = text.width(banner, px_big) + static_cast<int>(70 * s);
      const int bh = static_cast<int>(40.f * s);
      const float bx = static_cast<float>(W - bw) / 2.f;
      const float by = static_cast<float>(top_h);
      const float cut = 18.f * s;
      const float pts[] = {bx, by, bx + static_cast<float>(bw), by, bx + static_cast<float>(bw) - cut, by + static_cast<float>(bh), bx + cut, by + static_cast<float>(bh)};
      const bool enemy = banner.rfind("ENEMY", 0) == 0;
      hud_rects.push_back({static_cast<int>(bx), static_cast<int>(by), bw, bh});
      hud::polygon(out, pts, 4, Rgba{10, 26, 38, 235});
      const Rgba edge = enemy ? hc::red : hc::edge_bright;
      hud::line(out, bx + cut, by + static_cast<float>(bh), bx + static_cast<float>(bw) - cut, by + static_cast<float>(bh), edge, 2.f);
      hud::line(out, bx, by, bx + cut, by + static_cast<float>(bh), edge, 1.5f);
      hud::line(out, bx + static_cast<float>(bw), by, bx + static_cast<float>(bw) - cut, by + static_cast<float>(bh), edge, 1.5f);
      const Rgba tc = banner_flash > 0.f ? Rgba{255, 255, 255, 255} : (enemy ? Rgba{255, 170, 160, 255} : Rgba{150, 230, 250, 255});
      text.draw(out, static_cast<int>(bx) + (bw - text.width(banner, px_big)) / 2,
                static_cast<int>(by) + (bh - text.height(px_big)) / 2, banner, px_big, tc, true);
    }

    // Top-right buttons.
    {
      const int bh = static_cast<int>(36.f * s);
      const int y = top_h + static_cast<int>(14 * s);
      const int gap = static_cast<int>(8 * s);
      const int pad = static_cast<int>(26 * s);
      const int w3 = text.width("ESC MENU", px) + pad;
      const int w2 = text.width("SQUAD LIST", px) + pad;
      const int w1 = text.width("AUTO-RESOLVE REMAINING", px) + pad;
      int x = W - static_cast<int>(14 * s) - w3;
      btn_menu = {x, y, w3, bh};
      x -= gap + w2;
      btn_squad = {x, y, w2, bh};
      x -= gap + w1;
      if (setup.patrol) {
        btn_auto = {};  // nothing to resolve on a patrol
      } else {
        btn_auto = {x, y, w1, bh};
        button(out, btn_auto, "AUTO-RESOLVE REMAINING", false, btn_auto.contains(mouse_x, mouse_y), px);
      }
      button(out, btn_squad, "SQUAD LIST", show_squad, btn_squad.contains(mouse_x, mouse_y), px);
      button(out, btn_menu, "ESC MENU", show_menu, btn_menu.contains(mouse_x, mouse_y), px);
      hud_rects.push_back({x, y, W - x, bh});
    }

    // Company strength (top-left).
    {
      const int x = static_cast<int>(14 * s);
      const int y = top_h + static_cast<int>(70 * s);
      const std::string title = "COMPANY STRENGTH: " + mine.display_name + " (Allied)";
      char l2[128];
      const int active = std::max(0, mine.troops - my_killed - my_wounded);
      std::snprintf(l2, sizeof(l2), "%d / %d Troops Active \xE2\x80\xA2 %d Platoon Vehicles", active,
                    mine.troops, std::max(0, std::min(mine.vehicles, 2) - my_veh_lost));
      char l3[64];
      std::snprintf(l3, sizeof(l3), "%d KIA, %d WIA", my_killed, my_wounded);
      const int w = std::max(text.width(title, px_big), text.width(l2, px)) + static_cast<int>(30 * s);
      const int lh = text.height(px) + static_cast<int>(4 * s);
      const int h = static_cast<int>(16 * s) + text.height(px_big) + static_cast<int>(14 * s) + lh * 2;
      hud_rects.push_back({x, y, w, h});
      hud::panel(out, {x, y, w, h});
      int cy = y + static_cast<int>(10 * s);
      text.draw(out, x + static_cast<int>(14 * s), cy, title, px_big, hc::text, true);
      cy += text.height(px_big) + static_cast<int>(6 * s);
      hud::fill(out, {x + static_cast<int>(14 * s), cy, w - static_cast<int>(28 * s), 1}, hc::edge);
      cy += static_cast<int>(8 * s);
      text.draw(out, x + static_cast<int>(14 * s), cy, l2, px, hc::text);
      cy += lh;
      text.draw(out, x + static_cast<int>(14 * s), cy, l3, px, hc::red);
    }

    // Strategic feedback (top-right).
    {
      const int w = static_cast<int>(440 * s);
      const int x = W - w - static_cast<int>(14 * s);
      const int y = top_h + static_cast<int>(70 * s);
      const int lh = text.height(px) + static_cast<int>(5 * s);
      const int h = static_cast<int>(22 * s) + text.height(px_big) + lh * 4 + static_cast<int>(10 * s);
      hud_rects.push_back({x, y, w, h});
      hud::panel(out, {x, y, w, h});
      int cy = y + static_cast<int>(10 * s);
      const int lx = x + static_cast<int>(14 * s);
      text.draw(out, lx, cy, "STRATEGIC FEEDBACK", px_big, hc::text, true);
      cy += text.height(px_big) + static_cast<int>(6 * s);
      hud::fill(out, {lx, cy, w - static_cast<int>(28 * s), 1}, hc::edge);
      cy += static_cast<int>(8 * s);
      int adv = text.draw(out, lx, cy, "FEEDBACK TO STRATEGIC GAME: ", px, hc::text);
      text.draw(out, lx + adv, cy, setup.patrol ? "OFF (PATROL)" : auto_resolved ? "AUTO-RESOLVED" : "ACTIVE", px, setup.patrol ? hc::text : hc::green);
      cy += lh;
      adv = text.draw(out, lx, cy, "Casualties: ", px, hc::text);
      char cas[96];
      if (opt.army_strength > 0.0 && opt.strength_per_soldier > 0.0) {
        // Share of national army strength, as the sim takes it: the killed
        // leave national strength, the wounded return to their company.
        std::snprintf(cas, sizeof(cas), "%d KIA, %d WIA (-%.2f%% Army Strength)", my_killed, my_wounded,
                      100.0 * static_cast<double>(my_killed) * opt.strength_per_soldier / opt.army_strength);
      } else {
        std::snprintf(cas, sizeof(cas), "%d KIA, %d WIA (-%.1f%% Company)", my_killed, my_wounded,
                      100.0 * static_cast<double>(my_killed + my_wounded) / std::max(1, mine.troops));
      }
      text.draw(out, lx + adv, cy, cas, px, hc::red);
      cy += lh;
      char eq[64];
      std::snprintf(eq, sizeof(eq), "Lost Equipment: %d", my_veh_lost);
      text.draw(out, lx, cy, eq, px, hc::text);
      cy += lh;
      char terr[96];
      std::snprintf(terr, sizeof(terr), "Ground Secured: %d%%", static_cast<int>(std::lround(territory * 100.f)));
      text.draw(out, lx, cy, terr, px, hc::text);
    }

    draw_roster(out);
    draw_action_bar(out);
    draw_detail(out);
    // The bottom band (squad cards, actions, unit detail) keeps labels out.
    {
      const int band_y = H - static_cast<int>(52 * s) - static_cast<int>(96 * s) - static_cast<int>(10 * s);
      hud_rects.push_back({0, band_y, W, H - band_y});
    }
    (void)H;
  }

  // Pop-ups drawn over the panels and the unit labels.
  void draw_hud_overlays(Image& out) {
    const float s = ui_scale();
    const int W = out.width();
    const int px = static_cast<int>(15.f * s);
    const int top_h = static_cast<int>(34.f * s);
    const auto result = battle.result(!auto_resolved);
    draw_tooltip(out);

    if (show_squad) {
      draw_squad_list(out);
    }
    if (toast_t > 0.f && !toast.empty()) {
      const int tw = text.width(toast, px) + static_cast<int>(30 * s);
      const int th = text.height(px) + static_cast<int>(16 * s);
      const RectI r{(W - tw) / 2, top_h + static_cast<int>(54 * s), tw, th};
      hud::panel(out, r, Rgba{30, 20, 10, 230}, hc::amber);
      text.draw(out, r.x + static_cast<int>(15 * s), r.y + static_cast<int>(8 * s), toast, px, hc::amber);
    }
    if (show_menu) {
      draw_menu(out);
    }
    if (battle.finished() && queue.empty()) {
      draw_result(out, result);
    }
  }

  void draw_roster(Image& out) {
    const float s = ui_scale();
    const int H = out.height();
    const auto squad = battle.player_squad();
    roster_btns.clear();
    const int cw = static_cast<int>(134 * s);
    const int ch = static_cast<int>(96 * s);
    const int gap = static_cast<int>(6 * s);
    const int y = H - static_cast<int>(52 * s) - ch - static_cast<int>(10 * s);
    int x = static_cast<int>(14 * s);
    const int px = static_cast<int>(13 * s);
    for (std::size_t i = 0; i < squad.size(); ++i) {
      const Unit& u = U(squad[i]);
      const DUnit& d = du[static_cast<std::size_t>(u.id)];
      const RectI r{x, y, cw, ch};
      roster_btns.push_back({r, u.id});
      const bool sel = u.id == selected;
      const bool dead = !d.alive;
      hud::fill(out, r, sel ? Rgba{18, 52, 72, 235} : Rgba{10, 20, 30, 225});
      hud::frame(out, r, sel ? hc::edge_bright : hc::edge, sel ? 2 : 1);
      char l1[64];
      std::snprintf(l1, sizeof(l1), "%02d %s", u.number, u.name.c_str());
      const int pad = static_cast<int>(7 * s);
      text.draw(out, x + pad, y + pad - 2, l1, px, dead ? hc::muted : hc::text, true);
      text.draw(out, x + pad, y + pad - 2 + text.height(px), "(" + std::string(role_name(u.role)) + ")", px, hc::muted);
      // Portrait.
      const int ps = static_cast<int>(48 * s);
      const int py = y + ch - ps - pad;
      if (i < portraits.size()) {
        const Image& p = portraits[i];
        for (int yy = 0; yy < ps; ++yy) {
          for (int xx = 0; xx < ps; ++xx) {
            Rgba c = p.get(xx * p.width() / ps, yy * p.height() / ps);
            if (dead) {
              const int g = (c.r + c.g + c.b) / 6;
              c = {static_cast<std::uint8_t>(g + 30), static_cast<std::uint8_t>(g), static_cast<std::uint8_t>(g), 255};
            }
            out.set(x + pad + xx, py + yy, c);
          }
        }
        hud::frame(out, {x + pad, py, ps, ps}, hc::edge);
      }
      const int ix = x + pad + ps + static_cast<int>(8 * s);
      const int isz = static_cast<int>(12 * s);
      if (dead) {
        text.draw(out, ix, py + static_cast<int>(10 * s), "KIA", static_cast<int>(16 * s), hc::red, true);
      } else {
        hud::icon(out, hud::Icon::Plus, ix, py + static_cast<int>(2 * s), isz, hc::green);
        char ap[16];
        std::snprintf(ap, sizeof(ap), "%d AP", u.ap);
        text.draw(out, ix + isz + static_cast<int>(5 * s), py, ap, px, u.ap > 0 ? hc::text : hc::muted);
        // Ammo pips.
        const int ay = py + text.height(px) + static_cast<int>(6 * s);
        for (int k = 0; k < u.weapon.magazine && k < 6; ++k) {
          hud::fill(out, {ix + k * static_cast<int>(4 * s), ay, static_cast<int>(2.5f * s) + 1, static_cast<int>(10 * s)},
                    k < u.ammo ? hc::text : Rgba{70, 80, 90, 255});
        }
        text.draw(out, ix + static_cast<int>(26 * s), ay - static_cast<int>(1 * s), "AMMO", px, hc::text);
        // Health bar.
        const int hb = cw - (ix - x) - pad;
        const int hy = py + ps - static_cast<int>(5 * s);
        hud::fill(out, {ix, hy, hb, static_cast<int>(4 * s)}, Rgba{40, 50, 60, 255});
        hud::fill(out, {ix, hy, hb * d.hp / std::max(1, u.max_hp), static_cast<int>(4 * s)},
                  d.hp * 2 > u.max_hp ? hc::green : hc::red);
        if (u.overwatch) {
          hud::icon(out, hud::Icon::Eye, x + cw - isz - pad, y + pad + text.height(px) + static_cast<int>(4 * s), isz, hc::cyan);
        }
      }
      x += cw + gap;
    }
  }

  void draw_action_bar(Image& out) {
    const float s = ui_scale();
    const int H = out.height();
    const int bh = static_cast<int>(40 * s);
    const int y = H - bh - static_cast<int>(10 * s);
    int x = static_cast<int>(14 * s);
    const int px = static_cast<int>(15 * s);
    const int gap = static_cast<int>(8 * s);
    const bool open = player_input_open() && selected >= 0;
    const int fire_ap = selected >= 0 ? std::max(1, U(selected).ap) : 2;
    // Backing strip.
    int total = 0;
    for (int i = 0; i < static_cast<int>(Action::Count); ++i) {
      total += text.width(action_label(static_cast<Action>(i), fire_ap), px) + static_cast<int>(52 * s) + gap;
    }
    hud::fill(out, {x - static_cast<int>(6 * s), y - static_cast<int>(6 * s), total + static_cast<int>(4 * s), bh + static_cast<int>(12 * s)}, Rgba{6, 12, 18, 200});
    for (int i = 0; i < static_cast<int>(Action::Count); ++i) {
      const Action a = static_cast<Action>(i);
      const std::string label = action_label(a, fire_ap);
      const int w = text.width(label, px) + static_cast<int>(52 * s);
      action_btn[i] = {x, y, w, bh};
      bool active = false;
      if (open) {
        active = (a == Action::Move && mode == Mode::Move) || (a == Action::Fire && mode == Mode::Fire) ||
                 (a == Action::Suppress && mode == Mode::Suppress) || (a == Action::Grenade && mode == Mode::Grenade);
      }
      hud::Icon ic = action_icon(a);
      button(out, action_btn[i], label, active, action_btn[i].contains(mouse_x, mouse_y), px, &ic,
             open || a == Action::EndTurn);
      x += w + gap;
    }
  }

  std::string status_line() {
    if (selected < 0) {
      return "";
    }
    const Unit& u = U(selected);
    if (!u.alive) {
      return "KILLED IN ACTION";
    }
    if (const PathPlan& plan = hover_route(); plan.ok()) {
      const Cover c = battle.best_cover_at(plan.path.back());
      std::string what = c == Cover::Full ? "WALL (FULL COVER)" : c == Cover::Half ? "LOW COVER (HALF COVER)" : "OPEN GROUND (NO COVER)";
      return "MOVING TO " + what;
    }
    if ((mode == Mode::Fire || mode == Mode::Suppress) && target >= 0) {
      const auto h = battle.hit_chance(selected, target);
      char buf[96];
      std::snprintf(buf, sizeof(buf), "%s %s: %d%% HIT // %d%% CRIT", mode == Mode::Fire ? "FIRING AT" : "SUPPRESSING",
                    U(target).group.c_str(), h.percent, h.crit_percent);
      return buf;
    }
    if (u.overwatch) return "ON OVERWATCH";
    if (u.suppressed_by >= 0) return "SUPPRESSED (-30 AIM)";
    if (u.ap <= 0) return "ACTIONS SPENT";
    const Cover c = battle.best_cover_at(u.pos);
    return c == Cover::Full ? "IN FULL COVER" : c == Cover::Half ? "IN HALF COVER" : "EXPOSED - NO COVER";
  }

  void draw_detail(Image& out) {
    if (selected < 0) {
      return;
    }
    const float s = ui_scale();
    const int W = out.width();
    const int H = out.height();
    const Unit& u = U(selected);
    const DUnit& d = du[static_cast<std::size_t>(selected)];
    const int px = static_cast<int>(15 * s);
    const int px_big = static_cast<int>(18 * s);
    char title[64];
    std::snprintf(title, sizeof(title), "%02d %s", u.number, u.name.c_str());
    std::vector<std::string> lines;
    lines.push_back(u.weapon.name);
    char hp[48];
    std::snprintf(hp, sizeof(hp), "%d/100 HP", d.hp * 100 / std::max(1, u.max_hp));
    lines.push_back(hp);
    char ap[32];
    std::snprintf(ap, sizeof(ap), "%d AP // AMMO %d/%d", u.ap, u.ammo, u.weapon.magazine);
    char mv[32];
    std::snprintf(mv, sizeof(mv), "%d M OF MOVEMENT LEFT",
                  metres(u.stride + u.mobility * static_cast<float>(u.ap)));
    lines.push_back(ap);
    lines.push_back(mv);
    lines.push_back(status_line());
    int w = text.width(title, px_big);
    for (const auto& l : lines) {
      w = std::max(w, text.width(l, px) + static_cast<int>(16 * s));
    }
    w += static_cast<int>(36 * s);
    w = std::max(w, static_cast<int>(330 * s));
    const int lh = text.height(px) + static_cast<int>(3 * s);
    const int h = static_cast<int>(20 * s) + text.height(px_big) + static_cast<int>(8 * s) + lh * static_cast<int>(lines.size());
    const int x = W - w - static_cast<int>(14 * s);
    const int y = H - h - static_cast<int>(12 * s);
    hud::panel(out, {x, y, w, h}, Rgba{8, 18, 28, 228}, hc::edge_bright);
    int cy = y + static_cast<int>(8 * s);
    const int lx = x + static_cast<int>(14 * s);
    char num[4];
    std::snprintf(num, sizeof(num), "%02d", u.number);
    const int adv = text.draw(out, lx, cy, num, px_big, hc::cyan, true);
    text.draw(out, lx + adv + static_cast<int>(8 * s), cy, u.name, px_big, hc::text, true);
    cy += text.height(px_big) + static_cast<int>(4 * s);
    hud::fill(out, {lx, cy, w - static_cast<int>(28 * s), 1}, hc::edge);
    cy += static_cast<int>(6 * s);
    for (const auto& l : lines) {
      hud::disc(out, static_cast<float>(lx + 3), static_cast<float>(cy) + static_cast<float>(text.height(px)) * 0.5f, 2.2f * s, hc::text);
      text.draw(out, lx + static_cast<int>(12 * s), cy, l, px, hc::text);
      cy += lh;
    }
  }

  void draw_tooltip(Image& out) {
    if (!player_input_open() || selected < 0) {
      return;
    }
    const float s = ui_scale();
    const Unit& me = U(selected);
    std::string l1, l2, l3;
    V3 anchor;
    Rgba accent = hc::cyan;
    hud::Icon ic = hud::Icon::Boot;
    if (hover_unit >= 0 && hostile(me.side, U(hover_unit).side) &&
        (mode == Mode::Move || mode == Mode::Fire || mode == Mode::Suppress)) {
      const auto h = battle.hit_chance(selected, hover_unit);
      if (!h.visible) {
        l1 = "NO LINE OF SIGHT";
      } else {
        char b1[64], b2[64];
        std::snprintf(b1, sizeof(b1), mode == Mode::Suppress ? "SUPPRESS [%d AP]" : "FIRE [%d AP]", std::max(1, me.ap));
        std::snprintf(b2, sizeof(b2), "%d%% HIT // %d%% CRIT%s", h.percent, h.crit_percent, h.flanked ? " // FLANKED" : "");
        l1 = b1;
        l2 = b2;
      }
      char b3[64];
      std::snprintf(b3, sizeof(b3), "%02d %s", me.number, me.name.c_str());
      l3 = b3;
      const DUnit& d = du[static_cast<std::size_t>(hover_unit)];
      anchor = {d.x, 1.3f, d.z};
      accent = hc::red;
      ic = hud::Icon::Crosshair;
    } else if (const PathPlan& plan = hover_route(); plan.ok()) {
      const Pos stop = plan.path.back();
      const Cover c = battle.best_cover_at(stop);
      char b1[64];
      if (plan.ap_cost > 0) {
        std::snprintf(b1, sizeof(b1), "%s [%d AP]", c == Cover::None ? "MOVE" : "MOVE TO COVER", plan.ap_cost);
      } else {
        std::snprintf(b1, sizeof(b1), "%s [FREE]", c == Cover::None ? "MOVE" : "MOVE TO COVER");
      }
      l1 = b1;
      char b2[64];
      std::snprintf(b2, sizeof(b2), "%d M // %s", std::max(1, metres(plan.length)),
                    c == Cover::Full ? "HEAVY COVER" : c == Cover::Half ? "LIGHT COVER" : "EXPOSED");
      l2 = b2;
      char b3[64];
      std::snprintf(b3, sizeof(b3), "%02d %s", me.number, me.name.c_str());
      l3 = b3;
      anchor = world(stop, 0.1f);
      // Shields toward whatever shelters the spot.
      if (!tooltip_measure_only && !me.is_vehicle()) {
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
          float sx, sy;
          to_screen(world(stop + dir * 0.5f, 0.75f), sx, sy);
          const int sz = static_cast<int>((o.cover == Cover::Full ? 26.f : 20.f) * s);
          hud::icon(out, hud::Icon::Shield, static_cast<int>(sx) - sz / 2 + 1, static_cast<int>(sy) - sz / 2 + 2, sz, Rgba{0, 0, 0, 120});
          hud::icon(out, hud::Icon::Shield, static_cast<int>(sx) - sz / 2, static_cast<int>(sy) - sz / 2, sz,
                    o.cover == Cover::Full ? Rgba{120, 220, 255, 255} : Rgba{210, 230, 240, 230});
        }
      }
    } else {
      return;
    }
    float sx, sy;
    to_screen(anchor, sx, sy);
    const int px1 = static_cast<int>(15 * s);
    const int px2 = static_cast<int>(14 * s);
    const int pad = static_cast<int>(7 * s);
    const int lh1 = text.height(px1);
    const int lh2 = text.height(px2);
    const int lines = l2.empty() ? 1 : (l3.empty() ? 2 : 3);
    const int h = pad * 2 + lh1 + (lines - 1) * lh2;
    const int iw = h;
    int tw = text.width(l1, px1);
    tw = std::max(tw, l2.empty() ? 0 : text.width(l2, px2));
    tw = std::max(tw, l3.empty() ? 0 : text.width(l3, px2) + static_cast<int>(8 * s));
    const int w = iw + pad + tw + pad;
    const int x = static_cast<int>(sx) + static_cast<int>(10 * s);
    const int y = static_cast<int>(sy) - h - static_cast<int>(40 * s);
    if (tooltip_measure_only) {
      tooltip_box = {x, y, w, h};
      return;
    }
    hud::fill(out, {x, y, w, h}, Rgba{8, 20, 30, 235});
    hud::frame(out, {x, y, w, h}, accent);
    hud::fill(out, {x, y, iw, h}, Rgba{30, 80, 104, 235});
    hud::icon(out, ic, x + iw / 4, y + h / 4, iw / 2, hc::text);
    int cy = y + pad - 1;
    text.draw(out, x + iw + pad, cy, l1, px1, hc::text, true);
    cy += lh1;
    if (!l2.empty()) {
      text.draw(out, x + iw + pad, cy, l2, px2, hc::text);
      cy += lh2;
    }
    if (!l3.empty()) {
      hud::fill(out, {x + iw + pad - 2, cy, text.width(l3, px2) + 6, lh2}, Rgba{40, 120, 150, 200});
      text.draw(out, x + iw + pad + 1, cy, l3, px2, hc::text);
    }
    // Leader line down to the anchor.
    hud::line(out, sx, sy - 4.f, static_cast<float>(x + iw / 2), static_cast<float>(y + h), with_alpha(accent, 180), 1.2f);
  }

  void draw_squad_list(Image& out) {
    const float s = ui_scale();
    const int px = static_cast<int>(14 * s);
    const auto squad = battle.player_squad();
    const int lh = text.height(px) + static_cast<int>(6 * s);
    const int w = static_cast<int>(560 * s);
    const int h = static_cast<int>(50 * s) + lh * static_cast<int>(squad.size());
    const int x = out.width() - w - static_cast<int>(14 * s);
    const int y = static_cast<int>(260 * s);
    hud::panel(out, {x, y, w, h}, Rgba{8, 16, 26, 240}, hc::edge_bright);
    text.draw(out, x + 14, y + 10, "SQUAD LIST // LEAD SQUAD", static_cast<int>(16 * s), hc::cyan, true);
    int cy = y + static_cast<int>(40 * s);
    for (int id : squad) {
      const Unit& u = U(id);
      char row[160];
      std::snprintf(row, sizeof(row), "%02d  %-18s %-10s HP %3d%%  AP %d  AMMO %d/%d  K %d  %s", u.number, u.name.c_str(),
                    role_name(u.role), u.hp * 100 / std::max(1, u.max_hp), u.ap, u.ammo, u.weapon.magazine, u.kills,
                    !u.alive ? "KIA" : u.overwatch ? "OVERWATCH" : u.suppressed_by >= 0 ? "SUPPRESSED" : "");
      text.draw(out, x + 14, cy, row, px, u.alive ? hc::text : hc::muted);
      cy += lh;
    }
  }

  void draw_menu(Image& out) {
    const float s = ui_scale();
    hud::fill(out, {0, 0, out.width(), out.height()}, Rgba{0, 0, 0, 120});
    const int w = static_cast<int>(420 * s);
    const int bh = static_cast<int>(44 * s);
    const int h = static_cast<int>(70 * s) + 3 * (bh + static_cast<int>(10 * s));
    const int x = (out.width() - w) / 2;
    const int y = (out.height() - h) / 2;
    hud::panel(out, {x, y, w, h}, Rgba{8, 16, 26, 245}, hc::edge_bright);
    text.draw(out, x + static_cast<int>(18 * s), y + static_cast<int>(16 * s), "ENGAGEMENT MENU", static_cast<int>(18 * s), hc::cyan, true);
    int cy = y + static_cast<int>(60 * s);
    const int px = static_cast<int>(15 * s);
    menu_resume = {x + static_cast<int>(18 * s), cy, w - static_cast<int>(36 * s), bh};
    button(out, menu_resume, "RESUME", false, menu_resume.contains(mouse_x, mouse_y), px);
    cy += bh + static_cast<int>(10 * s);
    menu_auto = {x + static_cast<int>(18 * s), cy, w - static_cast<int>(36 * s), bh};
    if (setup.patrol) {
      menu_auto = {};
    } else {
      button(out, menu_auto, "AUTO-RESOLVE THE REST", false, menu_auto.contains(mouse_x, mouse_y), px);
    }
    cy += bh + static_cast<int>(10 * s);
    menu_retreat = {x + static_cast<int>(18 * s), cy, w - static_cast<int>(36 * s), bh};
    button(out, menu_retreat, setup.patrol ? "RETURN TO MAP" : "RETREAT (CONCEDE GROUND)", false,
           menu_retreat.contains(mouse_x, mouse_y), px);
  }

  void draw_result(Image& out, const EngagementResult& r) {
    const float s = ui_scale();
    hud::fill(out, {0, 0, out.width(), out.height()}, Rgba{0, 0, 0, 110});
    const bool won = (r.outcome == Outcome::AttackerWon) == setup.player_is_attacker && r.outcome != Outcome::Inconclusive;
    const bool draw = r.outcome == Outcome::Inconclusive;
    const int w = static_cast<int>(620 * s);
    const int px = static_cast<int>(16 * s);
    const int lh = text.height(px) + static_cast<int>(7 * s);
    const int h = static_cast<int>(200 * s) + lh * 6;
    const int x = (out.width() - w) / 2;
    const int y = (out.height() - h) / 2;
    hud::panel(out, {x, y, w, h}, Rgba{8, 16, 26, 245}, won ? hc::edge_bright : draw ? hc::amber : hc::red);
    const int lx = x + static_cast<int>(24 * s);
    int cy = y + static_cast<int>(18 * s);
    text.draw(out, lx, cy, "ENGAGEMENT RESULT // " + upper(setup.sector_name), static_cast<int>(16 * s), hc::muted, true);
    cy += static_cast<int>(30 * s);
    const std::string head = won ? "GROUND SECURED" : draw ? "STALEMATE" : "GROUND LOST";
    text.draw(out, lx, cy, head, static_cast<int>(34 * s), won ? hc::green : draw ? hc::amber : hc::red, true);
    cy += static_cast<int>(56 * s);
    const bool att = setup.player_is_attacker;
    char buf[160];
    std::snprintf(buf, sizeof(buf), "%s: %d KIA, %d WIA, %d vehicles lost", (att ? setup.attacker : setup.defender).display_name.c_str(),
                  att ? r.attacker_killed : r.defender_killed, att ? r.attacker_wounded : r.defender_wounded,
                  att ? r.attacker_vehicles_lost : r.defender_vehicles_lost);
    text.draw(out, lx, cy, buf, px, hc::text);
    cy += lh;
    std::snprintf(buf, sizeof(buf), "%s: %d KIA, %d WIA, %d vehicles lost", (att ? setup.defender : setup.attacker).display_name.c_str(),
                  att ? r.defender_killed : r.attacker_killed, att ? r.defender_wounded : r.attacker_wounded,
                  att ? r.defender_vehicles_lost : r.attacker_vehicles_lost);
    text.draw(out, lx, cy, buf, px, hc::text);
    cy += lh;
    std::snprintf(buf, sizeof(buf), "Territory secured by attacker: %d%%", static_cast<int>(std::lround(r.territory_secured01 * 100.f)));
    text.draw(out, lx, cy, buf, px, hc::text);
    cy += lh;
    std::snprintf(buf, sizeof(buf), "Turns fought: %d // %s", r.turns, r.played_manually ? "commanded manually" : "auto-resolved");
    text.draw(out, lx, cy, buf, px, hc::muted);
    cy += lh;
    text.draw(out, lx, cy, "Losses feed national Army Strength; equipment loss consumes Materials.", px, hc::muted);
    cy += lh + static_cast<int>(12 * s);
    const int bh = static_cast<int>(44 * s);
    result_btn = {lx, cy, w - static_cast<int>(48 * s), bh};
    button(out, result_btn, "RETURN TO STRATEGIC MAP", true, result_btn.contains(mouse_x, mouse_y), px);
  }
};

bool load_battle_fonts(const char* regular_ttf, const char* bold_ttf) {
  return hud::load_battle_fonts(regular_ttf, bold_ttf);
}

BattleScreen::BattleScreen(const EngagementSetup& setup, BattleScreenOptions options)
    : impl_(std::make_unique<Impl>(setup, std::move(options))) {}

BattleScreen::~BattleScreen() = default;

void BattleScreen::update(const BattleInput& input, double dt) { impl_->update(input, dt); }

void BattleScreen::render(gsg::draw::Image& out) { impl_->render(out); }

void BattleScreen::set_gpu_mode(bool on) { impl_->renderer.set_gpu_record(on); }

bool BattleScreen::gpu_mode() const { return impl_->renderer.gpu_record(); }

const GpuStaticScene& BattleScreen::gpu_static_scene() { return impl_->renderer.gpu_static(); }

const GpuFrame& BattleScreen::gpu_frame() const { return impl_->renderer.gpu_frame(); }

bool BattleScreen::animating() const {
  return !impl_->queue.empty() || !impl_->tracers.empty() || !impl_->floaters.empty() ||
         !impl_->blasts.empty() || impl_->follow || impl_->toast_t > 0.f || impl_->banner_flash > 0.f;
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

void BattleScreen::debug_ambient(int bursts) {
  Impl& m = *impl_;
  for (int i = 0; i < bursts; ++i) {
    m.ambient_fire();
  }
  // Freeze tracers part-way so a still frame shows them in flight.
  std::uint32_t s = 99u;
  for (auto& t : m.tracers) {
    s = s * 1664525u + 1013904223u;
    const float len = gfx::length(t.b - t.a);
    t.t = t.delay + (0.2f + 0.7f * static_cast<float>(s % 100) / 100.f) * len / 70.f;
  }
  for (auto& f : m.flashes) {
    f.t = 0.02f;
  }
}

}  // namespace gsg::tactical
