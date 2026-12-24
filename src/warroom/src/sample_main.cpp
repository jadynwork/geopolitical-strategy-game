// Visual check of the strategic military layer with the real world data:
// loads the roster, gives every country its starting companies, starts a
// war, runs the simulation until the player's company is in contact, then
// renders the globe zoomed on the front with the war room overlay.
//
//   gsg_warroom_sample out.ppm [PLAYER_ISO3 ENEMY_ISO3 [width height]]
//   gsg_warroom_sample out.ppm --theater [width height]
//   gsg_warroom_sample out.ppm --revolt PLAYER_ISO3 [battle|card [width height]]
//   gsg_warroom_sample out.ppm --sea PLAYER_ISO3 ENEMY_ISO3 [width height]
//
// --theater stages the demo scene (gsg/warroom/demo.hpp) in the Gao theater
// and draws its imagery on the CPU (no relief): a quick local preview of what
// gsg_globe_snapshot renders with the real DX12 shaders.
//
// --revolt runs a country into civil war with high taxes and thin services
// and frames the region where the first battle waits (or its uprising card).
//
// --sea sends a company across the water and frames its fleet halfway there,
// with the card to build ships open. GSG_SAMPLE_STATES draws it as the region
// view does: badges on poles, and ships standing on the water.
//
// The region fills here are a stand-in for the world-map renderer: a flat
// colour per terrain class so the overlay can be judged on a map.

#include "gsg/borders/borders.hpp"
#include "gsg/borders/lookup.hpp"
#include "gsg/globe/map_view.hpp"
#include "gsg/globe/pick.hpp"
#include "gsg/globe/shared_border.hpp"
#include "gsg/terrain/terrain.hpp"
#include "gsg/warroom/demo.hpp"
#include "gsg/data/loader.hpp"
#include "gsg/data/statistics.hpp"
#include "gsg/draw/ppm.hpp"
#include "gsg/globe/camera.hpp"
#include "gsg/globe/polyline.hpp"
#include "gsg/globe/shade.hpp"
#include "gsg/sim/civil_war.hpp"
#include "gsg/sim/forces.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/text/raster.hpp"
#include "gsg/sim/company_quality.hpp"
#include "gsg/sim/equipment.hpp"
#include "gsg/warroom/warroom.hpp"

#include <algorithm>
#include <cstdlib>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

const std::string k_root = GSG_DATA_ROOT_DIR;

std::unordered_map<std::string, std::string> adm1_to_sim() {
  std::unordered_map<std::string, std::string> out;
  std::ifstream in(k_root + "/world/roster/observed/region_members.csv");
  std::string line;
  std::getline(in, line);
  while (std::getline(in, line)) {
    const auto c1 = line.find(',');
    const auto c2 = line.find(',', c1 + 1);
    const auto c3 = line.find(',', c2 + 1);
    if (c1 == std::string::npos || c2 == std::string::npos || c3 == std::string::npos) continue;
    out[line.substr(c2 + 1, c3 - c2 - 1)] = line.substr(c1 + 1, c2 - c1 - 1);
  }
  return out;
}

// Colour of the ground at (lat, lon): theater imagery inside, world outside.
struct Imagery {
  std::vector<std::uint8_t> world;
  int ww = 0, wh = 0;
  std::vector<std::uint8_t> theater;
  int tw = 0, th = 0;
  const gsg::terrain::Theater* t = nullptr;

  gsg::draw::Rgba at(double lat, double lon) const {
    if (t && t->contains(lat, lon) && tw > 0) {
      const double u = (lon - t->west) / (t->east - t->west);
      const double v = (t->north - lat) / (t->north - t->south);
      const int x = std::clamp(static_cast<int>(u * tw), 0, tw - 1);
      const int y = std::clamp(static_cast<int>(v * th), 0, th - 1);
      const auto* p = &theater[(static_cast<std::size_t>(y) * tw + x) * 3];
      return {p[0], p[1], p[2], 255};
    }
    if (ww == 0) return {120, 110, 90, 255};
    const int x = std::clamp(static_cast<int>((lon + 180.0) / 360.0 * ww), 0, ww - 1);
    const int y = std::clamp(static_cast<int>((90.0 - lat) / 180.0 * wh), 0, wh - 1);
    const auto* p = &world[(static_cast<std::size_t>(y) * ww + x) * 3];
    return {p[0], p[1], p[2], 255};
  }
};

