#include "common.hpp"

#include "gsg/ui/ui.hpp"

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

[[nodiscard]] bool in_rect(const RectF& r, int x, int y) {
  return r.contains(static_cast<float>(x), static_cast<float>(y));
}

} // namespace

Side side_of(const WorldState& w, std::string_view owner) {
  const auto& player = w.player_country();
  if (owner == player) return Side::Own;
  if (!player.empty() && w.at_war(player, owner)) return Side::Enemy;
  if (!player.empty() && w.allied(player, owner)) return Side::Allied;
  return Side::Neutral;
}

WarRoom::WarRoom() { reset(); }

void WarRoom::reset() {
  selected_ = 0;
  selected_fleet_ = 0;
  move_hint_ = {};
  ships_open_ = false;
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
  told_company_ = 0;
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
  if (selected_fleet_ != 0) {
    if (c == Command::Move) {
      armed_ = c;
      say("Click a region with a coast to sail there (right-click also sails).");
      return;
    }
    if (c == Command::Retreat) {
      run_fleet_button(world, k_fleet_home);
      return;
    }
  }
  switch (c) {
  case Command::Move:
  case Command::Waypoint:
    if (!own) {
      say("Select one of your companies first.");
      return;
    }
    armed_ = c;
    say(c == Command::Move ? "Click a region to move there (right-click also moves)."
                           : "Click a region to add a waypoint.");
    return;
  case Command::Defend:
    if (!own) {
      say("Select one of your companies first.");
      return;
    }
    if (const auto e = order_hold(world, selected_, true); e != ForcesError::None) {
      say(std::string(forces_error_text(e)));
      return;
    }
    say(co->name + " digs in and defends.");
    return;
  case Command::Retreat: {
    if (!own) {
      say("Select one of your companies first.");
      return;
    }
    const auto e = order_retreat(world, selected_);
    say(e == ForcesError::None ? co->name + (co->aboard() ? " turns back." : " falls back.")
                               : std::string(forces_error_text(e)));
    return;
  }
  case Command::Reinforce:
    if (!own) {
      say("Select one of your companies first.");
      return;
    }
    toggle_card(Command::Reinforce);
    basket_ = UnitCounts{};
    basket_[static_cast<std::size_t>(UnitKind::Rifle)] = 1;
    return;
  case Command::Raise:
  case Command::Resources:
  case Command::Design:
  case Command::Ships:
    toggle_card(c);
    return;
  case Command::Company:
    if (!own) {
      say("Select one of your companies first.");
      return;
    }
    toggle_card(c);
    return;
  case Command::Count:
    return;
  }
}

void WarRoom::toggle_card(Command c) {
  const bool raise = c == Command::Raise && !(raise_open_ && !reinforce_mode_);
  const bool reinforce = c == Command::Reinforce && !(raise_open_ && reinforce_mode_);
  const bool resources = c == Command::Resources && !resources_open_;
  const bool company = c == Command::Company && !company_open_;
  const bool design = c == Command::Design && !design_open_;
  const bool ships = c == Command::Ships && !ships_open_;
  raise_open_ = raise || reinforce;
  reinforce_mode_ = reinforce;
  resources_open_ = resources;
  company_open_ = company;
  design_open_ = design;
  ships_open_ = ships;
}

GearChoice WarRoom::raise_gear(const WorldState& world) const {
  if (raise_generation_ < k_generation_next) return gear_of_generation(raise_generation_);
  // The newest design of each vehicle, and standard gear for the rest.
  GearChoice gear{};
  for (const auto& d : world.forces().designs()) {
    const auto* s = d.owner == world.player_country() && design_ready(world, d.id) ? find_equipment(d.id) : nullptr;
    if (s) gear[static_cast<std::size_t>(s->unit)] = d.id;
  }
  return gear;
}

