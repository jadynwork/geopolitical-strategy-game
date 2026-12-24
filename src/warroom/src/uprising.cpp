// Civil war in the war room: rebel towns on the map, the uprising card, the
// news lines, and sending a company in (D-056).

#include "common.hpp"

#include "gsg/sim/civil_war.hpp"
#include "gsg/tacmap/uprising.hpp"
#include "gsg/ui/ui.hpp"

#include <cctype>
#include <limits>

namespace gsg::warroom {

namespace {

[[nodiscard]] std::string capitalized(std::string_view s) {
  std::string out(s);
  if (!out.empty()) out[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(out[0])));
  return out;
}

/// The player's company that can reach `region` in the fewest steps, one at
/// half strength or more if there is any, and whether one is already there or
/// on its way.
struct Relief {
  std::uint32_t company = 0;
  bool there = false;
  bool coming = false;
};
[[nodiscard]] Relief find_relief(const WorldState& world, const std::string& region) {
  Relief out;
  std::size_t best = std::numeric_limits<std::size_t>::max();
  bool best_fit = false;
  const auto& player = world.player_country();
  for (const auto& c : world.forces().companies()) {
    if (c.owner != player || c.troops <= 0) continue;
    if (c.region == region) {
      out.there = true;
      continue;
    }
    if (c.fleet != 0) {
      out.coming = out.coming || c.sea_target == region;
      continue;
    }
    if (!c.path.empty()) {
      out.coming = out.coming || c.path.back() == region;
      continue;
    }
    // One already fighting another uprising is busy until that is over.
    if (c.engagement != 0 || c.training_days > 0 ||
        find_uprising(world.forces(), c.region) != nullptr) {
      continue;
    }
    const auto path = find_path(world, player, c.region, region);
    const bool fit = c.strength01() >= 0.5;
    if (!path.empty() && (fit != best_fit ? fit : path.size() < best)) {
      best = path.size();
      best_fit = fit;
      out.company = c.id;
    }
  }
  if (out.company != 0 || out.there || out.coming) return out;
  // Nobody can march there: the first a ship can carry.
  for (const auto& c : world.forces().companies()) {
    if (c.owner != player || c.troops <= 0 || c.region.empty() || !c.path.empty() || c.engagement != 0 ||
        c.training_days > 0 || find_uprising(world.forces(), c.region) != nullptr) {
      continue;
    }
    const auto block = sea_move_block(world, c, region);
    if (block == ForcesError::None) out.company = c.id;
    if (block != ForcesError::ShipsTooSmall) break;
  }
  return out;
}

} // namespace

std::string place_in_region(std::string_view place, std::string_view region_name) {
  if (place.size() > region_name.size() + 1 && place.substr(0, region_name.size()) == region_name &&
      place[region_name.size()] == ' ') {
    return capitalized(place.substr(region_name.size() + 1));
  }
  return std::string(place);
}

std::vector<TownOnMap> uprising_towns(const WorldState& world, const MapProjector& proj,
                                      const std::vector<tacmap::Pt>& stands, bool names) {
  std::vector<TownOnMap> out;
  std::vector<tacmap::TownMarker> marks;
  const auto& f = world.forces();
  for (const auto& u : f.uprisings()) {
    if (u.country != world.player_country()) continue;
    const std::string where = region_name(world, u.region);
    for (const auto& p : u.places) {
      tacmap::TownMarker t;
      if (!proj.project(p.lat, p.lon, t.at.x, t.at.y)) continue;
      t.name = place_in_region(p.name, where);
      t.rebels = p.rebels;
      t.fighting = std::any_of(f.engagements().begin(), f.engagements().end(), [&](const Engagement& e) {
        return e.region == u.region && e.place == p.name;
      });
      out.push_back({u.region, p.name, {}});
      marks.push_back(std::move(t));
    }
  }
  tacmap::spread_towns(marks, names ? stands : std::vector<tacmap::Pt>{}, names ? 62.f : 16.f);
  for (std::size_t i = 0; i < out.size(); ++i) out[i].marker = std::move(marks[i]);
  return out;
}

const Uprising* WarRoom::shown_uprising(const WorldState& world) const {
  const auto mine = [&](const std::string& region) -> const Uprising* {
    const auto* u = region.empty() ? nullptr : find_uprising(world.forces(), region);
    return u != nullptr && u->country == world.player_country() ? u : nullptr;
  };
  if (const auto* u = mine(focus_region_)) return u;
  if (const auto* c = world.forces().find_company(selected_)) return mine(c->region);
  return nullptr;
}