/// GSG_SAMPLE_CARD=design: a country with some research and one design done.
void stage_design_card(gsg::WorldState& world, gsg::warroom::WarRoom& room) {
  auto* c = world.find_country(world.player_country());
  if (!c) return;
  c->treasury = 9000.0 * gsg::money_per_musd(world, c->id);
  c->research_level = 0.8;
  c->research_spending = 0.5;
  (void)gsg::start_design(world, c->id, {gsg::UnitKind::Tank, gsg::k_generation_standard, 2, 5, 2});
  for (int i = 0; i < 400; ++i) gsg::advance_designs(world);
  room.set_design_choice({gsg::UnitKind::Tank, gsg::k_generation_modern, 5, 3, 2});
  (void)room.on_key(world, 'N');
}

/// GSG_SAMPLE_CARD=company: the selected company with a record, some losses
/// and a rich country behind it.
void stage_company_card(gsg::WorldState& world, gsg::warroom::WarRoom& room) {
  auto* co = world.forces().find_company(room.selected_company());
  auto* owner = co ? world.find_country(co->owner) : nullptr;
  if (!owner) return;
  owner->treasury = 2000.0 * gsg::money_per_musd(world, co->owner);
  owner->inertia.industrial_depth = 0.6;
  owner->inertia.mass = 0.5;
  owner->inertia.seeded = true;
  co->units = {2, 0, 4, 0, 1, 0};
  co->troops = co->full_troops() - 24;
  co->vehicles = co->full_vehicles();
  co->experience = 0.62;
  co->battles = 6;
  co->wins = 4;
  co->honours = {co->region};
  co->engagement = 0;
  co->path.clear();
  (void)gsg::set_favored(world, co->id, true);
  (void)room.on_key(world, 'K');
}

