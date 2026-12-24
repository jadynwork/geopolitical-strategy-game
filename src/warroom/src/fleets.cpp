// Ships in the war room: the card to build them, fleets on the map with their
// courses, orders for the selected fleet, and news from the sea (D-072).

#include "common.hpp"

#include "gsg/sim/naval.hpp"
#include "gsg/ui/ui.hpp"

#include <array>
#include <unordered_map>

namespace gsg::warroom {

namespace {

using draw::Rgba;
using tacmap::Glyph;
using tacmap::Miniature;
using tacmap::Pt;
using tacmap::RectF;
using tacmap::Side;

constexpr Rgba k_quiet{166, 184, 194, 255};
/// Days a battle at sea stays marked on the map.
constexpr std::uint64_t k_mark_days = 3;

[[nodiscard]] std::string price_text(double musd) {
  std::string s = money_text(musd);
  if (const auto at = s.find(".0"); at != std::string::npos) s.erase(at, 2);
  return s;
}

[[nodiscard]] std::string counted(int n, const char* one, const char* many) {
  return std::to_string(n) + " " + (n == 1 ? one : many);
}

/// "None of your ..." -> as the start of a line on the status plate.
[[nodiscard]] std::string sentence(ForcesError e) {
  std::string s(forces_error_text(e));
  if (!s.empty() && s[0] >= 'a' && s[0] <= 'z') s[0] = static_cast<char>(s[0] - 'a' + 'A');
  return s;
}

/// Room of the country's largest fleet.
[[nodiscard]] int largest_room(const WorldState& world, std::string_view country) {
  int room = 0;
  for (const auto& f : world.forces().fleets()) {
    if (f.owner == country && !f.building()) room = std::max(room, fleet_room(f));
  }
  return room;
}

/// Companies aboard a fleet, and the men in them.
struct Passengers {
  int companies = 0;
  int men = 0;
};
[[nodiscard]] Passengers passengers(const WorldState& world, std::uint32_t fleet) {
  Passengers out;
  for (const auto& c : world.forces().companies()) {
    if (c.fleet != fleet || !c.aboard()) continue;
    ++out.companies;
    out.men += c.troops;
  }
  return out;
}

/// What is left of its course, from where it is now.
[[nodiscard]] std::vector<std::pair<double, double>> course_ahead(const Fleet& f, SeaSpot at) {
  std::vector<std::pair<double, double>> out{{at.lat, at.lon}};
  double km = 0.0;
  for (std::size_t i = 1; i < f.course.size(); ++i) {
    km += distance_km(f.course[i - 1].lat, f.course[i - 1].lon, f.course[i].lat, f.course[i].lon);
    if (km > f.sailed_km) out.emplace_back(f.course[i].lat, f.course[i].lon);
  }
  return out;
}

} // namespace

std::string fleet_status(const WorldState& world, const Fleet& f) {
  const auto aboard = passengers(world, f.id);
  if (f.at_sea()) {
    const std::string where = region_name(world, f.to) + ", " + days_text(fleet_eta_days(f));
    if (!f.pickup.empty()) return "Fetching troops in " + where;
    if (aboard.companies > 0) return counted(aboard.companies, "company", "companies") + " to " + where;
    return "Sailing to " + where;
  }
  const std::string where = region_name(world, f.port);
  if (!f.pickup.empty()) return "Taking troops on in " + where;
  const auto* r = find_region(world, f.port);
  return (r && r->country == f.owner ? "In port in " : "Off the coast of ") + where;
}

std::string move_error(const WorldState& world, const Company& c, ForcesError e) {
  if (e == ForcesError::ShipsTooSmall) {
    return c.name + " needs room for " + std::to_string(company_load(c)) + ", your largest fleet has " +
           std::to_string(largest_room(world, c.owner)) + ". Build ships with L.";
  }
  if (e == ForcesError::NoShip) return "No way by land, and no ship to carry it. Build one with L.";
  return sentence(e);
}

std::string moving_text(const WorldState& world, const Company& c, const std::string& region) {
  if (c.fleet == 0) return c.name + " moving to " + region_name(world, region);
  return c.name + " goes by sea to " + region_name(world, region) + ", " + days_text(voyage_eta_days(world, c));
}

std::string sea_hint(const WorldState& world, const Company& c, const std::string& region) {
  const auto* r = find_region(world, region);
  switch (sea_move_block(world, c, region)) {
  case ForcesError::None: return r && side_of(world, r->country) == Side::Enemy ? "Attack by sea" : "Go by sea";
  case ForcesError::NoShip: return "No ship to go there";
  case ForcesError::ShipsBusy: return "All ships are busy";
  case ForcesError::ShipsTooSmall: return "Your ships are too small";
  default: return "No route";
  }
}

void add_fleets(tacmap::OverlayScene& scene, const WorldState& world, const MapProjector& proj,
                std::uint32_t selected, int hovered_marker, float w, float h) {
  const auto& forces = world.forces();
  std::unordered_map<std::string, int> at_port;
  for (const auto& f : forces.fleets()) {
    if (f.building()) continue;
    const Side side = side_of(world, f.owner);
    if (side == Side::Neutral) continue;
    SeaSpot at;
    if (!fleet_position(world, f, at)) continue;
    const bool chosen = f.id == selected;
    // Its course, the first stretch that is in sight.
    if (f.at_sea() && (side == Side::Own || scene.detail > 0.6f)) {
      std::vector<std::vector<Pt>> lines;
      add_visible(along_globe(course_ahead(f, at)), proj, w, h, lines);
      if (!lines.empty() && lines.front().size() >= 2) {
        tacmap::MovePath p;
        p.points = std::move(lines.front());
        p.side = side;
        p.selected = chosen;
        p.attack = true;  // no dots along the way
        scene.paths.push_back(std::move(p));
      }
    }
    Pt ground;
    if (!proj.project(at.lat, at.lon, ground.x, ground.y)) continue;
    if (ground.x < -100.f || ground.y < -100.f || ground.x > w + 100.f || ground.y > h + 100.f) continue;
    // Several fleets in one port lie side by side.
    if (!f.at_sea()) {
      const int k = at_port[f.port]++;
      ground.x += 26.f * static_cast<float>(k);
      ground.y += 12.f * static_cast<float>(k % 2);
    }
    const auto aboard = passengers(world, f.id);
    const double hull = fleet_hull(f);
    tacmap::CompanyMarker m;
    m.id = k_fleet_marker | static_cast<int>(f.id);
    m.ground = ground;
    m.title = f.name;
    m.glyph = fleet_room(f) > 0 ? Glyph::Transport : Glyph::Warship;
    m.miniature = Miniature::Ship;
    m.side = side;
    m.selected = chosen;
    m.hovered = hovered_marker == m.id;
    m.men = aboard.men;
    m.strength01 = hull > 0.0 ? static_cast<float>(1.0 - f.damage / hull) : 1.f;
    if (side == Side::Own) {
      m.status = fleet_status(world, f);
    } else if (const auto* c = world.find_country(f.owner)) {
      m.status = c->name + ", " + counted(ship_count(f), "ship", "ships");
    }
    scene.companies.push_back(std::move(m));
  }
  for (const auto& e : forces.naval_events()) {
    if (e.kind != NavalEvent::Kind::Battle || forces.day() > e.day + k_mark_days) continue;
    if (e.country != world.player_country() && e.other != world.player_country()) continue;
    tacmap::ContactMarker mark;
    if (proj.project(e.at.lat, e.at.lon, mark.at.x, mark.at.y)) scene.contacts.push_back(mark);
  }
}

std::vector<tacmap::NewsRow> naval_news(const WorldState& world, std::size_t most) {
  std::vector<tacmap::NewsRow> rows;
  const auto& forces = world.forces();
  const auto& player = world.player_country();
  const auto name = [&](const std::string& id) {
    const auto* c = world.find_country(id);
    return c ? c->name : id;
  };
  const auto& log = forces.naval_events();
  for (auto it = log.rbegin(); it != log.rend() && rows.size() < most; ++it) {
    if (forces.day() > it->day + 45) break;
    const bool mine = it->country == player;
    const std::string where = region_name(world, it->region);
    switch (it->kind) {
    case NavalEvent::Kind::Launched:
      if (mine) rows.push_back({tacmap::k_tone_good, "New ship in " + where, it->fleet});
      break;
    case NavalEvent::Kind::Landed: {
      if (mine) {
        rows.push_back({tacmap::k_tone_good, "Landed in " + where, counted(it->count, "company", "companies")});
        break;
      }
      const auto* r = find_region(world, it->region);
      if (r && r->country == player && world.at_war(player, it->country)) {
        rows.push_back({tacmap::k_tone_bad, name(it->country) + " lands in " + where, ""});
      }
      break;
    }
    case NavalEvent::Kind::Battle:
      if (!mine && it->other != player) break;
      rows.push_back({mine ? tacmap::k_tone_good : tacmap::k_tone_bad,
                      (mine ? "Won at sea off " : "Beaten at sea off ") + where,
                      counted(mine ? it->count : it->other_count, "ship lost", "ships lost")});
      break;
    case NavalEvent::Kind::Lost:
      if (mine) rows.push_back({tacmap::k_tone_bad, "Shipyard lost in " + where, counted(it->count, "ship", "ships")});
      break;
    }
  }
  return rows;
}

std::string WarRoom::yard_region(const WorldState& world) const {
  const auto& player = world.player_country();
  if (const auto* r = find_region(world, focus_region_);
      r && r->country == player && !r->rebelling && region_port(world, focus_region_)) {
    return focus_region_;
  }
  return home_port(world, player);
}

void WarRoom::sail_selected(WorldState& world, const std::string& region) {
  armed_.reset();
  const auto* f = world.forces().find_fleet(selected_fleet_);
  if (!f || f->owner != world.player_country()) return;
  const auto e = order_fleet(world, selected_fleet_, region);
  if (e != ForcesError::None) {
    say(sentence(e));
  } else if (f->at_sea()) {
    say(f->name + " sails to " + region_name(world, region) + ", " + days_text(fleet_eta_days(*f)));
  } else {
    say(f->name + " stays in " + region_name(world, region));
  }
}

void WarRoom::run_fleet_button(WorldState& world, int id) {
  if (id >= k_build_ship) {
    const auto where = yard_region(world);
    const auto ship = static_cast<ShipClass>(id - k_build_ship);
    const auto r = build_ship(world, world.player_country(), where, ship);
    const auto& spec = ship_spec(ship);
    say(r.error == ForcesError::None ? std::string(spec.name) + " laid down in " + region_name(world, where) +
                                           ", ready in " + days_text(spec.build_days) + "."
                                     : sentence(r.error));
    return;
  }
  const auto* f = world.forces().find_fleet(selected_fleet_);
  if (!f || f->owner != world.player_country()) return;
  const std::string name = f->name;
  if (id == k_fleet_home) {
    const auto e = order_fleet_home(world, selected_fleet_);
    say(e != ForcesError::None ? sentence(e) : name + (f->at_sea() ? " heads home." : " is home."));
  } else if (id == k_fleet_split) {
    std::uint32_t part = 0;
    const auto e = split_fleet(world, selected_fleet_, &part);
    const auto* made = world.forces().find_fleet(part);
    say(made ? "Some ships leave " + name + " and form " + made->name + "." : sentence(e));
  } else if (id == k_fleet_join) {
    say(join_fleets(world, selected_fleet_) == ForcesError::None ? "The other fleets here join " + name + "."
                                                                 : "No other idle fleet lies here to join it.");
  }
}

void WarRoom::paint_ships(draw::Image& image, const WorldState& world) {
  const auto& player = world.player_country();
  const auto* pc = world.find_country(player);
  if (!pc) return;
  const double per = money_per_musd(world, player);
  const double treasury = per > 0.0 ? std::max(0.0, pc->treasury) / per : 0.0;
  const std::string where = yard_region(world);

  std::array<int, k_ship_class_count> owned{};
  int in_service = 0;
  int building = 0;
  std::uint32_t next = 0;
  double upkeep = 0.0;
  for (const auto& f : world.forces().fleets()) {
    if (f.owner != player) continue;
    for (std::size_t k = 0; k < k_ship_class_count; ++k) owned[k] += f.building() ? 0 : f.ships[k];
    if (f.building()) {
      building += ship_count(f);
      next = next == 0 ? f.build_days : std::min(next, f.build_days);
    } else {
      in_service += ship_count(f);
      upkeep += fleet_upkeep_musd_year(f);
    }
  }

  tacmap::BuildPanelView v;
  v.title = "Build ships";
  v.subtitle = where.empty() ? "You hold no coast to build on" : "In " + region_name(world, where) + ", or click another coast";
  v.money = price_text(treasury);
  for (std::size_t k = 0; k < k_ship_class_count; ++k) {
    const auto ship = static_cast<ShipClass>(k);
    const auto& s = ship_spec(ship);
    tacmap::BuildRow r;
    r.glyph = carries(ship) ? Glyph::Transport : Glyph::Warship;
    r.name = std::string(s.name);
    r.dim = owned[k] == 0;
    r.note = carries(ship) ? "Room for " + std::to_string(s.room)
                           : "Strength " + std::to_string(static_cast<int>(std::lround(s.power)));
    if (owned[k] > 0) r.note += ", you have " + std::to_string(owned[k]);
    r.note_color = k_quiet;
    r.button = price_text(s.cost_musd);
    r.button_id = k_build_ship + static_cast<int>(k);
    const auto block = where.empty() ? ForcesError::NoPort : ship_block(world, player, where, ship);
    r.button_enabled = block == ForcesError::None;
    r.hint = r.button_enabled || block == ForcesError::NotEnoughMoney
                 ? days_text(s.build_days) + " to build, " + std::to_string(static_cast<int>(s.speed_km_day)) +
                       " km a day, " + price_text(s.upkeep_musd_year) + " a year"
                 : sentence(block);
    v.rows.push_back(std::move(r));
  }
  v.hint = "A unit takes 1 room, one with vehicles 2";
  v.tiles = {{std::to_string(in_service), in_service == 1 ? "ship" : "ships", tacmap::k_tone_plain},
             {std::to_string(building), building == 0 ? "being built" : "next in " + days_text(next), tacmap::k_tone_plain},
             {price_text(upkeep), "a year", tacmap::k_tone_plain}};
  // What the selected company needs, so the player can pick a size.
  if (const auto* co = world.forces().find_company(selected_); co && co->owner == player) {
    const int load = company_load(*co);
    v.action_note = co->name + " needs room for " + std::to_string(load);
    v.action_note_color = load > largest_room(world, player) ? tacmap::k_tone_warn : k_quiet;
  }
  v.hovered = hovered_id_;
  const float scale = static_cast<float>(ui::scale_for_window(image.width(), image.height()));
  const float sw = static_cast<float>(image.width()) / scale;
  const float sh = static_cast<float>(image.height()) / scale;
  v.pointer = {static_cast<float>(pointer_x_) / scale, static_cast<float>(pointer_y_) / scale};
  v.row_h = 46.f;
  const float cw = std::clamp(sw * 0.25f, 380.f, 460.f);
  RectF area{sw - cw - 16.f, 104.f, cw, tacmap::build_panel_height(v)};
  if (area.y + area.h > sh - 98.f) {
    v.row_h = 43.f;
    v.tiles.clear();
    area.h = tacmap::build_panel_height(v);
  }
  const auto to_window = [&](const RectF& r) { return RectF{r.x * scale, r.y * scale, r.w * scale, r.h * scale}; };
  for (const auto& h : tacmap::paint_build_panel(image, area, v, scale)) {
    button_hits_.push_back({h.id, to_window(h.rect)});
  }
  panel_rects_.push_back(to_window(area));
}

} // namespace gsg::warroom