void WarRoom::run_design_button(WorldState& world, int id) {
  const std::string player = world.player_country();
  if (id >= k_design_chip) {
    const auto list = designs_of(world, player, design_.unit);
    const auto at = static_cast<std::size_t>(id - k_design_chip);
    if (at < list.size()) design_id_ = design_id_ == list[at]->id ? std::string{} : list[at]->id;
    return;
  }
  if (id == k_design_action && !design_id_.empty()) {
    const auto* s = find_equipment(design_id_);
    if (s && retire_design(world, design_id_)) status_ = s->name + " is no longer built. Those in service stay.";
    design_id_.clear();
    return;
  }
  design_id_.clear();
  if (id == k_design_action) {
    const auto r = start_design(world, player, design_);
    const auto* d = current_design(world, player);
    const auto* s = r.error == ForcesError::None && d ? find_equipment(d->id) : nullptr;
    status_ = s ? "Your engineers start on the " + s->name + "." : std::string(forces_error_text(r.error));
  } else if (id >= k_design_trait) {
    std::array<int*, 3> traits{&design_.firepower, &design_.armor, &design_.speed};
    const int slot = id - k_design_trait;
    const auto at = static_cast<std::size_t>(slot / 2);
    if (at >= traits.size()) return;
    const bool plus = slot % 2 == 1;
    if (plus && (*traits[at] >= k_design_trait_max ||
                 design_.points() >= design_points(world, player, design_.generation))) {
      return;
    }
    *traits[at] = std::max(1, *traits[at] + (plus ? 1 : -1));
  } else if (id >= k_design_generation) {
    design_.generation = id - k_design_generation;
    // A generation with fewer points takes them off the strongest trait.
    const int most = std::max(3, design_points(world, player, design_.generation));
    while (design_.points() > most) {
      int& top = design_.firepower >= std::max(design_.armor, design_.speed) ? design_.firepower
                 : design_.armor >= design_.speed                            ? design_.armor
                                                                             : design_.speed;
      --top;
    }
  } else {
    design_.unit = static_cast<UnitKind>(id - k_design_kind);
  }
}