int run_theater(const std::string& out_path, int W, int H) {
  gsg::terrain::TerrainSet terrain;
  std::string err;
  if (!terrain.load(k_root + "/terrain", err) || terrain.theaters().empty()) {
    std::cerr << "terrain: " << err << "\n";
    return 2;
  }
  const auto& theater = terrain.theaters().front();
  Imagery img;
  img.t = &theater;
  if (gsg::terrain::decode_bc1_rgb(theater.color, 0, img.theater)) {
    img.tw = theater.color.mips[0].width;
    img.th = theater.color.mips[0].height;
  }
  {
    const auto& wc = terrain.world_color();
    const std::size_t lvl = std::min<std::size_t>(1, wc.mips.size() - 1);
    if (gsg::terrain::decode_bc1_rgb(wc, lvl, img.world)) {
      img.ww = wc.mips[lvl].width;
      img.wh = wc.mips[lvl].height;
    }
  }

  const auto loaded = gsg::data::load_world(k_root + "/world/roster/countries.gsd",
                                            k_root + "/world/roster/regions.gsd");
  if (!loaded.ok()) return 1;
  gsg::Simulation sim{};
  sim.load_world_data(*loaded.world);
  auto& world = sim.world();
  world.forces().set_map(gsg::load_region_map(k_root + "/world/roster/region_geo.csv"));
  world.forces().set_auto_resolve_player(false);
  gsg::seed_starting_forces(world);

  // Sim region under the theater centre.
  const auto dataset = gsg::borders::load_manifest(k_root + "/borders/manifest.gsgbm");
  const gsg::borders::BorderIndex index(dataset);
  const auto to_sim = adm1_to_sim();
  const auto place = index.query(theater.center.lat, theater.center.lon);
  std::string region = place.region_id;
  if (const auto it = to_sim.find(region); it != to_sim.end()) region = it->second;
  const auto scene = gsg::warroom::stage_demo_scene(sim, "MLI", "NER", region);
  std::cerr << "theater region " << region << " staged=" << scene.ok << " " << scene.error
            << " selected=" << scene.selected << " engagement=" << scene.engagement << "\n";

  gsg::globe::OrbitCamera camera;
  const double lat0 = 16.24, lon0 = 0.02;
  const auto dir = gsg::globe::lat_lon_to_unit(lat0, lon0);
  camera.pitch_radians = std::asin(std::clamp(dir.y, -1.f, 1.f));
  camera.yaw_radians = std::atan2(dir.x, dir.z);
  // GSG_SAMPLE_STATES: the region view at state scale (no sector grid).
  const bool states = std::getenv("GSG_SAMPLE_STATES") != nullptr;
  camera.distance = states ? 1.f + 0.12f : 1.f + 0.0058f;
  gsg::globe::update_map_camera(camera, terrain.displacement_units(lat0, lon0, gsg::globe::map_exaggeration(camera)));

  gsg::draw::Image image(W, H, {8, 12, 18, 255});
  // Ground: pick every other pixel, fill 2x2.
  for (int y = 0; y < H; y += 2) {
    for (int x = 0; x < W; x += 2) {
      const auto hit = gsg::globe::pick_globe(camera, x, y, W, H, 1.f);
      const gsg::draw::Rgba c = hit ? img.at(hit->latitude_deg, hit->longitude_deg) : gsg::draw::Rgba{6, 8, 12, 255};
      for (int dy = 0; dy < 2 && y + dy < H; ++dy)
        for (int dx = 0; dx < 2 && x + dx < W; ++dx) image.set(x + dx, y + dy, c);
    }
  }
  // Sector lines and names, as the map draws them.
  gsg::tacmap::Canvas cv(image);
  auto proj = [&](double la, double lo, float& px, float& py) {
    return gsg::globe::project_lat_lon(camera, W, H, la, lo, px, py);
  };
  for (const auto& sct : states ? std::vector<gsg::terrain::Sector>{} : theater.sectors) {
    std::vector<gsg::tacmap::Pt> pts;
    for (const auto& p : sct.ring) {
      float px = 0, py = 0;
      if (proj(p.lat, p.lon, px, py)) pts.push_back({px, py});
    }
    if (pts.size() >= 3) {
      pts.push_back(pts.front());
      cv.stroke(pts, 2.f, {235, 238, 240, 150});
    }
    float lx = 0, ly = 0;
    if (proj(sct.label.lat, sct.label.lon, lx, ly)) {
      cv.text("Sector " + sct.name, lx - 50.f, ly - 10.f, 22, {240, 243, 244, 235}, gsg::text::Face::MonoBold);
    }
  }

  gsg::warroom::WarRoom room;
  room.set_manual_available(true);
  room.select_company(scene.selected);
  gsg::warroom::MapProjector mp;
  mp.project = proj;
  mp.detail = gsg::globe::map_detail(camera);
  std::vector<std::size_t> all(theater.sectors.size());
  for (std::size_t i = 0; i < all.size(); ++i) all[i] = i;
  mp.site = [&](const std::string& id, std::uint32_t key, gsg::warroom::MapSite& out) {
    return id == region && gsg::warroom::sector_site(theater.sectors, all, key, out);
  };
  mp.site_at = [&](double la, double lo, gsg::warroom::MapSite& out) {
    const int i = gsg::terrain::sector_at(theater.sectors, la, lo);
    if (i < 0) return false;
    gsg::warroom::fill_sector_site(theater.sectors[static_cast<std::size_t>(i)], out);
    return true;
  };
  mp.unproject = [&](int x, int y, double& la, double& lo) {
    const auto hit = gsg::globe::pick_globe(camera, x, y, W, H, 1.f);
    if (!hit) return false;
    la = hit->latitude_deg;
    lo = hit->longitude_deg;
    return true;
  };

  if (states) {
    mp.site = nullptr;
    mp.site_at = nullptr;
    mp.region_view = true;
  }
  {
    gsg::draw::Image scratch = image;
    room.paint(scratch, world, mp, 0.3f);
  }
  // A second company attacks across the sectors into the contact.
  const auto attacker = gsg::warroom::stage_sector_attack(world, room, scene, region);
  std::cerr << "sector attack company=" << attacker << "\n";
  // Optional: show the raise or resources card instead of the engagement.
  if (const char* card = std::getenv("GSG_SAMPLE_CARD")) {
    (void)gsg::auto_resolve_pending(world, scene.engagement);
    room.set_focus_region(region);
    if (std::string(card) == "raise") {
      (void)room.on_key(world, 'C');
      room.set_basket({3, 1, 1, 0, 0, 0});
    } else if (std::string(card) == "design") {
      stage_design_card(world, room);
    } else if (std::string(card) == "company") {
      stage_company_card(world, room);
    } else {
      (void)room.on_key(world, 'G');
    }
  }
  room.on_pointer_move(W / 2 + 160, H / 2 + 140, "");
  {
    gsg::draw::Image scratch = image;
    room.paint(scratch, world, mp, 0.3f);
  }
  if (room.company_open()) {
    // Pick the modern tanks and leave the pointer on them.
    for (int y = H / 4; y < H * 3 / 4 && room.pending_equipment() != "modern_tanks"; y += 20) {
      for (int x = W - 60; x > W * 2 / 3 && room.pending_equipment() != "modern_tanks"; x -= 40) {
        (void)room.on_click(world, x, y, "");
        room.on_pointer_move(x, y, "");
      }
    }
    (void)gsg::set_favored(world, room.selected_company(), true);
    gsg::draw::Image scratch = image;
    room.paint(scratch, world, mp, 0.3f);
  }
  room.paint(image, world, mp, 0.3f);
  return gsg::draw::write_ppm(image, out_path) ? 0 : 1;
}

