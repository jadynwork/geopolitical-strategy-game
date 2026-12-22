#include "gsg/warroom/warroom.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#include <cmath>
#include <cstdio>
#include <unordered_map>

namespace gsg::warroom {

namespace {

using tacmap::Glyph;
using tacmap::Miniature;
using tacmap::Pt;
using tacmap::RectF;
using tacmap::Side;
using draw::Rgba;

// Button ids.
constexpr int k_cmd_base = 100;      // + Command
constexpr int k_basket_minus = 200;  // + kind * 2
constexpr int k_basket_plus = 201;   // + kind * 2
constexpr int k_raise_action = 300;
constexpr int k_close_raise = 301;
constexpr int k_site_base = 400;     // + ResourceKind
constexpr int k_close_res = 450;
constexpr int k_build_depot = 460;
constexpr int k_fight = 500;
constexpr int k_auto = 501;

constexpr std::array<const char*, static_cast<std::size_t>(Command::Count)> k_cmd_labels{
    "[MOVE COMPANY]", "[DEFEND SECTOR]", "[RETREAT]", "[REINFORCE]",
    "[ORDER WAYPOINT]", "[RAISE COMPANY]", "[RESOURCES]"};

[[nodiscard]] const RegionState* find_region(const WorldState& w, std::string_view id) {
  for (const auto& r : w.regions()) {
    if (r.id == id) return &r;
  }
  return nullptr;
}

[[nodiscard]] std::string region_name(const WorldState& w, std::string_view id) {
  const auto* r = find_region(w, id);
  return r ? r->name : std::string(id);
}

[[nodiscard]] std::string title_case_terrain(Terrain t) {
  switch (t) {
  case Terrain::Urban: return "Urban";
  case Terrain::Desert: return "Desert";
  case Terrain::Forest: return "Forest";
  case Terrain::Mountain: return "Mountains";
  default: return "Plains";
  }
}

[[nodiscard]] Glyph glyph_for(CompanyRole role) {
  switch (role) {
  case CompanyRole::Mechanized: return Glyph::Mechanized;
  case CompanyRole::Armored: return Glyph::Armored;
  case CompanyRole::Recon: return Glyph::Recon;
  case CompanyRole::Artillery: return Glyph::Artillery;
  case CompanyRole::AntiTank: return Glyph::AntiTank;
  case CompanyRole::Infantry: break;
  }
  return Glyph::Infantry;
}

[[nodiscard]] Miniature miniature_for(CompanyRole role) {
  switch (role) {
  case CompanyRole::Mechanized: return Miniature::Apc;
  case CompanyRole::Armored: return Miniature::Tank;
  case CompanyRole::Recon: return Miniature::Technical;
  case CompanyRole::Artillery: return Miniature::Gun;
  default: break;
  }
  return Miniature::Soldier;
}

[[nodiscard]] Glyph glyph_for(ResourceKind k) {
  switch (k) {
  case ResourceKind::Oil: return Glyph::Oil;
  case ResourceKind::Gas: return Glyph::Gas;
  case ResourceKind::Minerals: return Glyph::Minerals;
  case ResourceKind::Farmland: return Glyph::Farmland;
  case ResourceKind::Timber: return Glyph::Timber;
  case ResourceKind::Count: break;
  }
  return Glyph::Oil;
}

[[nodiscard]] std::string money_text(double musd) {
  char buf[48];
  const double a = std::fabs(musd);
  if (a >= 1000.0) {
    std::snprintf(buf, sizeof(buf), "$%.1fB", musd / 1000.0);
  } else if (a >= 10.0) {
    std::snprintf(buf, sizeof(buf), "$%.0fM", musd);
  } else {
    std::snprintf(buf, sizeof(buf), "$%.1fM", musd);
  }
  return buf;
}

[[nodiscard]] std::string force_detail(const Company& c) {
  char buf[64];
  if (c.vehicles > 0) {
    std::snprintf(buf, sizeof(buf), "%d Men, %d Vehicles", c.troops, c.vehicles);
  } else {
    std::snprintf(buf, sizeof(buf), "%d Men", c.troops);
  }
  return buf;
}

[[nodiscard]] std::string short_name(const std::string& name) {
  // "3rd Infantry Company" -> "3RD INFANTRY CO."
  std::string up = tacmap::upper(name);
  const std::string tail = " COMPANY";
  if (up.size() > tail.size() && up.compare(up.size() - tail.size(), tail.size(), tail) == 0) {
    up = up.substr(0, up.size() - tail.size()) + " CO.";
  }
  return up;
}

[[nodiscard]] Side side_of(const WorldState& w, std::string_view owner) {
  const auto& player = w.player_country();
  if (owner == player) return Side::Own;
  if (!player.empty() && w.at_war(player, owner)) return Side::Enemy;
  if (!player.empty() && w.allied(player, owner)) return Side::Allied;
  return Side::Neutral;
}

[[nodiscard]] bool in_rect(const RectF& r, int x, int y) {
  return r.contains(static_cast<float>(x), static_cast<float>(y));
}

[[nodiscard]] const Engagement* player_engagement(const WorldState& w) {
  for (const auto& e : w.forces().engagements()) {
    if (e.awaiting_player) return &e;
  }
  return nullptr;
}

} // namespace

WarRoom::WarRoom() { reset(); }

void WarRoom::reset() {
  selected_ = 0;
  hovered_region_.clear();
  focus_region_.clear();
  armed_.reset();
  raise_open_ = false;
  resources_open_ = false;
  reinforce_mode_ = false;
  basket_ = UnitCounts{};
  basket_[static_cast<std::size_t>(UnitKind::Rifle)] = 3;
  basket_[static_cast<std::size_t>(UnitKind::Mechanized)] = 1;
  manual_request_.reset();
  status_.clear();
  marker_hits_.clear();
  button_hits_.clear();
  panel_rects_.clear();
  engagement_rect_ = {};
}

void WarRoom::on_pointer_move(int x, int y, const std::string& region) {
  pointer_x_ = x;
  pointer_y_ = y;
  hovered_region_ = region;
}

bool WarRoom::wants_pause(const WorldState& world) const {
  return player_engagement(world) != nullptr;
}

std::optional<std::uint32_t> WarRoom::take_manual_battle() {
  auto r = manual_request_;
  manual_request_.reset();
  return r;
}

std::string WarRoom::buy_region(const WorldState& world) const {
  const auto& player = world.player_country();
  if (!focus_region_.empty()) {
    if (const auto* r = find_region(world, focus_region_); r && r->country == player) {
      return focus_region_;
    }
  }
  if (const auto* c = world.find_country(player)) {
    if (const auto* r = find_region(world, c->capital_region); r && r->country == player) {
      return c->capital_region;
    }
  }
  for (const auto& r : world.regions()) {
    if (r.country == player && !r.rebelling) return r.id;
  }
  return {};
}

void WarRoom::run_command(WorldState& world, Command c) {
  auto* co = world.forces().find_company(selected_);
  const bool own = co && co->owner == world.player_country();
  switch (c) {
  case Command::Move:
  case Command::Waypoint:
    if (!own) {
      status_ = "Select one of your companies first.";
      return;
    }
    armed_ = c;
    status_ = c == Command::Move ? "Click a region to move there (right-click also moves)."
                                 : "Click a region to add a waypoint.";
    return;
  case Command::Defend:
    if (!own) {
      status_ = "Select one of your companies first.";
      return;
    }
    (void)order_hold(world, selected_, true);
    status_ = co->name + " digs in and defends.";
    return;
  case Command::Retreat: {
    if (!own) {
      status_ = "Select one of your companies first.";
      return;
    }
    const auto e = order_retreat(world, selected_);
    status_ = e == ForcesError::None ? co->name + " falls back."
                                     : std::string(forces_error_text(e));
    return;
  }
  case Command::Reinforce:
    if (!own) {
      status_ = "Select one of your companies first.";
      return;
    }
    reinforce_mode_ = true;
    raise_open_ = true;
    resources_open_ = false;
    basket_ = UnitCounts{};
    basket_[static_cast<std::size_t>(UnitKind::Rifle)] = 1;
    return;
  case Command::Raise:
    reinforce_mode_ = false;
    raise_open_ = !raise_open_;
    if (raise_open_) resources_open_ = false;
    return;
  case Command::Resources:
    resources_open_ = !resources_open_;
    if (resources_open_) raise_open_ = false;
    return;
  case Command::Count:
    return;
  }
}

bool WarRoom::on_key(WorldState& world, char key) {
  switch (key) {
  case 'M': case 'm': run_command(world, Command::Move); return true;
  case 'F': case 'f': run_command(world, Command::Defend); return true;
  case 'T': case 't': run_command(world, Command::Retreat); return true;
  case 'E': case 'e': run_command(world, Command::Reinforce); return true;
  case 'W': case 'w': run_command(world, Command::Waypoint); return true;
  case 'C': case 'c': run_command(world, Command::Raise); return true;
  case 'G': case 'g': run_command(world, Command::Resources); return true;
  case 27:
    if (armed_ || raise_open_ || resources_open_ || selected_ != 0) {
      armed_.reset();
      raise_open_ = false;
      resources_open_ = false;
      selected_ = 0;
      return true;
    }
    return false;
  default: return false;
  }
}

bool WarRoom::engagement_site(std::uint32_t engagement, MapSite& out) const {
  const auto it = engagement_sites_.find(engagement);
  if (it == engagement_sites_.end()) return false;
  out = it->second;
  return true;
}

ForcesError WarRoom::move_to_site(WorldState& world, std::uint32_t company, double lat, double lon) {
  double from_lat = lat;
  double from_lon = lon;
  if (const auto it = shown_at_.find(company); it != shown_at_.end()) {
    from_lat = it->second.first;
    from_lon = it->second.second;
  }
  return order_sector(world, company, from_lat, from_lon, lat, lon);
}

bool WarRoom::sector_move(WorldState& world, int x, int y, const std::string& region) {
  if (!region_view_ || !last_site_at_ || !last_unproject_ || x < 0 || y < 0) return false;
  auto* co = world.forces().find_company(selected_);
  if (!co || co->owner != world.player_country() || co->region != region) return false;
  double lat = 0.0;
  double lon = 0.0;
  MapSite to;
  if (!last_unproject_(x, y, lat, lon) || !last_site_at_(lat, lon, to)) return false;
  const auto e = move_to_site(world, selected_, to.lat, to.lon);
  status_ = e == ForcesError::None ? co->name + " moving to " + to.name : std::string(forces_error_text(e));
  armed_.reset();
  return true;
}

ClickResult WarRoom::on_right_click(WorldState& world, const std::string& region, int x, int y) {
  ClickResult res;
  auto* co = world.forces().find_company(selected_);
  if (!co || co->owner != world.player_country() || region.empty()) return res;
  res.consumed = true;
  if (sector_move(world, x, y, region)) {
    res.message = status_;
    return res;
  }
  const auto e = order_move(world, selected_, region);
  res.message = e == ForcesError::None
                    ? co->name + " moving to " + region_name(world, region)
                    : std::string(forces_error_text(e));
  status_ = res.message;
  armed_.reset();
  return res;
}

ClickResult WarRoom::on_click(WorldState& world, int x, int y, const std::string& region) {
  ClickResult res;
  // Buttons first (front-most panels).
  for (auto it = button_hits_.rbegin(); it != button_hits_.rend(); ++it) {
    if (!in_rect(it->rect, x, y)) continue;
    res.consumed = true;
    const int id = it->id;
    if (id >= k_cmd_base && id < k_cmd_base + static_cast<int>(Command::Count)) {
      run_command(world, static_cast<Command>(id - k_cmd_base));
    } else if (id >= k_basket_minus && id < k_basket_minus + 2 * static_cast<int>(k_unit_kind_count)) {
      const auto kind = static_cast<std::size_t>((id - k_basket_minus) / 2);
      const bool plus = ((id - k_basket_minus) % 2) == 1;
      int total = 0;
      for (const auto n : basket_) total += n;
      if (plus && total < k_max_units_per_company) {
        ++basket_[kind];
      } else if (!plus && basket_[kind] > 0) {
        --basket_[kind];
      }
    } else if (id == k_raise_action) {
      if (reinforce_mode_) {
        const auto r = reinforce_company(world, selected_, basket_);
        const double per = money_per_musd(world, world.player_country());
        status_ = r.error == ForcesError::None
                      ? "Reinforcements on the way: spent " + money_text(per > 0.0 ? r.cost_money / per : 0.0) + "."
                      : std::string(forces_error_text(r.error));
        if (r.error == ForcesError::None) raise_open_ = false;
      } else {
        const auto where = buy_region(world);
        const auto r = purchase_company(world, world.player_country(), where, basket_);
        if (r.error == ForcesError::None) {
          selected_ = r.company;
          const auto* co = world.forces().find_company(r.company);
          const double per = money_per_musd(world, world.player_country());
          status_ = (co ? co->name : std::string("Company")) + " raised in " + region_name(world, where) + " for " +
                    money_text(per > 0.0 ? r.cost_money / per : 0.0) +
                    (co ? ", ready in " + std::to_string(co->training_days) + " days." : std::string("."));
        } else {
          status_ = std::string(forces_error_text(r.error));
        }
      }
    } else if (id == k_close_raise) {
      raise_open_ = false;
    } else if (id == k_close_res) {
      resources_open_ = false;
    } else if (id >= k_site_base && id < k_site_base + static_cast<int>(k_resource_kind_count)) {
      const auto kind = static_cast<ResourceKind>(id - k_site_base);
      const auto where = buy_region(world);
      const auto r = develop_site(world, world.player_country(), where, kind);
      const double per = money_per_musd(world, world.player_country());
      status_ = r.error == ForcesError::None
                    ? std::string(resource_name(kind)) + " site built in " + region_name(world, where) + " for " +
                          money_text(per > 0.0 ? r.cost_money / per : 0.0) + "."
                    : std::string(forces_error_text(r.error));
    } else if (id == k_build_depot) {
      const auto where = buy_region(world);
      const auto r = build_depot(world, world.player_country(), where);
      const double per = money_per_musd(world, world.player_country());
      status_ = r.error == ForcesError::None
                    ? "Supply depot built in " + region_name(world, where) + " for " +
                          money_text(per > 0.0 ? r.cost_money / per : 0.0) + "."
                    : std::string(forces_error_text(r.error));
    } else if (id == k_fight) {
      if (const auto* e = player_engagement(world)) {
        if (manual_available_) {
          manual_request_ = e->id;
        } else {
          status_ = "Tactical battles are not available yet: auto-resolving.";
          (void)auto_resolve_pending(world, e->id);
        }
      }
    } else if (id == k_auto) {
      if (const auto* e = player_engagement(world)) {
        (void)auto_resolve_pending(world, e->id);
        status_ = "Engagement auto-resolved.";
      }
    }
    res.message = status_;
    return res;
  }
  for (const auto& r : panel_rects_) {
    if (in_rect(r, x, y)) {
      res.consumed = true;
      return res;
    }
  }
  // Armed order: the click names the target region.
  if (armed_ && !region.empty()) {
    const auto cmd = *armed_;
    armed_.reset();
    res.consumed = true;
    auto* co = world.forces().find_company(selected_);
    if (!co) return res;
    if (cmd == Command::Move && sector_move(world, x, y, region)) {
      res.message = status_;
      return res;
    }
    const auto e = cmd == Command::Waypoint ? order_waypoint(world, selected_, region)
                                            : order_move(world, selected_, region);
    status_ = e == ForcesError::None ? co->name + " moving to " + region_name(world, region)
                                     : std::string(forces_error_text(e));
    res.message = status_;
    return res;
  }
  // Badges: front-most is last.
  for (auto it = marker_hits_.rbegin(); it != marker_hits_.rend(); ++it) {
    if (!it->rect.contains(static_cast<float>(x), static_cast<float>(y))) continue;
    res.consumed = true;
    if (it->id < 0) {
      // HQ badge: open the raise card.
      raise_open_ = true;
      resources_open_ = false;
      reinforce_mode_ = false;
      return res;
    }
    selected_ = static_cast<std::uint32_t>(it->id);
    if (const auto* co = world.forces().find_company(selected_)) {
      status_ = co->name + (region_view_ ? " selected. Right-click a state or province to move there."
                                         : " selected. Right-click a region to move.");
      res.message = status_;
      // On the globe a company marker opens its region view.
      if (!region_view_) res.open_region = co->region;
    }
    return res;
  }
  // Plain map click: the region becomes the focus for buying and building.
  if (!region.empty()) {
    if (const auto* r = find_region(world, region); r && r->country == world.player_country()) {
      focus_region_ = region;
    }
  }
  return res;
}

void WarRoom::paint(draw::Image& image, const WorldState& world, const MapProjector& proj,
                    float time_s) {
  paint_map(image, world, proj, time_s);
  paint_panels(image, world);
}

void WarRoom::paint_map(draw::Image& image, const WorldState& world, const MapProjector& proj,
                        float time_s) {
  // Hover from the previous frame's buttons (layout is stable frame to frame).
  hovered_id_ = 0;
  for (const auto& h : button_hits_) {
    if (in_rect(h.rect, pointer_x_, pointer_y_)) hovered_id_ = h.id;
  }
  button_hits_.clear();
  // Last frame's panels: badges keep out from under them.
  const std::vector<tacmap::RectF> last_panels = panel_rects_;
  panel_rects_.clear();
  engagement_rect_ = {};
  const auto& player = world.player_country();
  const auto& f = world.forces();
  const auto& map = f.map();
  if (player.empty() || !map || !proj.project) {
    marker_hits_.clear();
    return;
  }
  panels_ready_ = true;
  if (selected_ != 0 && !f.find_company(selected_)) selected_ = 0;
  // The player's supply, traced again only when the day or the depots change.
  if (supply_day_ != f.day() || supply_depots_ != f.depots().size() || supply_.country != player) {
    supply_ = trace_supply(world, player);
    supply_day_ = f.day();
    supply_depots_ = f.depots().size();
  }
  const SupplyMap& player_supply = supply_;

  std::unordered_map<std::string_view, const RegionState*> regions;
  regions.reserve(world.regions().size() * 2);
  for (const auto& r : world.regions()) regions.emplace(r.id, &r);

  auto project_region = [&](const std::string& id, Pt& out) -> bool {
    const auto* g = map->find(id);
    if (!g) return false;
    return proj.project(g->lat, g->lon, out.x, out.y);
  };
  // Site inside a region for a company / engagement (theater sectors at
  // close zoom), else the region centre.
  auto site_of = [&](const std::string& id, std::uint32_t key, MapSite& out) -> bool {
    if (proj.site && proj.site(id, key, out)) return true;
    const auto* g = map->find(id);
    if (!g) return false;
    out = MapSite{}; out.lat = g->lat; out.lon = g->lon;
    // Up close inside a big state its centre is off screen: gather there.
    if (proj.anchor) (void)proj.anchor(id, out.lat, out.lon);
    return true;
  };
  auto project_ring = [&](const MapSite& s) {
    std::vector<std::vector<Pt>> rings;
    std::vector<Pt> pts;
    for (const auto& [la, lo] : s.ring) {
      Pt q;
      if (!proj.project(la, lo, q.x, q.y)) return rings;
      pts.push_back(q);
    }
    if (pts.size() >= 3) rings.push_back(std::move(pts));
    return rings;
  };
  constexpr std::uint32_t k_engagement_key = 0x80000000u;
  engagement_site_.clear();
  engagement_site_detail_.clear();

  tacmap::OverlayScene scene;
  // Full badges, miniatures and order boxes belong to the region view (a
  // theater with sectors). On the globe companies are compact markers.
  const bool region_mode = proj.site || proj.region_view;
  scene.detail = region_mode ? std::max(proj.detail, 0.9f) : std::min(proj.detail, 0.3f);
  scene.flags = region_mode;
  region_view_ = scene.flags;
  scene.time_s = time_s;
  scene.keep_clear = last_panels;
  const float W = static_cast<float>(image.width());
  const float H = static_cast<float>(image.height());
  last_site_at_ = scene.flags ? proj.site_at : nullptr;
  last_unproject_ = scene.flags ? proj.unproject : nullptr;
  shown_at_.clear();
  engagement_sites_.clear();
  if (scene.flags) {
    // The theater title bar along the top stays readable.
    scene.keep_clear.push_back({0.f, 0.f, W, 78.f});
  } else {
    engagement_keys_.clear();
  }

  // Region view: a fight stands where the player can see it, on a sector
  // on screen and clear of the side panels. Chosen once per engagement so
  // it does not jump when the camera moves.
  auto engagement_key = [&](const std::string& region, std::uint32_t eng) -> std::uint32_t {
    const std::uint32_t base = k_engagement_key | eng;
    if (!scene.flags) return base;
    if (const auto it = engagement_keys_.find(eng); it != engagement_keys_.end()) return it->second;
    std::uint32_t pick = base;
    for (std::uint32_t i = 0; i < 16; ++i) {
      const std::uint32_t key = base ^ (i << 24);
      MapSite s;
      Pt q;
      if (!site_of(region, key, s) || !proj.project(s.lat, s.lon, q.x, q.y)) continue;
      // Room for the reticle up-left and the red text below.
      bool clear = q.x > 150.f && q.x < W * 0.62f && q.y > 170.f && q.y < H - 200.f;
      for (const auto& r : last_panels) {
        if (q.x > r.x - 260.f && q.x < r.x + r.w + 60.f && q.y > r.y - 60.f && q.y < r.y + r.h + 140.f) clear = false;
      }
      if (clear) {
        pick = key;
        break;
      }
    }
    engagement_keys_[eng] = pick;
    return pick;
  };
  // Engagement each own company is in: attacker or defender, for its order.
  std::unordered_map<std::uint32_t, const Engagement*> engagement_of;
  for (const auto& e : f.engagements()) engagement_of[e.id] = &e;
  struct InContact {
    std::uint32_t engagement;
    Pt ground;
    bool selected;
  };
  std::vector<InContact> in_contact;
  struct SectorRoute {
    Pt from;
    Pt to;
    std::uint32_t engagement;  // the move ends on this contact (0 = none)
    bool selected;
    Side side;
  };
  std::vector<SectorRoute> sector_routes;

  // Which companies to show: the player's, enemies at war, allies.
  std::unordered_map<std::string, int> per_region;
  std::vector<std::string> label_regions;
  auto add_label_region = [&](const std::string& id) {
    if (std::find(label_regions.begin(), label_regions.end(), id) == label_regions.end()) {
      label_regions.push_back(id);
    }
  };
  for (const auto& c : f.companies()) {
    const Side side = side_of(world, c.owner);
    if (side == Side::Neutral) continue;
    Pt ground;
    const auto* g0 = map->find(c.region);
    if (!g0) continue;
    // Hostile companies in a fight stand at the contact; the player's and
    // allies' companies keep their own site next to it.
    const bool at_contact = c.engagement != 0 && side == Side::Enemy;
    const std::uint32_t key = at_contact ? engagement_key(c.region, c.engagement) : c.id;
    MapSite here;
    (void)site_of(c.region, key, here);
    // In the region view the player's company in a fight stands off in the
    // sector next to the contact and attacks across into it.
    // A spot of its own (a sector move): it stands there, named after the
    // sector it is in.
    double own_lat = 0.0;
    double own_lon = 0.0;
    const bool placed = !at_contact && c.site_now(own_lat, own_lon);
    if (placed) {
      MapSite s;
      if (proj.site_at && proj.site_at(own_lat, own_lon, s)) {
        here = s;
      } else if (!proj.site) {
        here = MapSite{};
      }
      here.lat = own_lat;
      here.lon = own_lon;
    }
    MapSite contact_site;
    const bool attacking = scene.flags && c.engagement != 0 && side != Side::Enemy &&
                           site_of(c.region, engagement_key(c.region, c.engagement), contact_site);
    if (attacking && !placed) {
      double best = 1e30;
      const double kx = std::cos(contact_site.lat * 0.017453292519943295);
      for (std::uint32_t i = 0; i < 24; ++i) {
        MapSite s;
        if (!site_of(c.region, c.id ^ (i << 24), s) || s.name == contact_site.name) continue;
        const double dla = s.lat - contact_site.lat;
        const double dlo = (s.lon - contact_site.lon) * kx;
        const double d = dla * dla + dlo * dlo;
        if (d > 0.0 && d < best) {
          best = d;
          here = s;
        }
      }
    }
    double lat = here.lat;
    double lon = here.lon;
    if (!c.path.empty() && c.progress_km > 0.0) {
      if (const auto* g1 = map->find(c.path.front())) {
        const double leg = std::max(1.0, region_distance_km(*g0, *g1));
        const double t = std::clamp(c.progress_km / leg, 0.0, 1.0);
        // From where it stood toward the next region's centre.
        double dlon = g1->lon - here.lon;
        if (dlon > 180.0) dlon -= 360.0;
        if (dlon < -180.0) dlon += 360.0;
        lat = here.lat + (g1->lat - here.lat) * t;
        lon = here.lon + dlon * t;
      }
    }
    shown_at_[c.id] = {lat, lon};
    if (!proj.project(lat, lon, ground.x, ground.y)) continue;
    if (ground.x < -100.f || ground.y < -100.f || ground.x > W + 100.f || ground.y > H + 100.f) continue;
    if (at_contact && scene.flags) {
      // Hostiles hold the ground just beyond the reticle, up and right of
      // the sector name.
      ground.x += 70.f;
      ground.y -= 58.f;
    }
    // Spread several companies at one place around it.
    const bool state_scale = scene.flags && !proj.site && !placed;
    const int k = per_region[c.region + "/" + here.name + (at_contact ? "/hostile" : "")]++;
    if (state_scale && !at_contact) {
      // Region view at state scale: the state's name (and any contact)
      // keeps the middle; its companies stand in a ring around it, from
      // lower left round to the top.
      const float a = 3.5f - 0.75f * static_cast<float>(k % 7);
      const float r = 130.f + 60.f * static_cast<float>(k / 7);
      ground.x += r * std::cos(a);
      ground.y += r * 0.62f * std::sin(a) * -1.f;
    } else if (k > 0) {
      const float a = 0.9f + k * 2.1f;
      const float r = 30.f + 8.f * (k / 3);
      ground.x += r * std::cos(a);
      ground.y += r * 0.55f * std::sin(a);
    }
    tacmap::CompanyMarker m;
    m.id = static_cast<int>(c.id);
    m.ground = ground;
    m.title = c.name;
    m.side = side;
    m.selected = c.id == selected_;
    m.in_combat = c.engagement != 0;
    const auto role = company_role(c.units);
    m.glyph = glyph_for(role);
    m.miniature = miniature_for(role);
    m.strength01 = static_cast<float>(c.strength01());
    if (side == Side::Enemy) {
      m.subtitle = "[" + std::to_string(c.troops) + " HOSTILES]";
      const auto* oc = world.find_country(c.owner);
      if (oc) m.title = oc->name + " " + c.name;
      m.strength01 = -1.f;
    } else if (c.training_days > 0) {
      m.subtitle = (here.name.empty() ? region_name(world, c.region) : here.name) + " // training " +
                   std::to_string(c.training_days) + "d";
    } else if (side == Side::Own && needs_rotation(c)) {
      // Wounded heal only away from the front (P2d).
      m.needs_rest = true;
      m.subtitle = std::to_string(c.wounded) + " wounded // needs rest";
    } else {
      m.subtitle = here.name.empty() ? region_name(world, c.region)
                   : here.detail.empty() ? region_name(world, c.region) + ", " + here.name
                                         : here.name + ": " + here.detail;
    }
    if (side == Side::Own && map) {
      // Fix log item 17: say when a company is short of supply.
      const double sup = player_supply.at(*map, c.region);
      if (sup < ForcesParams::k_attrition_supply) m.subtitle += " // OUT OF SUPPLY";
      else if (sup < ForcesParams::k_refit_supply) m.subtitle += " // LOW SUPPLY";
    }
    // Sector move target, and whether it is the contact (an attack).
    MapSite move_to;
    bool move_attack = false;
    std::uint32_t move_engagement = 0;
    const bool moving_local = placed && c.site_moving && c.path.empty();
    if (moving_local) {
      if (!(proj.site_at && proj.site_at(c.site_to_lat, c.site_to_lon, move_to))) move_to = MapSite{};
      move_to.lat = c.site_to_lat;
      move_to.lon = c.site_to_lon;
      for (const auto& e : f.engagements()) {
        if (e.region != c.region || move_to.name.empty()) continue;
        MapSite es;
        if (site_of(e.region, engagement_key(e.region, e.id), es) && es.name == move_to.name) {
          move_attack = true;
          move_engagement = e.id;
        }
      }
    }
    if (m.selected) {
      const auto dest = company_destination(c);
      const auto* dg = map->find(dest);
      if (moving_local) {
        const std::string where = move_to.name.empty() ? std::string("NEW POSITION") : tacmap::upper(move_to.name);
        m.order_lines.push_back(std::string("ORDER: ") + (move_attack ? "ATTACK " : "MOVE TO ") + where);
        if (!move_to.detail.empty()) m.order_lines.push_back("(" + tacmap::upper(move_to.detail) + ") //");
        const double days = company_eta_days(world, c);
        char eta[48];
        if (days < 1.0) {
          std::snprintf(eta, sizeof(eta), "ETA: %.0fh // IN TRANSIT", std::max(1.0, std::ceil(days * 24.0)));
        } else {
          std::snprintf(eta, sizeof(eta), "ETA: %.0fd // IN TRANSIT", std::ceil(days));
        }
        m.order_lines.emplace_back(eta);
      } else if (!c.path.empty()) {
        char eta[48];
        std::snprintf(eta, sizeof(eta), "ETA: %.0fd //", std::ceil(company_eta_days(world, c)));
        m.order_lines.push_back("ORDER: " + std::string(c.order == CompanyOrder::Retreat ? "FALL BACK TO " : "MOVE TO ") +
                                tacmap::upper(region_name(world, dest)));
        m.order_lines.push_back("(" + tacmap::upper(dg ? title_case_terrain(dg->terrain) : "") + ") //");
        m.order_lines.push_back(eta);
        m.order_lines.emplace_back(c.order == CompanyOrder::Retreat ? "RETREATING" : "REDEPLOYING");
      } else if (attacking) {
        const auto e = engagement_of.find(c.engagement);
        const bool attacker = e == engagement_of.end() || e->second->attacker == c.id;
        m.order_lines.push_back(std::string("ORDER: ") + (attacker ? "ATTACK " : "DEFEND ") +
                                tacmap::upper(contact_site.name.empty() ? region_name(world, c.region)
                                                                        : contact_site.name));
        if (!contact_site.detail.empty()) m.order_lines.push_back("(" + tacmap::upper(contact_site.detail) + ") //");
        m.order_lines.emplace_back(e != engagement_of.end() && e->second->awaiting_player ? "IN CONTACT // AWAITING ORDERS"
                                                                                        : "IN CONTACT");
      } else if (c.engagement != 0) {
        m.order_lines = {"ORDER: ENGAGED IN " + tacmap::upper(region_name(world, c.region)), "AWAITING ORDERS"};
      } else if (c.training_days > 0) {
        m.order_lines = {"TRAINING: " + std::to_string(c.training_days) + "d LEFT", force_detail(c)};
      } else {
        m.order_lines = {std::string("ORDER: ") + (c.order == CompanyOrder::Defend ? "DEFEND " : "HOLD ") +
                             tacmap::upper(region_name(world, c.region)),
                         force_detail(c)};
      }
      if (m.needs_rest) {
        m.order_lines.push_back("WOUNDED: " + std::to_string(c.wounded) + " // HEAL AWAY FROM THE FRONT");
      }
    }
    if (attacking) in_contact.push_back({c.engagement, ground, m.selected});
    scene.companies.push_back(std::move(m));
    if (side == Side::Own) add_label_region(c.region);

    // Sector move: a dashed route to the target sector (drawn once the
    // contacts are placed, so an attack ends on the reticle).
    if (moving_local && (side == Side::Own || scene.detail > 0.6f)) {
      Pt q;
      if (proj.project(move_to.lat, move_to.lon, q.x, q.y)) {
        sector_routes.push_back({ground, q, move_engagement, c.id == selected_, side});
      }
    }
    // Paths of own companies (and enemies at high zoom).
    if (!c.path.empty() && (side == Side::Own || scene.detail > 0.6f)) {
      tacmap::MovePath p;
      p.side = side;
      p.selected = c.id == selected_;
      p.points.push_back(ground);
      bool ok = true;
      double plat = lat;
      double plon = lon;
      for (const auto& id : c.path) {
        MapSite st;
        if (!site_of(id, c.id, st)) {
          ok = false;
          break;
        }
        Pt q;
        if (proj.project(st.lat, st.lon, q.x, q.y)) {
          p.points.push_back(q);
          plat = st.lat;
          plon = st.lon;
          continue;
        }
        // Off screen (close zoom): run the route to the furthest visible
        // point toward the next stop, so it leaves the view in its direction.
        double dlon = st.lon - plon;
        if (dlon > 180.0) dlon -= 360.0;
        if (dlon < -180.0) dlon += 360.0;
        double lo = 0.0;
        double hi = 1.0;
        Pt last{};
        bool any = false;
        for (int it = 0; it < 18; ++it) {
          const double t = 0.5 * (lo + hi);
          Pt r;
          if (proj.project(plat + (st.lat - plat) * t, plon + dlon * t, r.x, r.y)) {
            lo = t;
            last = r;
            any = true;
          } else {
            hi = t;
          }
        }
        if (any) p.points.push_back(last);
        break;
      }
      const auto* dest = find_region(world, c.path.back());
      p.attack = dest && world.at_war(c.owner, dest->country);
      // Close sector view: a route to another region only shows its first
      // stretch, an arrow pointing the way, not a line across the map.
      if (proj.site && p.points.size() >= 2) {
        constexpr float k_max_len = 260.f;
        std::vector<Pt> cut{p.points.front()};
        float run = 0.f;
        for (std::size_t i = 1; i < p.points.size(); ++i) {
          const Pt a = cut.back();
          const Pt b = p.points[i];
          const float d = std::hypot(b.x - a.x, b.y - a.y);
          if (run + d <= k_max_len) {
            cut.push_back(b);
            run += d;
            continue;
          }
          const float t = d > 0.f ? (k_max_len - run) / d : 0.f;
          cut.push_back({a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t});
          break;
        }
        p.points = std::move(cut);
      }
      if (ok && p.points.size() >= 2) scene.paths.push_back(std::move(p));
      if (side == Side::Own) add_label_region(c.path.back());
    }
  }

  // HQ & supply depot at the player's capital.
  if (const auto* pc = world.find_country(player)) {
    Pt q;
    const auto* cap = find_region(world, pc->capital_region);
    if (cap && cap->country == player && project_region(pc->capital_region, q)) {
      tacmap::CompanyMarker hq;
      hq.id = -1;
      hq.ground = {q.x - 60.f, q.y + 30.f};
      hq.title = "HQ & Supply Depot";
      hq.subtitle = cap->name;
      hq.glyph = Glyph::Headquarters;
      hq.miniature = Miniature::Gun;
      hq.side = Side::Own;
      scene.companies.push_back(std::move(hq));
    }
    // The player's other supply depots.
    for (const auto& d : f.depots()) {
      const auto* dr = find_region(world, d);
      if (!dr || dr->country != player || d == pc->capital_region || !project_region(d, q)) continue;
      tacmap::CompanyMarker dm;
      dm.id = -2;
      dm.ground = {q.x - 60.f, q.y + 30.f};
      dm.title = "Supply Depot";
      dm.subtitle = dr->name;
      dm.glyph = Glyph::Headquarters;
      dm.miniature = Miniature::Gun;
      dm.side = Side::Own;
      scene.companies.push_back(std::move(dm));
    }
  }

  // Region view: a sector under the cursor in the selected company's own
  // region is a sector move ([MOVE], or [MOVE / ATTACK] onto the contact).
  if (const auto* sel = f.find_company(selected_);
      scene.flags && sel && sel->owner == player && sel->engagement == 0 && sel->training_days == 0 &&
      hovered_region_ == sel->region && proj.unproject && proj.site_at) {
    double hlat = 0.0;
    double hlon = 0.0;
    MapSite hs;
    if (proj.unproject(pointer_x_, pointer_y_, hlat, hlon) && proj.site_at(hlat, hlon, hs)) {
      bool contact = false;
      for (const auto& e : f.engagements()) {
        MapSite es;
        if (e.region == sel->region && site_of(e.region, engagement_key(e.region, e.id), es) && es.name == hs.name) {
          contact = true;
        }
      }
      scene.hint = {{static_cast<float>(pointer_x_), static_cast<float>(pointer_y_)},
                    contact ? "[MOVE / ATTACK]" : "[MOVE]", true};
    }
  }
  // Preview of the route under the cursor for the selected company.
  if (const auto* sel = f.find_company(selected_);
      sel && sel->owner == player && !hovered_region_.empty() && hovered_region_ != sel->region &&
      sel->engagement == 0 && scene.detail >= 0.35f) {
    const auto* hr = find_region(world, hovered_region_);
    const bool enemy = hr && world.at_war(player, hr->country);
    std::string hint;
    if (armed_ || sel->path.empty()) {
      const std::string from = armed_ == Command::Waypoint && !sel->path.empty() ? sel->path.back() : sel->region;
      const auto path = find_path(world, player, from, hovered_region_);
      if (!path.empty() && armed_) {
        tacmap::MovePath p;
        p.side = Side::Own;
        Pt q;
        if (project_region(from, q)) p.points.push_back(q);
        for (const auto& id : path) {
          if (project_region(id, q)) p.points.push_back(q);
        }
        if (p.points.size() >= 2) scene.paths.push_back(std::move(p));
      }
      hint = path.empty() ? "[NO ROUTE]" : (enemy ? "[ATTACK]" : "[MOVE / REINFORCE]");
    }
    if (!hint.empty()) {
      scene.hint = {{static_cast<float>(pointer_x_), static_cast<float>(pointer_y_)}, hint, true};
    }
    if (enemy && proj.region_outline) {
      tacmap::RegionHighlight h;
      h.rings = proj.region_outline(hovered_region_);
      h.side = Side::Enemy;
      h.filled = true;
      if (!h.rings.empty()) scene.regions.push_back(std::move(h));
    }
  }

  // Contacts: pending player engagements and fresh battle reports.
  // Contact names: the enemy side carries its country ("NIGER 1ST INFANTRY CO.").
  auto contact_name = [&](const std::string& name, const std::string& country) {
    std::string n = short_name(name);
    if (country != player) {
      if (const auto* oc = world.find_country(country)) n = tacmap::upper(oc->name) + " " + n;
    }
    return n;
  };
  std::unordered_map<std::uint32_t, Pt> contact_at;
  auto add_contact = [&](const std::string& region, std::uint32_t engagement, const std::string& a,
                         const std::string& d) -> MapSite {
    MapSite s;
    Pt q;
    if (!site_of(region, engagement_key(region, engagement), s) || !proj.project(s.lat, s.lon, q.x, q.y)) {
      return MapSite{};
    }
    tacmap::ContactMarker k;
    // Region view: the reticle sits up-left of the sector name, the red
    // text under it (the name stays readable between them).
    k.at = scene.flags ? Pt{q.x - 78.f, q.y - 52.f} : Pt{q.x - 70.f, q.y - 6.f};
    contact_at[engagement] = k.at;
    engagement_sites_[engagement] = s;
    const std::string where = tacmap::upper(s.name.empty() ? region_name(world, region) : s.name);
    k.line1 = scene.flags ? "ENGAGEMENT COMMENCING AT " + where + " //" : "CONTACT IN " + where;
    k.line2 = a + " VS " + d;
    scene.contacts.push_back(std::move(k));
    tacmap::RegionHighlight h;
    h.rings = s.ring.empty() ? (proj.region_outline ? proj.region_outline(region)
                                                    : std::vector<std::vector<Pt>>{})
                             : project_ring(s);
    h.side = Side::Enemy;
    // Region view: the contested sector, or the whole state, is a front.
    h.front = scene.flags;
    if (!h.rings.empty()) scene.regions.push_back(std::move(h));
    return s;
  };
  for (const auto& e : f.engagements()) {
    if (e.attacker_country != player && e.defender_country != player) continue;
    const auto in = engagement_input(world, e);
    const auto name = add_contact(e.region, e.id, contact_name(in.attacker.name, e.attacker_country),
                                  contact_name(in.defender.name, e.defender_country));
    if (e.awaiting_player && engagement_site_.empty()) {
      engagement_site_ = name.name;
      engagement_site_detail_ = name.detail;
    }
  }
  for (const auto& r : f.recent_reports()) {
    if (r.attacker_country != player && r.defender_country != player) continue;
    if (f.day() > r.day + 2) continue;
    (void)add_contact(r.region, r.id, contact_name(r.attacker_name, r.attacker_country),
                      contact_name(r.defender_name, r.defender_country));
  }
  // Sector moves: dashed routes, an attack ending at the contact's reticle.
  for (const auto& r : sector_routes) {
    Pt to = r.to;
    bool attack = false;
    if (r.engagement != 0) {
      if (const auto it = contact_at.find(r.engagement); it != contact_at.end()) {
        to = it->second;
        attack = true;
      }
    }
    const float dx = to.x - r.from.x;
    const float dy = to.y - r.from.y;
    const float len = std::hypot(dx, dy);
    if (len < 60.f) continue;
    const Pt u{dx / len, dy / len};
    const Pt start{r.from.x + u.x * 46.f, r.from.y + u.y * 20.f};
    const Pt tip = attack ? Pt{to.x - u.x * 30.f, to.y - u.y * 30.f} : to;
    const Pt mid{(start.x + tip.x) * 0.5f + u.y * len * 0.08f, (start.y + tip.y) * 0.5f - u.x * len * 0.08f};
    tacmap::MovePath p;
    p.side = r.side;
    p.selected = r.selected;
    p.attack = true;  // no waypoint dots on a sector move
    p.points = {start, mid, tip};
    scene.paths.push_back(std::move(p));
  }
  // Attack arrows from the player's companies into their contact.
  for (const auto& ic : in_contact) {
    const auto it = contact_at.find(ic.engagement);
    if (it == contact_at.end()) continue;
    const Pt a = ic.ground;
    const Pt b = it->second;
    const float dx = b.x - a.x;
    const float dy = b.y - a.y;
    const float len = std::hypot(dx, dy);
    if (len < 90.f) continue;
    // Leave the ground ring and stop at the reticle's edge, bowing a little.
    const Pt ux{dx / len, dy / len};
    const Pt start{a.x + ux.x * 46.f, a.y + ux.y * 20.f};
    const Pt tip{b.x - ux.x * 30.f, b.y - ux.y * 30.f};
    const Pt mid{(start.x + tip.x) * 0.5f + ux.y * len * 0.08f, (start.y + tip.y) * 0.5f - ux.x * len * 0.08f};
    tacmap::MovePath p;
    p.side = Side::Own;
    p.selected = ic.selected;
    p.attack = true;
    p.points = {start, mid, tip};
    scene.paths.push_back(std::move(p));
  }

  // Place names for the regions in play (the region view names its own).
  if (scene.detail >= 0.5f && !scene.flags) {
    for (const auto& id : label_regions) {
      Pt q;
      const auto* g = map->find(id);
      if (!g || !project_region(id, q)) continue;
      scene.labels.push_back({{q.x + 70.f, q.y + 26.f}, region_name(world, id), title_case_terrain(g->terrain), false});
    }
  }

  marker_hits_ = tacmap::paint_overlay(image, scene);
}

void WarRoom::paint_panels(draw::Image& image, const WorldState& world) {
  if (!panels_ready_) return;
  panels_ready_ = false;
  const auto& player = world.player_country();
  const auto& f = world.forces();
  const auto& map = f.map();
  const float W = static_cast<float>(image.width());
  const float H = static_cast<float>(image.height());
  // ------------------------------------------------------------ panels
  const float right_w = std::min(480.f, W * 0.30f);
  const float right_x = W - right_w - 16.f;
  float right_y = 104.f;

  if (const auto* e = player_engagement(world)) {
    const auto in = engagement_input(world, *e);
    tacmap::EngagementPanelView v;
    v.flags = region_view_;
    v.title = "COMPANY ENGAGEMENT //";
    const auto* g = map->find(e->region);
    // "SECTOR B-4: INDUSTRIAL OUTSKIRTS" in the region view, else the region
    // and its terrain class.
    const std::string terrain_word = g ? title_case_terrain(g->terrain) : std::string("plains");
    v.subtitle = engagement_site_.empty()
                     ? tacmap::upper(region_name(world, e->region)) + ": " + tacmap::upper(terrain_word)
                     : tacmap::upper(engagement_site_) + ": " +
                           tacmap::upper(engagement_site_detail_.empty() ? region_name(world, e->region) + " " +
                                                                               terrain_word
                                                                         : engagement_site_detail_);
    const bool player_attacks = in.player_is_attacker;
    const auto& mine = player_attacks ? in.attacker : in.defender;
    const auto& theirs = player_attacks ? in.defender : in.attacker;
    auto line = [&](const ForceSide& s, Side side) {
      tacmap::ForceLine l;
      l.name = s.name;
      char buf[64];
      if (side == Side::Enemy) {
        std::snprintf(buf, sizeof(buf), "%d Hostiles%s", s.troops,
                      s.vehicles > 0 ? (", " + std::to_string(s.vehicles) + " Vehicles").c_str() : "");
      } else {
        std::snprintf(buf, sizeof(buf), "%d Men, %d Vehicles", s.troops, s.vehicles);
      }
      l.detail = buf;
      l.side = side;
      if (s.company != 0) {
        l.glyph = glyph_for(company_role(s.units));
      } else {
        l.glyph = Glyph::Militia;
      }
      return l;
    };
    v.attacker = line(mine, Side::Own);
    v.defender = line(theirs, Side::Enemy);
    if (theirs.company != 0) {
      if (const auto* oc = world.find_country(theirs.country)) v.defender.name = oc->name + " " + theirs.name;
    }
    v.intro = tacmap::wrap_text(
        "Engagement split into company-sized tactical combat. You can fight this company "
        "battle yourself or auto-resolve:",
        right_w - 40.f, 17);
    v.fight_available = manual_available_;
    v.fight_lines = manual_available_
                        ? std::vector<std::string>{"Command Lead Squad (8-10 units)", "on tactical grid alongside",
                                                   short_name(mine.name) + " AI units.",
                                                   "Results feed back to strategy:",
                                                   "casualties, equipment, territory."}
                        : std::vector<std::string>{"Tactical layer not installed", "in this build."};
    // Estimate from the same resolver and seed the Auto-resolve button uses:
    // the tactical rules in the game, the strategic fallback without them.
    if (estimate_engagement_ != e->id || estimate_seed_ != e->seed) {
      estimate_ = world.forces().has_resolver() ? world.forces().resolver()(in)
                                                : auto_resolve_engagement(in);
      estimate_engagement_ = e->id;
      estimate_seed_ = e->seed;
    }
    const auto& est = estimate_;
    const int my_cas = player_attacks ? est.attacker_killed + est.attacker_wounded
                                      : est.defender_killed + est.defender_wounded;
    // Losses as a share of national army strength, the way the sim takes
    // them (the killed leave national strength); the company share when the
    // player's country has no strength left to compare against.
    const int my_killed = player_attacks ? est.attacker_killed : est.defender_killed;
    const auto* own = world.find_country(player);
    char cas[64];
    if (own != nullptr && own->army_strength > 0.0) {
      const double pct = 100.0 * my_killed * ForcesParams::k_strength_per_soldier / own->army_strength;
      std::snprintf(cas, sizeof(cas), "Est. loss: -%.2f%% Army Strength.", pct);
    } else {
      const double pct = mine.troops > 0 ? 100.0 * my_cas / mine.troops : 0.0;
      std::snprintf(cas, sizeof(cas), "Estimated casualties: %.0f-%.0f%%.", std::max(0.0, pct - 5.0), pct + 5.0);
    }
    v.auto_lines = {"Simulate engagement immediately", "based on numbers & terrain.", cas};
    const std::string co = short_name(mine.name);
    v.feedback_lines = {"STRATEGIC FEEDBACK LINK:"};
    for (const auto& l : tacmap::wrap_text(co + " losses will impact national Army Strength. Winning takes " +
                                               region_name(world, e->region) +
                                               " and its resource sites. Captured regions start restless.",
                                           right_w - 40.f, 17)) {
      v.feedback_lines.push_back(l);
    }
    v.hovered_button = hovered_id_ == k_fight ? tacmap::k_button_fight
                       : hovered_id_ == k_auto ? tacmap::k_button_auto
                                               : 0;
    const RectF area{right_x, right_y, right_w, H - right_y - 80.f};
    const auto hits = tacmap::paint_engagement_panel(image, area, v);
    for (const auto& h : hits) {
      button_hits_.push_back({h.id == tacmap::k_button_fight ? k_fight : k_auto, h.rect});
    }
    engagement_rect_ = {area.x, area.y, area.w, std::min(area.h, tacmap::engagement_panel_height(v))};
    panel_rects_.push_back(engagement_rect_);
  } else if (raise_open_) {
    paint_raise(image, world);
  } else if (resources_open_) {
    paint_resources(image, world);
  }

  // Command bar, bottom centre.
  tacmap::CommandBarView bar;
  const auto* sel = f.find_company(selected_);
  const bool own_sel = sel && sel->owner == player;
  for (std::size_t i = 0; i < k_cmd_labels.size(); ++i) {
    bar.buttons.emplace_back(k_cmd_labels[i]);
    const auto c = static_cast<Command>(i);
    const bool needs_sel = c == Command::Move || c == Command::Defend || c == Command::Retreat ||
                           c == Command::Reinforce || c == Command::Waypoint;
    bar.enabled.push_back(!needs_sel || own_sel);
  }
  if (armed_) bar.active = static_cast<int>(*armed_);
  else if (raise_open_) bar.active = static_cast<int>(reinforce_mode_ ? Command::Reinforce : Command::Raise);
  else if (resources_open_) bar.active = static_cast<int>(Command::Resources);
  if (hovered_id_ >= k_cmd_base && hovered_id_ < k_cmd_base + static_cast<int>(Command::Count)) {
    bar.hovered = hovered_id_ - k_cmd_base;
  }
  {
    draw::Image probe(1, 1);
    const auto widths = tacmap::paint_command_bar(probe, {0.f, 1.f}, bar);
    float total = 0.f;
    for (const auto& h : widths) total = std::max(total, h.rect.x + h.rect.w);
    const float x0 = std::max(16.f, (W - total) * 0.5f);
    const auto hits = tacmap::paint_command_bar(image, {x0, H - 14.f}, bar);
    for (const auto& h : hits) {
      const bool enabled = bar.enabled.empty() || bar.enabled[static_cast<std::size_t>(h.id)];
      if (enabled) button_hits_.push_back({k_cmd_base + h.id, h.rect});
    }
    if (!hits.empty()) {
      RectF r = hits.front().rect;
      r.x -= 10.f;
      r.y -= 7.f;
      r.w = hits.back().rect.x + hits.back().rect.w - r.x + 10.f;
      r.h += 14.f;
      panel_rects_.push_back(r);
    }
  }

  // Status line above the bar.
  if (!status_.empty()) {
    tacmap::Canvas cv(image);
    const int w = tacmap::Canvas::text_width(status_, 16, text::Face::Mono);
    cv.text(status_, (W - w) * 0.5f, H - 96.f, 16, {214, 236, 244, 255}, text::Face::Mono);
  }
  paint_reports(image, world);
}

void WarRoom::paint_raise(draw::Image& image, const WorldState& world) {
  const float W = static_cast<float>(image.width());
  const float w = std::min(480.f, W * 0.30f);
  const auto& player = world.player_country();
  const auto* pc = world.find_country(player);
  if (!pc) return;
  const double per = money_per_musd(world, player);
  const double treasury_musd = per > 0.0 ? pc->treasury / per : 0.0;
  tacmap::CardView v;
  const auto* co = world.forces().find_company(selected_);
  const std::string where = reinforce_mode_ && co ? co->region : buy_region(world);
  v.title = reinforce_mode_ && co ? "REINFORCE // " + tacmap::upper(co->name) : "RAISE COMPANY //";
  v.subtitle = "IN " + tacmap::upper(region_name(world, where)) + " // TREASURY " + money_text(treasury_musd);
  int existing = reinforce_mode_ && co ? co->unit_count() : 0;
  int total = existing;
  for (const auto n : basket_) total += n;
  for (std::size_t k = 0; k < k_unit_kind_count; ++k) {
    const auto& s = unit_spec(static_cast<UnitKind>(k));
    tacmap::CardRow r;
    char left[64];
    std::snprintf(left, sizeof(left), "%dx %s", static_cast<int>(basket_[k]), std::string(s.name).c_str());
    r.left = left;
    r.right = money_text(s.cost_musd) + " ea";
    r.button = "+";
    r.button_id = k_basket_plus + static_cast<int>(k) * 2;
    r.button_enabled = total < k_max_units_per_company;
    r.button2 = "-";
    r.button2_id = k_basket_minus + static_cast<int>(k) * 2;
    r.button2_enabled = basket_[k] > 0;
    r.has_glyph = true;
    const auto kind = static_cast<UnitKind>(k);
    UnitCounts one{};
    one[k] = 1;
    r.glyph = glyph_for(company_role(one));
    (void)kind;
    r.left_color = basket_[k] > 0 ? Rgba{226, 240, 246, 255} : Rgba{150, 166, 176, 255};
    // What one unit is: men, vehicles, fighting power, running cost.
    char sub[120];
    std::snprintf(sub, sizeof(sub), "%d men%s, atk %.0f def %.0f, %s/yr", s.troops,
                  s.vehicles > 0 ? (", " + std::to_string(s.vehicles) + " veh").c_str() : "", s.attack, s.defense,
                  money_text(s.upkeep_musd_year).c_str());
    r.sub = sub;
    v.rows.push_back(std::move(r));
  }
  const double cost = units_cost_musd(basket_);
  int men = 0, veh = 0, days = 0;
  double upkeep = 0.0;
  for (std::size_t k = 0; k < k_unit_kind_count; ++k) {
    const auto& s = unit_spec(static_cast<UnitKind>(k));
    men += basket_[k] * s.troops;
    veh += basket_[k] * s.vehicles;
    upkeep += basket_[k] * s.upkeep_musd_year;
    if (basket_[k] > 0) days = std::max(days, s.build_days);
  }
  // What the money buys and what it costs afterwards, in plain words.
  double atk = 0.0, def = 0.0;
  for (std::size_t k = 0; k < k_unit_kind_count; ++k) {
    const auto& s = unit_spec(static_cast<UnitKind>(k));
    atk += basket_[k] * s.attack;
    def += basket_[k] * s.defense;
  }
  double avg_atk = 0.0;
  int n_own = 0;
  for (const auto& c : world.forces().companies()) {
    if (c.owner != player) continue;
    double a = 0.0;
    for (std::size_t k = 0; k < k_unit_kind_count; ++k) a += c.units[k] * unit_spec(static_cast<UnitKind>(k)).attack;
    avg_atk += a * c.strength01();
    ++n_own;
  }
  if (n_own > 0) avg_atk /= n_own;
  const auto sum = world.forces().summary_of(player);
  const double income = sum.resource_revenue_musd_year;
  const double upkeep_after = sum.upkeep_musd_year + upkeep;
  const Rgba good{130, 220, 170, 255};
  const Rgba warn{240, 190, 100, 255};
  const Rgba bad{240, 120, 110, 255};
  const Rgba plain{170, 186, 196, 255};
  char f1[128], f2[128], f3[128], f4[128], f5[128];
  if (cost <= 0.0) {
    std::snprintf(f1, sizeof(f1), "Add units with + to build a company.");
    v.footer = {f1, std::string("Units: ") + std::to_string(total) + " of " + std::to_string(k_max_units_per_company) + "."};
    v.footer_colors = {plain, plain};
  } else {
    std::snprintf(f1, sizeof(f1), "YOU GET: %d men, %d vehicles, ready in %d days.", men, veh, days);
    if (avg_atk > 0.0) {
      std::snprintf(f2, sizeof(f2), "POWER: atk %.0f def %.0f (%.1fx your average company)", atk, def, atk / avg_atk);
    } else {
      std::snprintf(f2, sizeof(f2), "POWER: atk %.0f def %.0f", atk, def);
    }
    std::snprintf(f3, sizeof(f3), "COST: %s now, then %s/yr upkeep.", money_text(cost).c_str(),
                  money_text(upkeep).c_str());
    const double after = treasury_musd - cost;
    if (after >= 0.0) {
      std::snprintf(f4, sizeof(f4), "TREASURY: %s -> %s after.", money_text(treasury_musd).c_str(),
                    money_text(after).c_str());
    } else {
      std::snprintf(f4, sizeof(f4), "NOT ENOUGH MONEY: %s short.", money_text(-after).c_str());
    }
    // Upkeep comes out of the treasury every day; show its weight.
    const double share = treasury_musd > 0.0 ? upkeep_after / treasury_musd : 1.0;
    if (income > 0.0) {
      std::snprintf(f5, sizeof(f5), "ARMY UPKEEP after: %s/yr (resources earn %s/yr).",
                    money_text(upkeep_after).c_str(), money_text(income).c_str());
    } else {
      std::snprintf(f5, sizeof(f5), "ARMY UPKEEP after: %s/yr, %.0f%% of treasury a year.",
                    money_text(upkeep_after).c_str(), share * 100.0);
    }
    v.footer = {f1, f2, f3, f4, f5};
    v.footer_colors = {plain, plain, plain, after >= 0.0 ? plain : bad,
                       (income > 0.0 ? upkeep_after <= income : share <= 0.25) ? good : warn};
  }
  v.action = (reinforce_mode_ ? "[ REINFORCE  " : "[ RAISE COMPANY  ") + money_text(cost) + " ]";
  v.action_id = k_raise_action;
  v.action_enabled = cost > 0.0 && cost <= treasury_musd && !where.empty();
  v.hovered = hovered_id_;
  const RectF area{W - w - 16.f, 104.f, w, 0.f};
  const auto hits = tacmap::paint_card(image, area, v);
  for (const auto& h : hits) button_hits_.push_back({h.id, h.rect});
  panel_rects_.push_back({area.x, area.y, area.w, tacmap::card_height(v)});
}

void WarRoom::paint_resources(draw::Image& image, const WorldState& world) {
  const float W = static_cast<float>(image.width());
  const float w = std::min(480.f, W * 0.30f);
  const auto& player = world.player_country();
  const auto* pc = world.find_country(player);
  const auto& map = world.forces().map();
  if (!pc || !map) return;
  const double per = money_per_musd(world, player);
  const double treasury_musd = per > 0.0 ? pc->treasury / per : 0.0;
  const std::string where = buy_region(world);
  const auto* g = map->find(where);
  const auto* reg = find_region(world, where);
  tacmap::CardView v;
  v.title = "RESOURCES // " + tacmap::upper(region_name(world, where));
  v.subtitle = "TREASURY " + money_text(treasury_musd) + " // CLICK YOUR REGIONS";
  SiteLevels levels{};
  if (const auto it = world.forces().sites().find(where); it != world.forces().sites().end()) {
    levels = it->second;
  }
  const double scale = g ? std::clamp(g->area_km2 / 20000.0, 0.25, 4.0) : 1.0;
  bool any = false;
  for (std::size_t k = 0; g && k < k_resource_kind_count; ++k) {
    if (g->deposits[k] <= 0.0) continue;
    any = true;
    const auto kind = static_cast<ResourceKind>(k);
    tacmap::CardRow r;
    char left[64];
    std::snprintf(left, sizeof(left), "%s  L%d/%d  deposit %.0f%%", std::string(resource_name(kind)).c_str(),
                  levels[k], k_max_site_level, g->deposits[k] * 100.0);
    r.left = left;
    const double infra = reg ? reg->infrastructure : 0.5;
    const double rev = site_revenue_musd_year(kind, g->deposits[k], levels[k], infra) * scale;
    r.right = levels[k] > 0 ? "+" + money_text(rev) + "/yr" : "not built";
    r.has_glyph = true;
    r.glyph = glyph_for(kind);
    if (levels[k] < k_max_site_level) {
      const double cost = site_cost_musd(kind, levels[k]) * scale;
      // The outcome of the next level: extra income and payback time.
      const double next = site_revenue_musd_year(kind, g->deposits[k], levels[k] + 1, infra) * scale;
      const double gain = next - rev;
      char sub[120];
      if (gain > 0.0) {
        std::snprintf(sub, sizeof(sub), "Level %d: +%s/yr more, pays back in %.1f yrs", levels[k] + 1,
                      money_text(gain).c_str(), cost / gain);
      } else {
        std::snprintf(sub, sizeof(sub), "Level %d adds no income here", levels[k] + 1);
      }
      r.sub = sub;
      r.sub_color = cost <= treasury_musd ? Rgba{130, 220, 170, 255} : Rgba{150, 170, 182, 255};
      r.button = "BUILD " + money_text(cost);
      r.button_id = k_site_base + static_cast<int>(k);
      r.button_enabled = cost <= treasury_musd;
    } else {
      r.sub = "Fully built";
    }
    v.rows.push_back(std::move(r));
  }
  {
    // Fix log item 17: a supply depot extends how far armies are supplied
    // past held ground, and keeps a cut-off pocket supplied.
    tacmap::CardRow r;
    r.has_glyph = true;
    r.glyph = Glyph::Headquarters;
    const bool here = world.forces().has_depot(where);
    const int held = depots_held(world, player);
    r.left = "Supply depot";
    r.right = here ? "built" : std::to_string(held) + "/" + std::to_string(ForcesParams::k_max_depots) + " held";
    if (!here) {
      const double cost = ForcesParams::k_depot_cost_musd;
      r.sub = "Supplies armies up to " + std::to_string(static_cast<int>(ForcesParams::k_depot_reach_km)) +
              " km past your lines, -" + money_text(ForcesParams::k_depot_upkeep_musd_year) + "/yr";
      r.sub_color = cost <= treasury_musd ? Rgba{130, 220, 170, 255} : Rgba{150, 170, 182, 255};
      r.button = "BUILD " + money_text(cost);
      r.button_id = k_build_depot;
      r.button_enabled = cost <= treasury_musd && held < ForcesParams::k_max_depots;
    } else {
      r.sub = "Supplies armies up to " + std::to_string(static_cast<int>(ForcesParams::k_depot_reach_km)) +
              " km past your lines";
    }
    v.rows.push_back(std::move(r));
  }
  if (!any) {
    tacmap::CardRow r;
    r.left = "No deposits here. Try another region.";
    r.left_color = {170, 186, 196, 255};
    v.rows.push_back(r);
  }
  v.hovered = hovered_id_;
  const auto sum = world.forces().summary_of(player);
  const double net = sum.resource_revenue_musd_year - sum.upkeep_musd_year;
  v.footer = {"Sites pay whoever holds the region, every day.",
              "RESOURCE INCOME +" + money_text(sum.resource_revenue_musd_year) + "/yr (all regions)",
              "ARMY UPKEEP -" + money_text(sum.upkeep_musd_year) + "/yr (" + std::to_string(sum.companies) +
                  " companies, " + std::to_string(sum.troops) + " men)",
              std::string("NET ") + (net >= 0.0 ? "+" : "-") + money_text(std::fabs(net)) + "/yr from forces and sites"};
  v.footer_colors = {Rgba{150, 170, 182, 255}, Rgba{130, 220, 170, 255}, Rgba{240, 190, 100, 255},
                     net >= 0.0 ? Rgba{130, 220, 170, 255} : Rgba{240, 120, 110, 255}};
  const RectF area{W - w - 16.f, 104.f, w, 0.f};
  const auto hits = tacmap::paint_card(image, area, v);
  for (const auto& h : hits) button_hits_.push_back({h.id, h.rect});
  panel_rects_.push_back({area.x, area.y, area.w, tacmap::card_height(v)});
}

void WarRoom::paint_reports(draw::Image& image, const WorldState& world) {
  const auto& player = world.player_country();
  std::vector<const EngagementReport*> mine;
  for (auto it = world.forces().recent_reports().rbegin(); it != world.forces().recent_reports().rend(); ++it) {
    if (it->attacker_country == player || it->defender_country == player) mine.push_back(&*it);
    if (mine.size() >= 4) break;
  }
  // Wars declared by AI countries in the last 90 days (fix log item 8), with
  // their reason, newest first.
  std::vector<const WarDeclaration*> wars;
  const auto& decl = world.forces().war_declarations();
  for (auto it = decl.rbegin(); it != decl.rend() && wars.size() < 2; ++it) {
    if (world.forces().day() <= it->day + 90) wars.push_back(&*it);
  }
  if (mine.empty() && wars.empty()) return;
  tacmap::CardView v;
  v.title = mine.empty() ? "WORLD NEWS" : "BATTLE REPORTS";
  for (const auto* d : wars) {
    const auto name = [&](const std::string& id) {
      const auto* c = world.find_country(id);
      return c ? c->name : id;
    };
    tacmap::CardRow row;
    row.left = "WAR  " + name(d->aggressor) + " v " + name(d->target);
    row.left_color = Rgba{236, 180, 110, 255};
    switch (d->reason) {
    case WarReason::DefendAlly: row.right = "ally"; break;
    case WarReason::ReclaimBreakaway: row.right = "breakaway"; break;
    case WarReason::BorderHostility: row.right = "border"; break;
    case WarReason::Opportunism: row.right = "turmoil"; break;
    }
    v.rows.push_back(std::move(row));
  }
  for (const auto* r : mine) {
    const bool we_attacked = r->attacker_country == player;
    const bool att_won = r->outcome.winner == EngagementWinner::Attacker;
    const bool we_won = (we_attacked && att_won) ||
                        (!we_attacked && r->outcome.winner == EngagementWinner::Defender);
    tacmap::CardRow row;
    row.left = (we_won ? "WON  " : (r->outcome.winner == EngagementWinner::Inconclusive ? "HELD " : "LOST ")) +
               region_name(world, r->region) + (r->region_captured ? " (taken)" : "");
    row.left_color = we_won ? Rgba{120, 220, 160, 255} : Rgba{236, 120, 110, 255};
    const int ours = we_attacked ? r->outcome.attacker_killed + r->outcome.attacker_wounded
                                 : r->outcome.defender_killed + r->outcome.defender_wounded;
    row.right = std::to_string(ours) + " cas.";
    v.rows.push_back(std::move(row));
  }
  const float W = static_cast<float>(image.width());
  const float H = static_cast<float>(image.height());
  const float w = std::min(380.f, W * 0.24f);
  const float h = tacmap::card_height(v);
  const RectF area{W - w - 16.f, H - h - 90.f, w, 0.f};
  if (engagement_rect_.w > 0.f && area.overlaps({engagement_rect_.x, engagement_rect_.y, engagement_rect_.w,
                                                  engagement_rect_.h})) {
    return;
  }
  (void)tacmap::paint_card(image, area, v);
  panel_rects_.push_back({area.x, area.y, area.w, h});
}

} // namespace gsg::warroom