void WarRoom::run_company_button(WorldState& world, int id) {
  const auto* co = world.forces().find_company(selected_);
  if (!co || co->owner != world.player_country()) return;
  const std::string name = co->name;
  const double per = money_per_musd(world, co->owner);
  auto spent = [&](const PurchaseResult& r) { return money_text(per > 0.0 ? r.cost_money / per : 0.0); };
  if (id == k_favor) {
    const bool on = !co->favored;
    (void)set_favored(world, selected_, on);
    status_ = on ? name + " now gets your best recruits and training." : name + " gets an even share again.";
  } else if (id == k_refill) {
    const auto r = refill_company(world, selected_);
    status_ = r.error == ForcesError::None ? "Recruits join " + name + " for " + spent(r) + "."
                                           : std::string(forces_error_text(r.error));
  } else if (id == k_refit_action) {
    if (refit_for_ != selected_) return;
    const auto* spec = find_equipment(refit_id_);
    const auto r = refit_company(world, selected_, refit_kind_, refit_id_, true);
    status_ = r.error == ForcesError::None && spec ? name + " trains with its new gear: " + spec->name + "."
                                                   : std::string(forces_error_text(r.error));
    refit_for_ = 0;
  } else {
    const int slot = id - k_gear_base;
    const auto kind = static_cast<UnitKind>(slot / k_gear_stride);
    const auto choices = gear_choices(world, *co, kind);
    const auto at = static_cast<std::size_t>(slot % k_gear_stride);
    if (at >= choices.size()) return;
    // Picking what it already has drops the pending choice.
    const auto error = refit_quote(world, selected_, kind, choices[at]->id, true).error;
    if (error != ForcesError::None && error != ForcesError::NotEnoughMoney) {
      refit_for_ = 0;
      return;
    }
    refit_for_ = selected_;
    refit_kind_ = kind;
    refit_id_ = choices[at]->id;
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
  case 'K': case 'k': run_command(world, Command::Company); return true;
  case 'N': case 'n': run_command(world, Command::Design); return true;
  case 'L': case 'l': run_command(world, Command::Ships); return true;
  case 27:
    if (armed_ || raise_open_ || resources_open_ || design_open_ || ships_open_ || selected_ != 0 ||
        selected_fleet_ != 0) {
      armed_.reset();
      company_open_ = false;
      design_open_ = false;
      ships_open_ = false;
      raise_open_ = false;
      resources_open_ = false;
      selected_ = 0;
      selected_fleet_ = 0;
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

void WarRoom::say_move(const WorldState& world, const Company& company, const std::string& region,
                       ForcesError error) {
  say(error == ForcesError::None ? moving_text(world, company, region) : move_error(world, company, error));
  const bool on_its_way = company.fleet != 0 || !company.path.empty();
  told_company_ = error == ForcesError::None && on_its_way ? company.id : 0;
  told_region_ = region;
  told_text_ = status_;
}

void WarRoom::drop_stale_move(const WorldState& world) {
  if (told_company_ == 0 || status_ != told_text_) return;
  const auto* c = world.forces().find_company(told_company_);
  if (c && (c->fleet != 0 || !c->path.empty()) && company_destination(*c) == told_region_) return;
  status_.clear();
  told_company_ = 0;
}

ClickResult WarRoom::on_right_click(WorldState& world, const std::string& region, int x, int y) {
  ClickResult res;
  if (selected_fleet_ != 0 && !region.empty()) {
    res.consumed = true;
    sail_selected(world, region);
    res.message = status_;
    return res;
  }
  auto* co = world.forces().find_company(selected_);
  if (!co || co->owner != world.player_country() || region.empty()) return res;
  res.consumed = true;
  if (sector_move(world, x, y, region)) {
    res.message = status_;
    return res;
  }
  const auto e = order_move(world, selected_, region);
  say_move(world, *co, region, e);
  res.message = status_;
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
        const auto r = purchase_company(world, world.player_country(), where, basket_, {},
                                        raise_gear(world));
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
    } else if (id > k_generation_tab && id <= k_generation_tab + k_generation_next) {
      raise_generation_ = id - k_generation_tab;
    } else if (id >= k_design_kind) {
      run_design_button(world, id);
    } else if (id == k_favor || id == k_refill || id == k_refit_action || id >= k_gear_base) {
      run_company_button(world, id);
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
    } else if (id >= k_fleet_home && id < k_build_ship + static_cast<int>(k_ship_class_count)) {
      run_fleet_button(world, id);
    } else if (id == k_send_relief) {
      send_relief(world);
    } else if (id == k_fight) {
      if (const auto* e = player_engagement(world, selected_)) {
        if (manual_available_) {
          manual_request_ = e->id;
        } else {
          status_ = "Tactical battles are not available yet: auto-resolving.";
          (void)auto_resolve_pending(world, e->id);
        }
      }
    } else if (id == k_auto) {
      if (const auto* e = player_engagement(world, selected_)) {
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
    if (selected_fleet_ != 0) {
      sail_selected(world, region);
      res.message = status_;
      return res;
    }
    auto* co = world.forces().find_company(selected_);
    if (!co) return res;
    if (cmd == Command::Move && sector_move(world, x, y, region)) {
      res.message = status_;
      return res;
    }
    const auto e = cmd == Command::Waypoint ? order_waypoint(world, selected_, region)
                                            : order_move(world, selected_, region);
    say_move(world, *co, region, e);
    res.message = status_;
    return res;
  }
  // Badges: front-most is last.
  for (auto it = marker_hits_.rbegin(); it != marker_hits_.rend(); ++it) {
    if (!it->rect.contains(static_cast<float>(x), static_cast<float>(y))) continue;
    res.consumed = true;
    if (it->id < 0) {
      // HQ badge: open the raise card.
      raise_open_ = false;
      toggle_card(Command::Raise);
      return res;
    }
    if ((it->id & k_fleet_marker) != 0) {
      const auto fleet = static_cast<std::uint32_t>(it->id & ~k_fleet_marker);
      const auto* f = world.forces().find_fleet(fleet);
      if (f && f->owner == world.player_country()) {
        select_fleet(fleet);
        status_ = f->name + " selected. Right-click a region with a coast to sail there.";
        res.message = status_;
      }
      return res;
    }
    select_company(static_cast<std::uint32_t>(it->id));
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
  // Badge under the pointer, from the last frame's layout; panels cover it.
  int hovered_marker = 0;
  if (hovered_id_ == 0) {
    for (const auto& h : marker_hits_) {
      if (in_rect(h.rect, pointer_x_, pointer_y_)) hovered_marker = h.id;
    }
    for (const auto& r : panel_rects_) {
      if (in_rect(r, pointer_x_, pointer_y_)) hovered_marker = 0;
    }
  }
  last_time_s_ = time_s;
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
  if (selected_fleet_ != 0) {
    const auto* fleet = f.find_fleet(selected_fleet_);
    if (!fleet || fleet->owner != player) selected_fleet_ = 0;
  }
  // The player's supply, traced again only when the day or the depots change.
  if (supply_day_ != f.day() || supply_depots_ != f.depots().size() || supply_.country != player) {
    supply_ = trace_supply(world, player);
    supply_day_ = f.day();
    supply_depots_ = f.depots().size();
  }
  const SupplyMap& player_supply = supply_;
  // Under the companies. The lanes belong to the globe, not a state's view.
  refresh_sea_lanes(sea_lanes_, world);
  const bool show_lanes = !proj.region_view && !proj.site;
  if (show_lanes) paint_sea_lanes(image, world, proj, sea_lanes_);
  paint_crisis_borders(image, world, proj);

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
    m.men = c.troops;
    m.hovered = hovered_marker == m.id;
    if (side == Side::Own) {
      m.status = company_status(world, c);
      // Wounded heal only away from the front (P2d).
      if (needs_rotation(c)) {
        m.needs_rest = true;
        m.status = std::to_string(c.wounded) + " wounded, needs rest away from the front";
      }
      // Fix log item 17: say when a company is short of supply.
      const double sup = map ? player_supply.at(*map, c.region) : 1.0;
      if (sup < ForcesParams::k_refit_supply) {
        m.low_supply = true;
        m.status = sup < ForcesParams::k_attrition_supply ? "Out of supply, losing men" : "Low on supply";
      }
    } else if (const auto* oc = world.find_country(c.owner)) {
      m.status = oc->name;
    }
    // Sector move target, and whether it is the contact (an attack).
    MapSite move_to;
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
          move_engagement = e.id;
        }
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

  add_fleets(scene, world, proj, selected_fleet_, hovered_marker, W, H);

  // HQ & supply depot at the player's capital.
  if (const auto* pc = world.find_country(player)) {
    Pt q;
    const auto* cap = find_region(world, pc->capital_region);
    if (cap && cap->country == player && project_region(pc->capital_region, q)) {
      tacmap::CompanyMarker hq;
      hq.id = -1;
      hq.ground = {q.x - 60.f, q.y + 30.f};
      hq.title = "Headquarters";
      hq.hovered = hovered_marker == hq.id;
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
      dm.title = "Supply depot";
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
                    contact ? "Attack" : "Move here", true};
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
      if (!path.empty()) {
        hint = enemy ? "Attack" : "Move here";
      } else {
        auto& known = move_hint_;
        if (known.company != sel->id || known.day != f.day() || known.from != from || known.to != hovered_region_) {
          known = {sel->id, f.day(), from, hovered_region_, sea_hint(world, *sel, hovered_region_)};
        }
        hint = known.text;
      }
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

  if (const auto* fleet = f.find_fleet(selected_fleet_);
      fleet && !hovered_region_.empty() && scene.detail >= 0.35f) {
    const auto* hr = find_region(world, hovered_region_);
    const bool open = hr && side_of(world, hr->country) != Side::Neutral && region_port(world, hovered_region_);
    scene.hint = {{static_cast<float>(pointer_x_), static_cast<float>(pointer_y_)},
                  open ? "Sail here" : "No port for you here", true};
  }

  // Contacts: pending player engagements and fresh battle reports.
  std::unordered_map<std::uint32_t, Pt> contact_at;
  const bool towns_named = scene.flags || proj.detail >= 0.6f;
  std::vector<Pt> stands;
  for (const auto& c : scene.companies) stands.push_back(c.ground);
  const auto towns = uprising_towns(world, proj, stands, towns_named);
  auto add_contact = [&](const std::string& region, std::uint32_t engagement, const std::string& place) {
    MapSite s;
    Pt q;
    if (!site_of(region, engagement_key(region, engagement), s)) return;
    // A civil war battle stands at its town.
    const auto town = std::find_if(towns.begin(), towns.end(), [&](const TownOnMap& t) {
      return !place.empty() && t.region == region && t.place == place;
    });
    // One that is over shows as the town's new colour instead.
    if (town != towns.end() && !town->marker.fighting) return;
    if (!proj.project(s.lat, s.lon, q.x, q.y)) return;
    tacmap::ContactMarker k;
    // Region view: the reticle sits up-left of the place name.
    k.at = town != towns.end() ? town->marker.at
           : scene.flags ? Pt{q.x - 78.f, q.y - 52.f} : Pt{q.x - 70.f, q.y - 6.f};
    contact_at[engagement] = k.at;
    engagement_sites_[engagement] = s;
    scene.contacts.push_back(std::move(k));
    tacmap::RegionHighlight h;
    h.rings = s.ring.empty() ? (proj.region_outline ? proj.region_outline(region)
                                                    : std::vector<std::vector<Pt>>{})
                             : project_ring(s);
    h.side = Side::Enemy;
    // Region view: the contested sector, or the whole state, is a front.
    h.front = scene.flags;
    if (!h.rings.empty()) scene.regions.push_back(std::move(h));
  };
  for (const auto& e : f.engagements()) {
    if (e.attacker_country != player && e.defender_country != player) continue;
    add_contact(e.region, e.id, e.place);
  }
  for (const auto& r : f.recent_reports()) {
    if (r.attacker_country != player && r.defender_country != player) continue;
    if (f.day() > r.day + 2) continue;
    add_contact(r.region, r.id, r.place);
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
      scene.labels.push_back({{q.x + 70.f, q.y + 26.f}, region_name(world, id), "", false});
    }
  }

  // Regions in revolt: red ground, and who holds each town.
  if (proj.region_outline) {
    for (const auto& u : f.uprisings()) {
      if (u.country != player) continue;
      tacmap::RegionHighlight h;
      h.rings = proj.region_outline(u.region);
      h.side = Side::Enemy;
      if (!h.rings.empty()) scene.regions.push_back(std::move(h));
    }
  }
  marker_hits_ = tacmap::paint_overlay(image, scene);
  if (!towns.empty() && (scene.flags || proj.detail >= 0.35f)) {
    std::vector<tacmap::TownMarker> marks;
    for (const auto& t : towns) marks.push_back(t.marker);
    std::vector<tacmap::RectF> avoid;
    for (const auto& h : marker_hits_) avoid.push_back(h.rect);
    for (const auto& p : stands) avoid.push_back({p.x - 34.f, p.y - 50.f, 68.f, 66.f});
    tacmap::paint_towns(image, marks, towns_named, avoid,
                        static_cast<float>(gsg::ui::scale_for_window(image.width(), image.height())));
  }
  if (show_lanes) {
    // Above the companies; the pointer counts unless a badge or panel has it.
    bool covered = hovered_id_ != 0 || hovered_marker != 0;
    for (const auto& r : last_panels) covered = covered || in_rect(r, pointer_x_, pointer_y_);
    paint_strait_notes(image, world, proj, sea_lanes_, covered ? -1000 : pointer_x_, pointer_y_);
  }
}

} // namespace gsg::warroom