/// Bad policy until a civil war is under way and the player's nearest company
/// has a battle waiting there. Returns the region, or "" if nobody rose.
std::string stage_revolt(gsg::Simulation& sim, const std::string& player) {
  auto& world = sim.world();
  const auto& f = world.forces();
  for (int day = 0; day < 500; ++day) {
    world.set_tax_rate(player, 0.8);
    world.set_spending_level(player, 0.2);
    for (const auto& u : f.uprisings()) {
      if (u.country != player) continue;
      const auto it = std::find_if(world.regions().begin(), world.regions().end(),
                                   [&](const gsg::RegionState& r) { return r.id == u.region; });
      // One with real towns on the map makes the better picture.
      const auto* geo = f.map()->find(u.region);
      if (it == world.regions().end() || geo == nullptr || geo->towns.size() < 3) continue;
      if (it->rebelling_days < 22) continue;
      for (const auto& e : f.engagements()) {
        if (e.region == u.region && e.awaiting_player && it->rebelling_days >= 30) return u.region;
      }
      const bool sent = std::any_of(f.companies().begin(), f.companies().end(), [&](const gsg::Company& c) {
        return c.owner == player && (c.region == u.region || (!c.path.empty() && c.path.back() == u.region));
      });
      if (sent) continue;
      std::uint32_t nearest = 0;
      std::size_t steps = 1000;
      for (const auto& c : f.companies()) {
        if (c.owner != player || c.engagement != 0 || !c.path.empty()) continue;
        if (gsg::find_uprising(f, c.region) != nullptr) continue;
        const auto path = gsg::find_path(world, player, c.region, u.region);
        if (!path.empty() && path.size() < steps) {
          steps = path.size();
          nearest = c.id;
        }
      }
      if (nearest != 0) (void)gsg::order_move(world, nearest, u.region);
    }
    // Battles away from the camera are settled by the generals.
    std::vector<std::uint32_t> waiting;
    for (const auto& e : f.engagements()) {
      if (e.awaiting_player) waiting.push_back(e.id);
    }
    for (const auto id : waiting) (void)gsg::auto_resolve_pending(world, id);
    sim.tick_one_day();
  }
  return {};
}

} // namespace