void WarRoom::paint_uprising(draw::Image& image, const WorldState& world, const Uprising& u) {
  const auto* region = find_region(world, u.region);
  if (region == nullptr) return;
  const auto day = world.forces().day();
  tacmap::UprisingPanelView v;
  v.title = "Revolt in " + region->name;
  v.subtitle = capitalized(unrest_stage_name(unrest_stage(*region))) + ", day " +
               std::to_string(day >= u.day_started ? day - u.day_started + 1 : 1);
  for (const auto& p : u.places) v.towns.push_back({place_in_region(p.name, region->name), p.rebels});

  const int left = static_cast<int>(EconomyParams::k_secession_rebelling_days_required) -
                   static_cast<int>(region->rebelling_days);
  const bool all = u.rebel_places() == u.places.size();
  const int digging_in = static_cast<int>(EconomyParams::k_civil_war_rebelling_days) -
                         static_cast<int>(region->rebelling_days);
  if (all) {
    v.stake = left > 0 ? "They hold every town and break away in " + days_text(left)
                       : "They hold every town and are breaking away";
    v.stake_color = tacmap::k_tone_bad;
  } else if (digging_in > 0) {
    v.stake = "They dig in and get much stronger in " + days_text(digging_in);
  } else {
    v.stake = left > 0 ? "They can break away in " + days_text(left) + " if they take every town"
                       : "They break away the day they take every town";
  }
  int shown = 0;
  for (const auto& g : region_grievances(*region)) {
    if (shown++ == 3) break;
    v.causes.push_back({capitalized(grievance_words(g.cause)), static_cast<float>(g.share01), g.still_growing});
  }
  if (const auto main = main_grievance(*region)) {
    const std::string cause(grievance_words(main->cause));
    v.advice = main->still_growing
                   ? "Recruits keep coming because of " + cause + ". Fix that and support drains away."
                   : "It has stopped getting worse, so their support is draining away.";
  }
  const auto relief = find_relief(world, u.region);
  if (relief.there) {
    v.action_note.clear();
  } else if (relief.coming) {
    v.action = "A company is on its way";
  } else if (relief.company != 0) {
    const auto* c = world.forces().find_company(relief.company);
    v.action = "Send the nearest company";
    v.action_id = k_send_relief;
    if (c != nullptr) {
      v.action_note = c->strength01() < 0.5
                          ? c->name + ", down to " + std::to_string(c->troops) + " men"
                          : c->name + " from " + region_name(world, c->region);
    }
  } else {
    v.action = "No company is free to send";
  }
  v.hovered = hovered_id_ == k_send_relief;

  const float scale = static_cast<float>(ui::scale_for_window(image.width(), image.height()));
  const float sw = static_cast<float>(image.width()) / scale;
  const float cw = std::clamp(sw * 0.25f, 380.f, 460.f);
  const tacmap::RectF area{sw - cw - 16.f, 104.f, cw, tacmap::uprising_panel_height(v)};
  const auto to_window = [&](const tacmap::RectF& r) {
    return tacmap::RectF{r.x * scale, r.y * scale, r.w * scale, r.h * scale};
  };
  for (const auto& h : tacmap::paint_uprising_panel(image, area, v, scale)) {
    button_hits_.push_back({h.id, to_window(h.rect)});
  }
  panel_rects_.push_back(to_window(area));
}

void WarRoom::send_relief(WorldState& world) {
  const auto* u = shown_uprising(world);
  if (u == nullptr) return;
  const std::string region = u->region;
  const auto relief = find_relief(world, region);
  if (relief.company == 0) return;
  select_company(relief.company);
  focus_region_ = region;
  const auto e = order_move(world, relief.company, region);
  const auto* c = world.forces().find_company(relief.company);
  status_ = e == ForcesError::None ? moving_text(world, *c, region) : move_error(world, *c, e);
}

std::vector<tacmap::NewsRow> uprising_news(const WorldState& world, std::size_t most) {
  std::vector<tacmap::NewsRow> rows;
  const auto& f = world.forces();
  const auto& events = f.uprising_events();
  for (auto it = events.rbegin(); it != events.rend() && rows.size() < most; ++it) {
    if (it->country != world.player_country()) continue;
    if (f.day() > it->day + 30) break;
    const std::string where = region_name(world, it->region);
    tacmap::NewsRow row;
    row.color = tacmap::k_tone_bad;
    switch (it->kind) {
    case UprisingEventKind::Rose:
      row.text = where + " has revolted";
      if (it->cause < k_unrest_cause_count) {
        row.value = std::string(grievance_words(static_cast<UnrestCause>(it->cause)));
      }
      break;
    case UprisingEventKind::PlaceLost: row.text = "Rebels took " + it->place; break;
    case UprisingEventKind::PlaceTaken:
      row.color = tacmap::k_tone_good;
      row.text = "Retook " + it->place;
      break;
    case UprisingEventKind::PutDown:
      row.color = tacmap::k_tone_good;
      row.text = where + " revolt put down";
      break;
    case UprisingEventKind::Faded:
      row.color = tacmap::k_tone_good;
      row.text = where + " revolt has faded";
      break;
    case UprisingEventKind::Seceded: row.text = where + " broke away"; break;
    case UprisingEventKind::Overthrown: row.text = "Rebels overthrew the government"; break;
    }
    rows.push_back(std::move(row));
  }
  return rows;
}

} // namespace gsg::warroom