int main(int argc, char** argv) {
  const std::string out_path = argc > 1 ? argv[1] : "warroom.ppm";
  (void)gsg::text::load_font_file((k_root + "/fonts/Inter-Variable.ttf").c_str());
  (void)gsg::text::load_face_file(gsg::text::Face::Mono, (k_root + "/fonts/JetBrainsMono-Regular.ttf").c_str());
  (void)gsg::text::load_face_file(gsg::text::Face::MonoBold, (k_root + "/fonts/JetBrainsMono-Bold.ttf").c_str());
  if (argc > 2 && std::string(argv[2]) == "--theater") {
    return run_theater(out_path, argc > 4 ? std::stoi(argv[3]) : 1920, argc > 4 ? std::stoi(argv[4]) : 1080);
  }
  const bool revolt = argc > 3 && std::string(argv[2]) == "--revolt";
  const bool revolt_card = revolt && argc > 4 && std::string(argv[4]) == "card";
  if (revolt) {
    // --revolt PLAYER MODE W H reads as PLAYER MODE W H below.
    for (int i = 2; i + 1 < argc; ++i) argv[i] = argv[i + 1];
    --argc;
  }
  const bool sea = argc > 4 && std::string(argv[2]) == "--sea";
  if (sea) {
    for (int i = 2; i + 1 < argc; ++i) argv[i] = argv[i + 1];
    --argc;
  }
  const std::string player = argc > 3 || revolt ? argv[2] : "AFG";
  const std::string enemy = argc > 3 ? argv[3] : "PAK";
  const int W = argc > 5 ? std::stoi(argv[4]) : 1920;
  const int H = argc > 5 ? std::stoi(argv[5]) : 1080;


  const auto loaded = gsg::data::load_world(k_root + "/world/roster/countries.gsd",
                                            k_root + "/world/roster/regions.gsd");
  if (!loaded.ok()) {
    std::cerr << "world load failed\n";
    return 1;
  }
  gsg::Simulation sim{};
  sim.load_world_data(*loaded.world);
  auto& world = sim.world();
  // Economies, so the sea lanes carry trade.
  std::string stats_error;
  const auto stats = gsg::data::load_statistics_file(k_root + "/world/statistics/indicators.csv", stats_error);
  (void)world.seed_external_sector(stats);
  (void)world.seed_starting_programs(stats);
  world.forces().set_map(gsg::load_region_map(k_root + "/world/roster/region_geo.csv"));
  world.forces().set_auto_resolve_player(false);
  gsg::seed_starting_forces(world);
  world.set_player_country(player);
  // GSG_SAMPLE_CRISIS: the enemy threatens the player instead of a war.
  const bool crisis = std::getenv("GSG_SAMPLE_CRISIS") != nullptr;
  if (crisis) {
    world.forces().crises().push_back({1, enemy, player, gsg::WarReason::BorderHostility, 0,
                                       gsg::ForcesParams::k_crisis_days, 1.0});
  } else if (!revolt) {
    world.set_war(player, enemy, true);
  }

  // Send the player's first ready company at the nearest enemy region.
  const auto& map = *world.forces().map();
  std::uint32_t lead = 0;
  std::string revolt_region;
  if (revolt) {
    revolt_region = stage_revolt(sim, player);
    if (revolt_region.empty()) {
      std::cerr << "nobody rose\n";
      return 1;
    }
    for (const auto& e : world.forces().engagements()) {
      if (e.region != revolt_region || !e.awaiting_player) continue;
      lead = e.attacker != 0 ? e.attacker : e.defender;
      break;
    }
    if (revolt_card) {
      std::vector<std::uint32_t> waiting;
      for (const auto& e : world.forces().engagements()) {
        if (e.awaiting_player) waiting.push_back(e.id);
      }
      for (const auto id : waiting) (void)gsg::auto_resolve_pending(world, id);
    }
  }
  for (auto& c : world.forces().companies()) {
    if (revolt || c.owner != player) continue;
    std::string target;
    double best = 1e18;
    const auto* g0 = map.find(c.region);
    for (const auto& r : world.regions()) {
      if (r.country != enemy) continue;
      const auto* g1 = map.find(r.id);
      if (!g0 || !g1) continue;
      const double d = gsg::region_distance_km(*g0, *g1);
      if (d < best) {
        best = d;
        target = r.id;
      }
    }
    if (!target.empty() && gsg::order_move(world, c.id, target) == gsg::ForcesError::None) {
      lead = c.id;
      break;
    }
  }
  for (int day = 0; day < (crisis || revolt ? 0 : 120); ++day) {
    bool waiting = false;
    for (const auto& e : world.forces().engagements()) waiting = waiting || e.awaiting_player;
    if (waiting) break;
    if (sea) {
      const auto* c = world.forces().find_company(lead);
      const auto* f = c && c->aboard() ? world.forces().find_fleet(c->fleet) : nullptr;
      if (f && f->at_sea() && f->sailed_km > 0.4 * gsg::course_length_km(f->course)) break;
    }
    sim.tick_one_day();
  }
  // A second company heading out, so a dashed order shows.
  for (auto& c : world.forces().companies()) {
    if (!revolt && !sea && c.owner == player && c.id != lead && c.engagement == 0 && c.path.empty()) {
      std::string best_id;
      double best_d = 1e18;
      const auto* g0 = map.find(c.region);
      for (const auto& r : world.regions()) {
        const auto* g1 = map.find(r.id);
        if (r.country != enemy || !g0 || !g1) continue;
        const double d = gsg::region_distance_km(*g0, *g1);
        if (d < best_d) {
          best_d = d;
          best_id = r.id;
        }
      }
      if (!best_id.empty()) (void)gsg::order_move(world, c.id, best_id);
      if (!c.path.empty()) {
        lead = c.id;
        break;
      }
    }
  }

  // Camera over the lead company (or the player's capital).
  const gsg::RegionGeo* focus = nullptr;
  if (const auto* c = world.forces().find_company(lead)) focus = map.find(c->region);
  if (revolt) focus = map.find(revolt_region);
  gsg::RegionGeo afloat;
  std::uint32_t fleet = 0;
  if (sea) {
    const auto* c = world.forces().find_company(lead);
    const auto* f = c ? world.forces().find_fleet(c->fleet) : nullptr;
    gsg::SeaSpot at;
    if (f && gsg::fleet_position(world, *f, at)) {
      afloat.lat = at.lat;
      afloat.lon = at.lon;
      focus = &afloat;
      fleet = f->id;
    }
  }
  if (!focus) focus = map.find(world.find_country(player)->capital_region);
  gsg::globe::OrbitCamera camera;
  const auto dir = gsg::globe::lat_lon_to_unit(static_cast<float>(focus->lat), static_cast<float>(focus->lon));
  camera.pitch_radians = std::asin(std::clamp(dir.y, -1.f, 1.f)) - 0.02f;
  camera.yaw_radians = std::atan2(dir.x, dir.z);
  camera.distance = revolt ? 1.07f : 1.22f;
  // GSG_SAMPLE_VIEW="lat lon distance": look elsewhere, or from further out.
  if (const char* view = std::getenv("GSG_SAMPLE_VIEW")) {
    float lat = 0.f;
    float lon = 0.f;
    std::istringstream(view) >> lat >> lon >> camera.distance;
    const auto to = gsg::globe::lat_lon_to_unit(lat, lon);
    camera.pitch_radians = std::asin(std::clamp(to.y, -1.f, 1.f));
    camera.yaw_radians = std::atan2(to.x, to.z);
  }
  camera.z_near = 0.01f;
  const float aspect = static_cast<float>(W) / static_cast<float>(H);
  const auto vp = camera.view_projection_matrix(aspect);
  const auto eye = camera.eye_position();

  auto project = [&](double lat, double lon, float& x, float& y) {
    const auto p = gsg::globe::lat_lon_to_unit(static_cast<float>(lat), static_cast<float>(lon));
    const gsg::globe::Vec3 to_eye{eye.x - p.x, eye.y - p.y, eye.z - p.z};
    if (p.x * to_eye.x + p.y * to_eye.y + p.z * to_eye.z <= 0.f) return false;
    return gsg::globe::project_to_pixel(vp, p, W, H, x, y);
  };

  gsg::draw::Image image(W, H, {8, 12, 18, 255});
  gsg::globe::ShadeStyle shade{};
  shade.ambient = 0.6f;
  gsg::globe::draw_shaded_globe(image, camera, shade);

  // Stand-in terrain: region fills by terrain class with white borders.
  std::cerr << "loading borders...\n";
  const auto dataset = gsg::borders::load_manifest(k_root + "/borders/manifest.gsgbm");
  const auto to_sim = adm1_to_sim();
  std::unordered_map<std::string, std::vector<std::vector<gsg::tacmap::Pt>>> outlines;
  gsg::globe::SharedBorders::Outlines rings;
  gsg::tacmap::Canvas cv(image);
  for (const auto& country : dataset.countries) {
    for (const auto& region : country.regions) {
      const auto it = to_sim.find(region.id);
      if (it == to_sim.end()) continue;
      for (const auto& ring : region.rings) {
        auto& points = rings[it->second].emplace_back().points;
        for (const auto& p : ring.points) {
          points.push_back({static_cast<float>(p.lat), static_cast<float>(p.lon)});
        }
      }
      const auto* g = map.find(it->second);
      if (!g) continue;
      float cx = 0, cy = 0;
      if (!project(g->lat, g->lon, cx, cy) || cx < -W || cx > 2 * W || cy < -H || cy > 2 * H) continue;
      for (const auto& ring : region.rings) {
        std::vector<gsg::tacmap::Pt> pts;
        const std::size_t step = std::max<std::size_t>(1, ring.points.size() / 600);
        bool ok = true;
        for (std::size_t i = 0; i < ring.points.size(); i += step) {
          float x = 0, y = 0;
          if (!project(ring.points[i].lat, ring.points[i].lon, x, y)) {
            ok = false;
            break;
          }
          pts.push_back({x, y});
        }
        if (!ok || pts.size() < 3) continue;
        gsg::draw::Rgba fill{176, 150, 108, 255};
        switch (g->terrain) {
        case gsg::Terrain::Desert: fill = {196, 168, 120, 255}; break;
        case gsg::Terrain::Mountain: fill = {150, 128, 98, 255}; break;
        case gsg::Terrain::Forest: fill = {112, 124, 84, 255}; break;
        case gsg::Terrain::Urban: fill = {160, 150, 136, 255}; break;
        default: break;
        }
        cv.fill(pts, fill);
        outlines[it->second].push_back(pts);
      }
    }
  }
  for (const auto& [id, rings] : outlines) {
    for (const auto& r : rings) cv.stroke(r, 1.4f, {236, 240, 244, 150}, true);
  }

  gsg::warroom::WarRoom room;
  room.set_manual_available(true);
  room.select_company(lead);
  if (revolt) room.set_focus_region(revolt_region);
  if (fleet != 0) {
    room.select_fleet(fleet);
    (void)room.on_key(world, 'L');
  }
  gsg::warroom::MapProjector proj;
  proj.project = project;
  proj.detail = 1.f;
  proj.region_view = std::getenv("GSG_SAMPLE_STATES") != nullptr;
  proj.region_outline = [&](const std::string& id) {
    const auto it = outlines.find(id);
    return it == outlines.end() ? std::vector<std::vector<gsg::tacmap::Pt>>{} : it->second;
  };
  gsg::globe::SharedBorders shared(rings);
  const gsg::globe::GroundView view(camera, W, H);
  proj.shared_border = [&](const std::string& a, const std::string& b) {
    return shared.in_view(a, b, view);
  };
  // Hover a region next to the lead company to show the cursor hint.
  // With a chosen view the pointer rests on its middle.
  const bool looking = std::getenv("GSG_SAMPLE_VIEW") != nullptr;
  room.on_pointer_move(W / 2 + (looking ? 0 : 120), H / 2 + (looking ? 0 : 160), "");
  {
    gsg::draw::Image scratch = image; // first pass records hover targets
    room.paint(scratch, world, proj, 0.3f);
  }
  room.paint(image, world, proj, 0.3f);
  if (!gsg::draw::write_ppm(image, out_path)) return 1;
  std::cout << "companies=" << world.forces().companies().size()
            << " pending=" << world.forces().engagements().size()
            << " day=" << world.forces().day() << '\n';
  return 0;
}
