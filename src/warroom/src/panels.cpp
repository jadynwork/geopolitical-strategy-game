// War room panels: the battle card, raising companies, resource sites, the
// unit bar and the news list. The map itself is painted in warroom.cpp.

#include "common.hpp"

#include "gsg/sim/politics.hpp"
#include "gsg/ui/ui.hpp"

#include <array>
#include <vector>

namespace gsg::warroom {

namespace {

using tacmap::Glyph;
using tacmap::RectF;
using draw::Rgba;

/// Cards hang under the top bars at the right edge of the screen.
constexpr float k_card_top = 104.f;
constexpr float k_card_margin = 16.f;
/// Morale under this is worth a warning: a company rests at 70%.
constexpr double k_low_morale = 0.5;

/// The window in layout pixels. The cards grow with it by the same steps as
/// the play pages (gsg::ui::scale_for_window), so both read at one size.
struct Screen {
  float scale = 1.f;
  float w = 0.f;
  float h = 0.f;

  explicit Screen(const draw::Image& image)
      : scale(static_cast<float>(ui::scale_for_window(image.width(), image.height()))),
        w(static_cast<float>(image.width()) / scale), h(static_cast<float>(image.height()) / scale) {}

  /// A layout rectangle in window pixels, for the pointer.
  [[nodiscard]] RectF to_window(const RectF& r) const {
    return {r.x * scale, r.y * scale, r.w * scale, r.h * scale};
  }
  [[nodiscard]] RectF card_area() const {
    const float cw = std::clamp(w * 0.25f, 380.f, 460.f);
    return {w - cw - k_card_margin, k_card_top, cw, 0.f};
  }
};

[[nodiscard]] Glyph glyph_for(ResourceKind k) {
  switch (k) {
  case ResourceKind::Oil: return Glyph::Oil;
  case ResourceKind::Gas: return Glyph::Gas;
  case ResourceKind::Minerals: return Glyph::Minerals;
  case ResourceKind::Farmland: return Glyph::Farmland;
  case ResourceKind::Timber: return Glyph::Timber;
  case ResourceKind::Tourism: return Glyph::Tourism;
  case ResourceKind::Count: break;
  }
  return Glyph::Oil;
}

/// Short names for the build card, in UnitKind order.
constexpr std::array<const char*, k_unit_kind_count> k_unit_names{"Rifles", "Mechanized", "Tanks",
                                                                  "Recon",  "Artillery",  "Anti-tank"};

/// A price without needless decimals: "$6M", "$1.5B".
[[nodiscard]] std::string price_text(double musd) {
  std::string s = money_text(musd);
  if (const auto at = s.find(".0"); at != std::string::npos) s.erase(at, 2);
  return s;
}

/// "+$43M" / "-$62M".
[[nodiscard]] std::string signed_money(double musd) {
  if (std::fabs(musd) < 0.05) return "$0";
  return (musd < 0.0 ? "-" : "+") + price_text(std::fabs(musd));
}

/// "1st Infantry Company" -> "1st Infantry".
[[nodiscard]] std::string short_name(std::string name) {
  const std::string tail = " Company";
  if (name.size() > tail.size() && name.compare(name.size() - tail.size(), tail.size(), tail) == 0) {
    name.resize(name.size() - tail.size());
  }
  return name;
}

[[nodiscard]] std::string men_text(int men, int vehicles) {
  std::string s = std::to_string(men) + " men";
  if (vehicles > 0) s += ", " + std::to_string(vehicles) + " vehicles";
  return s;
}

[[nodiscard]] tacmap::Rank rank_of(double experience) {
  const auto tier = company_tier(experience);
  return {static_cast<int>(tier), std::string(company_tier_name(tier))};
}

/// The player's average company, to measure one against: attack at its
/// present strength. 0 without companies.
[[nodiscard]] double average_attack(const WorldState& world, std::string_view player) {
  double sum = 0.0;
  int companies = 0;
  for (const auto& c : world.forces().companies()) {
    if (c.owner != player) continue;
    sum += company_attack(world, c) * c.strength01();
    ++companies;
  }
  return companies > 0 ? sum / companies : 0.0;
}
[[nodiscard]] std::string times_text(double x) {
  char buf[24];
  std::snprintf(buf, sizeof(buf), "%.1fx", x);
  return buf;
}

/// A side's weight in the fight, the way the strategic resolver counts it
/// before luck: firepower or defence, scaled by quality and morale.
[[nodiscard]] double side_power(const ForceSide& s, bool attacking, Terrain terrain) {
  const double base = attacking ? (s.attack > 0.0 ? s.attack : s.troops / 30.0)
                                : (s.defense > 0.0 ? s.defense : s.troops / 25.0) * terrain_defense_factor(terrain);
  return base * (0.4 + 0.6 * s.quality01) * (0.5 + 0.5 * s.morale01);
}

/// A line of the news list for one of the player's political events.
[[nodiscard]] tacmap::NewsRow politics_row(const PoliticsEvent& e) {
  tacmap::NewsRow row;
  const std::string share = std::to_string(static_cast<int>(std::lround(e.vote_share * 100.0))) + "% of votes";
  switch (e.kind) {
  case PoliticsEventKind::ElectionAhead: row = {tacmap::k_tone_warn, "Election coming", "in 60 days"}; break;
  case PoliticsEventKind::SnapElection: row = {tacmap::k_tone_warn, "Early election called", ""}; break;
  case PoliticsEventKind::ElectionWon: row = {tacmap::k_tone_good, "You won the election", share}; break;
  case PoliticsEventKind::ElectionLost:
    row = {tacmap::k_tone_bad, "You lost the election", e.budget_undone ? "budget undone" : share};
    break;
  case PoliticsEventKind::CoupRisk: row = {tacmap::k_tone_bad, "The army may seize power", ""}; break;
  case PoliticsEventKind::Coup: row = {tacmap::k_tone_bad, "The army seized power", ""}; break;
  case PoliticsEventKind::Crackdown: row = {tacmap::k_tone_warn, "Crackdown ordered", ""}; break;
  }
  return row;
}

} // namespace

std::string company_status(const WorldState& world, const Company& c) {
  if (c.training_days > 0) return "Training, ready in " + days_text(c.training_days);
  if (c.engagement != 0) {
    for (const auto& e : world.forces().engagements()) {
      if (e.id == c.engagement && e.awaiting_player) return "In battle, waiting for your orders";
    }
    return "In battle";
  }
  if (c.fleet != 0) {
    const auto* f = world.forces().find_fleet(c.fleet);
    if (c.aboard() && f && !f->at_sea()) return "Aboard the " + f->name + " off " + region_name(world, f->port);
    return "By sea to " + region_name(world, company_destination(c)) + ", " +
           days_text(voyage_eta_days(world, c));
  }
  if (!c.path.empty()) {
    return (c.order == CompanyOrder::Retreat ? "Falling back to " : "Moving to ") +
           region_name(world, company_destination(c)) + ", " + days_text(company_eta_days(world, c));
  }
  if (c.has_site() && c.site_moving) return "Moving, " + days_text(company_eta_days(world, c));
  return (c.order == CompanyOrder::Defend ? "Defending " : "Holding ") + region_name(world, c.region);
}

void WarRoom::paint_panels(draw::Image& image, const WorldState& world) {
  if (!panels_ready_) return;
  panels_ready_ = false;
  if (const auto* e = player_engagement(world, selected_)) {
    paint_battle(image, world, *e);
  } else if (raise_open_) {
    paint_raise(image, world);
  } else if (const auto* co = company_open_ ? world.forces().find_company(selected_) : nullptr;
             co && co->owner == world.player_country()) {
    paint_company(image, world, *co);
  } else if (design_open_) {
    paint_design(image, world);
  } else if (ships_open_) {
    paint_ships(image, world);
  } else if (resources_open_) {
    paint_resources(image, world);
  } else if (const auto* u = shown_uprising(world)) {
    paint_uprising(image, world, *u);
  }
  paint_commands(image, world);
  paint_reports(image, world);
}

void WarRoom::paint_battle(draw::Image& image, const WorldState& world, const Engagement& e) {
  const auto in = engagement_input(world, e);
  const bool attacking = in.player_is_attacker;
  const auto& mine = attacking ? in.attacker : in.defender;
  const auto& theirs = attacking ? in.defender : in.attacker;
  const std::string where = region_name(world, e.region);
  const auto* foe = world.find_country(theirs.country);
  const std::string foe_name = foe ? foe->name : theirs.name;

  tacmap::BattlePanelView v;
  v.title = (attacking ? "Attack " : "Defend ") + where;
  v.subtitle = attacking ? "Held by " + foe_name : foe_name + " is attacking";
  // Civil war: a town of the player's own region (D-056).
  const auto* revolt = e.rebels ? find_uprising(world.forces(), e.region) : nullptr;
  if (e.rebels) {
    v.title = (attacking ? "Retake " : "Hold ") + (e.place.empty() ? where : e.place);
    v.subtitle = attacking ? "Held by " + foe_name : foe_name + " are attacking";
  }
  auto side = [](const ForceSide& s) {
    tacmap::BattleSide b;
    b.glyph = s.company != 0 ? gsg::warroom::glyph_for(company_role(s.units)) : Glyph::Militia;
    b.name = short_name(s.name);
    b.men = s.troops;
    b.vehicles = s.vehicles;
    if (s.company != 0) b.rank = rank_of(s.experience01);
    return b;
  };
  v.mine = side(mine);
  v.theirs = side(theirs);
  const double pm = side_power(mine, attacking, in.terrain);
  const double pt = side_power(theirs, !attacking, in.terrain);
  v.balance01 = pm + pt > 0.0 ? static_cast<float>(pm / (pm + pt)) : 0.5f;
  v.verdict = v.balance01 > 0.55f ? "You are stronger" : v.balance01 < 0.45f ? "They are stronger" : "Even fight";

  // Losses from the same resolver and seed the Auto-resolve button uses: the
  // tactical rules in the game, the strategic fallback without them.
  if (estimate_engagement_ != e.id || estimate_seed_ != e.seed) {
    estimate_ = world.forces().has_resolver() ? world.forces().resolver()(in) : auto_resolve_engagement(in);
    estimate_engagement_ = e.id;
    estimate_seed_ = e.seed;
  }
  const int hurt = attacking ? estimate_.attacker_killed + estimate_.attacker_wounded
                             : estimate_.defender_killed + estimate_.defender_wounded;
  v.fight_available = manual_available_;
  v.fight_note = manual_available_ ? "Lead your squad on the battlefield" : "Not available in this build";
  v.auto_note = "Expect about " + std::to_string(hurt) + " killed or wounded";
  v.stake = attacking ? "Win to take " + where + " and its resources" : "Win to keep " + where;
  if (e.rebels) {
    const std::size_t rebel_held = revolt ? revolt->rebel_places() : 0;
    if (!attacking) {
      v.stake = "Lose and the rebels take it";
    } else if (rebel_held > 1) {
      v.stake = "Rebels hold " + std::to_string(rebel_held) + " places in " + where;
    } else {
      v.stake = "Win and the revolt in " + where + " is over";
    }
  }
  v.hovered_button = hovered_id_ == k_fight  ? tacmap::k_button_fight
                     : hovered_id_ == k_auto ? tacmap::k_button_auto
                                             : 0;
  const Screen screen(image);
  RectF area = screen.card_area();
  area.h = tacmap::battle_panel_height(v);
  for (const auto& h : tacmap::paint_battle_panel(image, area, v, screen.scale)) {
    button_hits_.push_back({h.id == tacmap::k_button_fight ? k_fight : k_auto, screen.to_window(h.rect)});
  }
  engagement_rect_ = screen.to_window(area);
  panel_rects_.push_back(engagement_rect_);
}

void WarRoom::paint_commands(draw::Image& image, const WorldState& world) {
  const auto& player = world.player_country();
  const auto* co = world.forces().find_company(selected_);
  tacmap::UnitBarView v;
  auto add = [&](Command c, Glyph glyph, const char* label, const char* key, bool active) {
    v.buttons.push_back({k_cmd_base + static_cast<int>(c), glyph, label, key, active});
  };
  if (const auto* fleet = world.forces().find_fleet(selected_fleet_); fleet && fleet->owner == player) {
    tacmap::UnitSummary u;
    const int room = fleet_room(*fleet);
    const double hull = fleet_hull(*fleet);
    u.glyph = room > 0 ? Glyph::Transport : Glyph::Warship;
    u.name = fleet->name;
    u.status = fleet_status(world, *fleet);
    const int ships = ship_count(*fleet);
    u.strength = std::to_string(ships) + (ships == 1 ? " ship" : " ships");
    if (room > 0) u.strength += ", " + std::to_string(fleet_load(world, fleet->id)) + " of " + std::to_string(room) + " room used";
    u.strength01 = hull > 0.0 ? static_cast<float>(1.0 - fleet->damage / hull) : 1.f;
    if (u.strength01 < 0.5f) u.warning = "Badly damaged, repairs in port";
    v.unit = std::move(u);
    add(Command::Move, Glyph::Move, "Sail", "M", armed_ == Command::Move);
    const auto free = [&](const Fleet& f) {
      return !f.building() && !f.at_sea() && f.pickup.empty() && f.landing.empty() && fleet_load(world, f.id) == 0;
    };
    const auto* here = find_region(world, fleet->port);
    if (fleet->at_sea() || !here || here->country != player) {
      v.buttons.push_back({k_fleet_home, Glyph::Retreat, "Home", "T", false});
    }
    if (free(*fleet)) {
      const auto& all = world.forces().fleets();
      if (ships > 1) v.buttons.push_back({k_fleet_split, Glyph::Grid, "Split", "", false});
      if (std::any_of(all.begin(), all.end(), [&](const Fleet& f) {
            return f.id != fleet->id && f.owner == player && f.port == fleet->port && free(f);
          })) {
        v.buttons.push_back({k_fleet_join, Glyph::Reinforce, "Join", "", false});
      }
    }
  }
  // Orders appear only while one of the player's companies is selected, and
  // only the ones it can use now.
  if (co && co->owner == player) {
    tacmap::UnitSummary u;
    u.glyph = glyph_for(company_role(co->units));
    u.name = co->name;
    u.status = company_status(world, *co);
    u.strength = men_text(co->troops, co->vehicles);
    u.strength01 = static_cast<float>(co->strength01());
    u.rank = rank_of(co->experience);
    u.favored = co->favored;
    const auto& map = world.forces().map();
    const double supply = map && supply_.country == player ? supply_.at(*map, co->region) : 1.0;
    if (supply < ForcesParams::k_attrition_supply) {
      u.warning = "Out of supply, losing men";
    } else if (needs_rotation(*co)) {
      u.warning = std::to_string(co->wounded) + " wounded, rest away from front";
    } else if (world.forces().summary_of(player).unpaid01 > 0.0) {
      u.warning = "Pay cut, losing morale";
    } else if (supply < ForcesParams::k_refit_supply) {
      u.warning = "Low on supply";
    }
    v.unit = std::move(u);
    const bool free = co->engagement == 0 && co->training_days == 0;
    const auto* here = find_region(world, co->region);
    const bool abroad = here && here->country != player;
    if (free && co->aboard()) {
      add(Command::Move, Glyph::Move, "Land at", "M", armed_ == Command::Move);
      add(Command::Retreat, Glyph::Retreat, "Turn back", "T", false);
    } else if (free) {
      add(Command::Move, Glyph::Move, "Move", "M", armed_ == Command::Move);
      if (!co->path.empty() && co->fleet == 0) add(Command::Waypoint, Glyph::Waypoint, "Then to", "W", armed_ == Command::Waypoint);
      add(Command::Defend, Glyph::Defend, "Defend", "F", co->order == CompanyOrder::Defend && co->path.empty());
      if (abroad || !co->path.empty()) {
        add(Command::Retreat, Glyph::Retreat, abroad ? "Retreat" : "Stop", "T", co->order == CompanyOrder::Retreat);
      }
    }
    add(Command::Company, Glyph::Company, "Company", "K", company_open_);
    add(Command::Reinforce, Glyph::Reinforce, "Reinforce", "E", raise_open_ && reinforce_mode_);
  }
  add(Command::Raise, Glyph::Recruit, "Recruit", "C", raise_open_ && !reinforce_mode_);
  add(Command::Resources, Glyph::Oil, "Build", "G", resources_open_);
  add(Command::Ships, Glyph::Transport, "Ships", "L", ships_open_);
  add(Command::Design, Glyph::Design, "Design", "N", design_open_);
  v.hovered = hovered_id_;
  const Screen screen(image);
  for (const auto& h : tacmap::paint_unit_bar(image, v, screen.scale)) {
    button_hits_.push_back({h.id, screen.to_window(h.rect)});
  }
  const RectF bar = tacmap::unit_bar_rect(v, screen.w, screen.h);
  panel_rects_.push_back(screen.to_window(bar));

  // What the last order did, for a few seconds.
  constexpr float k_status_seconds = 6.f;
  drop_stale_move(world);
  if (status_ != shown_status_) {
    shown_status_ = status_;
    shown_since_s_ = last_time_s_;
  }
  const float age = last_time_s_ - shown_since_s_;
  if (!status_.empty() && (armed_ || (age >= 0.f && age < k_status_seconds))) {
    tacmap::paint_toast(image, screen.w * 0.5f, bar.y - 10.f, status_, screen.scale);
  }
}

void WarRoom::paint_raise(draw::Image& image, const WorldState& world) {
  const auto& player = world.player_country();
  const auto* pc = world.find_country(player);
  if (!pc) return;
  const double per = money_per_musd(world, player);
  const double treasury = per > 0.0 ? std::max(0.0, pc->treasury) / per : 0.0;
  const auto* co = world.forces().find_company(selected_);
  const bool reinforcing = reinforce_mode_ && co != nullptr;
  const std::string where = reinforcing ? co->region : buy_region(world);

  tacmap::BuildPanelView v;
  v.title = reinforcing ? "Reinforce " + short_name(co->name) : "Raise a company";
  v.subtitle = "In " + region_name(world, where);
  v.money = price_text(treasury);
  // A new company takes one price point throughout; a standing one keeps the
  // equipment it has.
  const GearChoice gear = reinforcing ? co->gear : raise_gear(world);
  if (!reinforcing) {
    constexpr std::array<const char*, 3> k_points{"Cheap", "Standard", "Modern"};
    for (int g = k_generation_basic; g <= k_generation_modern; ++g) {
      v.tabs.push_back({k_generation_tab + g, k_points[static_cast<std::size_t>(g - 1)], g == raise_generation_});
    }
    // Once the country has a design of its own ready.
    const auto& designs = world.forces().designs();
    if (std::any_of(designs.begin(), designs.end(),
                    [&](const auto& d) { return d.owner == player && design_ready(world, d.id); })) {
      v.tabs.push_back({k_generation_tab + k_generation_next, "Yours", raise_generation_ == k_generation_next});
    }
  }
  double top_attack = 0.0;
  double top_defense = 0.0;
  for (const auto& e : equipment_catalogue()) {
    top_attack = std::max(top_attack, e.attack);
    top_defense = std::max(top_defense, e.defense);
  }
  for (std::size_t k = 0; k < k_unit_kind_count; ++k) {
    const auto& e = chosen_equipment(gear, static_cast<UnitKind>(k));
    top_attack = std::max(top_attack, e.attack);
    top_defense = std::max(top_defense, e.defense);
  }
  int total = reinforcing ? co->unit_count() : 0;
  for (const auto n : basket_) total += n;
  int men = 0;
  int days = 0;
  double attack = 0.0;
  double upkeep = 0.0;
  for (std::size_t k = 0; k < k_unit_kind_count; ++k) {
    const auto& s = unit_spec(static_cast<UnitKind>(k));
    const auto& e = chosen_equipment(gear, static_cast<UnitKind>(k));
    const int id = static_cast<int>(k) * 2;
    UnitCounts one{};
    one[k] = 1;
    tacmap::BuildRow r;
    r.glyph = gsg::warroom::glyph_for(company_role(one));
    r.name = k_unit_names[k];
    r.dim = basket_[k] == 0;
    r.count = basket_[k];
    r.minus_id = k_basket_minus + id;
    r.plus_id = k_basket_plus + id;
    r.minus_enabled = basket_[k] > 0;
    r.plus_enabled = total < k_max_units_per_company;
    r.price = price_text(e.cost_musd);
    r.attack01 = static_cast<float>(e.attack / top_attack);
    r.defense01 = static_cast<float>(e.defense / top_defense);
    r.hint = e.name + ": " + men_text(s.troops, s.vehicles) + ", " + price_text(e.upkeep_musd_year) + " a year";
    v.rows.push_back(std::move(r));
    men += basket_[k] * s.troops;
    attack += basket_[k] * e.attack;
    upkeep += basket_[k] * e.upkeep_musd_year;
    if (basket_[k] > 0) days = std::max(days, e.build_days);
  }
  v.hint = std::to_string(total) + " of " + std::to_string(k_max_units_per_company) + " units";

  // Firepower next to the player's average company: a plain number means
  // little on its own.
  const double average = average_attack(world, player);
  char power[24];
  if (average > 0.0) {
    std::snprintf(power, sizeof(power), "%.1fx", attack / average);
  } else {
    std::snprintf(power, sizeof(power), "%.0f", attack);
  }
  v.tiles = {{std::to_string(men), "men", tacmap::k_tone_plain},
             {power, average > 0.0 ? "your average" : "attack", tacmap::k_tone_plain},
             {std::to_string(days), days == 1 ? "day to train" : "days to train", tacmap::k_tone_plain}};

  const auto quote = raise_quote(world, player, basket_, gear);
  const double cost = quote.cost_musd;
  v.action = (reinforcing ? "Reinforce for " : "Raise for ") + price_text(cost);
  v.action_id = k_raise_action;
  v.action_enabled = cost > 0.0 && cost <= treasury && !where.empty() && quote.error == ForcesError::None;
  // One line on what follows, coloured only when it is a problem.
  const auto sum = world.forces().summary_of(player);
  const double after = sum.upkeep_musd_year + upkeep;
  if (cost <= 0.0) {
    v.action = "Add units first";
    v.action_note = "Use + to choose what the company is made of";
  } else if (quote.error != ForcesError::None) {
    const int left = std::max(0, modern_capacity(world, player) - modern_built(world, player));
    v.action_note = left > 0 ? "Your industry can build only " + std::to_string(left) + " more modern sets"
                             : "Your industry can't build more modern sets";
    v.action_note_color = tacmap::k_tone_bad;
  } else if (cost > treasury) {
    v.action_note = "You are " + price_text(cost - treasury) + " short";
    v.action_note_color = tacmap::k_tone_bad;
  } else if (after > sum.resource_revenue_musd_year && after > 0.25 * (treasury - cost)) {
    v.action_note = "Your army would then cost " + price_text(after) + " a year";
    v.action_note_color = tacmap::k_tone_warn;
  } else {
    v.action_note = "Then " + price_text(upkeep) + " a year to keep";
  }
  v.hovered = hovered_id_;
  const Screen screen(image);
  v.pointer = {static_cast<float>(pointer_x_) / screen.scale, static_cast<float>(pointer_y_) / screen.scale};
  // Short windows: tighter rows keep the card clear of the unit bar.
  if (screen.h < 800.f) v.row_h = v.tabs.empty() ? 43.f : 37.f;
  RectF area = screen.card_area();
  area.h = tacmap::build_panel_height(v);
  for (const auto& h : tacmap::paint_build_panel(image, area, v, screen.scale)) {
    button_hits_.push_back({h.id, screen.to_window(h.rect)});
  }
  panel_rects_.push_back(screen.to_window(area));
}

void WarRoom::paint_company(draw::Image& image, const WorldState& world, const Company& co) {
  const auto& player = world.player_country();
  const auto* pc = world.find_country(player);
  if (!pc) return;
  const double per = money_per_musd(world, player);
  const double treasury = per > 0.0 ? std::max(0.0, pc->treasury) / per : 0.0;

  tacmap::CompanyPanelView v;
  v.glyph = glyph_for(company_role(co.units));
  v.title = short_name(co.name);
  if (co.battles == 0) {
    v.subtitle = "Not yet tested in battle";
  } else {
    v.subtitle = std::to_string(co.battles) + (co.battles == 1 ? " battle, " : " battles, ") + std::to_string(co.wins) +
                 " won";
    if (!co.honours.empty()) v.subtitle += ", last at " + region_name(world, co.honours.back());
  }
  v.money = price_text(treasury);

  // Rank: what it takes to rise.
  const auto tier = company_tier(co);
  const auto outlook = training_outlook(world, player);
  v.rank = rank_of(co.experience);
  v.progress01 = static_cast<float>(tier_progress(co.experience));
  const double per_day = outlook.per_day * training_share(world, co);
  if (tier == CompanyTier::Elite) {
    v.rank_note = "Your best. Losing it would hurt the whole country.";
  } else if (tier == CompanyTier::Veteran) {
    v.rank_note = "More battles make it Elite";
  } else if (tier == CompanyTier::Militia && per_day > 0.0) {
    v.rank_note = "Regular after " + days_text((tier_start(CompanyTier::Regular) - co.experience) / per_day) +
                  " of training";
  } else {
    v.rank_note = co.experience < outlook.ceiling ? "Still training. Only battles make Veterans."
                                                  : "Fully trained. Only battles make Veterans.";
  }
  v.morale = "Morale " + std::to_string(std::lround(co.morale * 100.0)) + "%";
  v.morale_color = co.morale < k_low_morale ? tacmap::k_tone_warn : tacmap::k_tone_plain;
  v.favored = co.favored;
  v.favor_id = k_favor;
  v.favor_label = co.favored ? "Favored" : "Favor";
  v.favor_hint = "Best recruits and most training. Your others get less.";

  const auto refill = refill_quote(world, co.id);
  v.refill_id = k_refill;
  v.refill_enabled = refill.error == ForcesError::None;
  if (refill.men > 0) {
    v.refill_label = "Refill, " + price_text(refill.cost_musd);
    v.refill_hint = std::to_string(refill.men) + " recruits. ";
    const auto after = company_tier(refill.experience);
    v.refill_hint += after < tier ? "It drops to " + std::string(company_tier_name(after)) + "."
                                  : "They water its experience down a little.";
  } else {
    v.refill_label = refill.error == ForcesError::FullStrength ? "Full strength" : "Refill";
    v.refill_hint = refill.error == ForcesError::FullStrength
                        ? (co.wounded > 0 ? "Its wounded come back when it rests at home" : "Nobody is missing")
                        : std::string(forces_error_text(refill.error));
  }

  // Equipment: one line per unit type it has.
  const int capacity = modern_capacity(world, player);
  const int built = modern_built(world, player);
  const bool picked = refit_for_ == co.id;
  std::string blocked;  // why nothing can be changed now
  for (std::size_t k = 0; k < k_unit_kind_count; ++k) {
    if (co.units[k] == 0) continue;
    const auto kind = static_cast<UnitKind>(k);
    const auto choices = gear_choices(world, co, kind);
    tacmap::GearRow row;
    UnitCounts one{};
    one[k] = 1;
    row.glyph = glyph_for(company_role(one));
    row.name = k_unit_names[k];
    row.count = std::to_string(co.units[k]) + (co.units[k] == 1 ? " platoon" : " platoons");
    double top = 0.0;
    for (const auto* e : choices) top = std::max({top, e->attack, e->defense});
    const auto& now = company_equipment(co, kind);
    for (std::size_t i = 0; i < choices.size(); ++i) {
      const auto& e = *choices[i];
      tacmap::GearChip chip;
      chip.id = k_gear_base + static_cast<int>(k) * k_gear_stride + static_cast<int>(i);
      chip.name = e.name;
      chip.attack01 = static_cast<float>(e.attack / top);
      chip.defense01 = static_cast<float>(e.defense / top);
      chip.in_use = e.id == now.id;
      chip.chosen = picked && refit_kind_ == kind && refit_id_ == e.id;
      if (chip.in_use) {
        chip.status = "In use";
        chip.status_color = tacmap::k_tone_good;
        chip.hint = "Costs " + price_text(e.upkeep_musd_year * co.units[k]) + " a year to keep";
        row.chips.push_back(std::move(chip));
        continue;
      }
      auto q = refit_quote(world, co.id, kind, e.id);
      if (q.error == ForcesError::NoEquipment) q = refit_quote(world, co.id, kind, e.id, true);
      // What it does for the company, then the time it costs.
      Company with = co;
      with.gear[k] = e.id;
      const double change = company_attack(world, with) / std::max(1e-9, company_attack(world, co)) - 1.0;
      const int percent = static_cast<int>(std::lround(std::fabs(change) * 100.0));
      const std::string gain = std::to_string(percent) + (change < 0.0 ? "% less firepower, " : "% more firepower, ");
      const std::string days = gain + days_text(q.days) + " to learn";
      switch (q.error) {
      case ForcesError::None:
        if (const auto* donor = q.donor ? world.forces().find_company(q.donor) : nullptr) {
          chip.status = "Take over";
          chip.status_color = tacmap::k_tone_warn;
          chip.hint = "From " + short_name(donor->name) + ", which gets your old ones";
        } else if (q.from_stock == q.sets) {
          chip.status = "In store";
          chip.status_color = tacmap::k_tone_good;
          chip.hint = days;
        } else {
          chip.status = price_text(q.cost_musd);
          chip.hint = days;
        }
        break;
      case ForcesError::NotEnoughMoney:
        chip.status = price_text(q.cost_musd);
        chip.status_color = tacmap::k_tone_bad;
        chip.hint = "You are " + price_text(q.cost_musd - treasury) + " short";
        break;
      case ForcesError::NoEquipment:
        chip.enabled = false;
        chip.status = can_make(world, player, e) ? "At the limit" : "Can't build";
        chip.status_color = Rgba{150, 164, 172, 255};
        chip.hint = can_make(world, player, e)
                        ? "Your industry keeps " + std::to_string(capacity) + " modern sets, " + std::to_string(built) +
                              " in service"
                        : "Your industry can't make these yet";
        break;
      default:
        chip.enabled = false;
        chip.status = "";
        chip.hint = blocked = std::string(forces_error_text(q.error));
        break;
      }
      row.chips.push_back(std::move(chip));
    }
    v.rows.push_back(std::move(row));
  }
  v.hint = blocked.empty() ? "Pick equipment to change it" : blocked;

  Company with = co;
  const auto* pick = picked ? find_equipment(refit_id_) : nullptr;
  RefitQuote quote;
  if (pick) {
    quote = refit_quote(world, co.id, refit_kind_, refit_id_);
    if (quote.error == ForcesError::NoEquipment) quote = refit_quote(world, co.id, refit_kind_, refit_id_, true);
    with.gear[static_cast<std::size_t>(refit_kind_)] = refit_id_;
  }
  const double average = average_attack(world, player);
  const double now = company_attack(world, co);
  const double then = company_attack(world, with);
  v.tiles = {{times_text(average > 0.0 ? then / average : 1.0), "your average",
              then > now   ? tacmap::k_tone_good
              : then < now ? tacmap::k_tone_warn
                           : tacmap::k_tone_plain},
             {price_text(company_upkeep_musd_year(with)), "a year", tacmap::k_tone_plain}};
  if (capacity > 0 || built > 0) {
    v.tiles.push_back({std::to_string(built) + " of " + std::to_string(capacity), "modern sets",
                       built > capacity ? tacmap::k_tone_warn : tacmap::k_tone_plain});
  }
  if (pick) {
    v.action = quote.cost_musd > 0.0 ? "Equip for " + price_text(quote.cost_musd) : "Equip";
    v.action_id = k_refit_action;
    v.action_enabled = quote.error == ForcesError::None;
    if (quote.error == ForcesError::NotEnoughMoney) {
      v.action_note = "You are " + price_text(quote.cost_musd - treasury) + " short";
      v.action_note_color = tacmap::k_tone_bad;
    } else if (quote.error != ForcesError::None) {
      v.action_note = std::string(forces_error_text(quote.error));
      v.action_note_color = tacmap::k_tone_bad;
    } else if (const auto* donor = quote.donor ? world.forces().find_company(quote.donor) : nullptr) {
      v.action_note = short_name(donor->name) + " hands them over and gets your old ones";
      v.action_note_color = tacmap::k_tone_warn;
    } else {
      v.action_note = "Out of action for " + days_text(quote.days);
    }
  }
  v.hovered = hovered_id_;
  const Screen screen(image);
  const float cw = std::clamp(screen.w * 0.29f, 440.f, 540.f);
  RectF area{screen.w - cw - k_card_margin, k_card_top, cw, 0.f};
  // The card stays clear of the unit bar.
  const float room = screen.h - k_card_top - 100.f;
  const auto fits = [&] { return tacmap::company_panel_height(v) <= room; };
  v.compact = !fits();
  if (!fits()) v.headless = v.rows.size() > 3;
  // A pending choice's button and the choices matter more than the totals.
  if (!fits()) v.tiles.clear();
  // Still too long: only the newest choices, and what is in use.
  for (auto& row : v.rows) {
    while (!fits() && row.chips.size() > 3) {
      const auto old = std::find_if(row.chips.begin(), row.chips.end(),
                                    [](const tacmap::GearChip& c) { return !c.in_use && !c.chosen; });
      if (old == row.chips.end()) break;
      row.chips.erase(old);
    }
  }
  area.h = tacmap::company_panel_height(v);
  for (const auto& h : tacmap::paint_company_panel(image, area, v, screen.scale)) {
    button_hits_.push_back({h.id, screen.to_window(h.rect)});
  }
  panel_rects_.push_back(screen.to_window(area));
}

void WarRoom::paint_design(draw::Image& image, const WorldState& world) {
  const auto& player = world.player_country();
  const auto* pc = world.find_country(player);
  if (!pc) return;
  const double per = money_per_musd(world, player);
  const double treasury = per > 0.0 ? std::max(0.0, pc->treasury) / per : 0.0;

  tacmap::DesignPanelView v;
  v.title = "Design a vehicle";
  const int best = best_generation(world, player);
  if (best < k_generation_next) {
    const double share = design_tech(world, player) / generation_tech(best + 1);
    v.subtitle = std::string(generation_name(best + 1)) + " needs more research, " +
                 std::to_string(static_cast<int>(std::floor(std::clamp(share, 0.0, 0.99) * 100.0))) + "% there";
  } else {
    v.subtitle = "Your research is the best there is";
  }
  v.money = price_text(treasury);
  struct Kind {
    UnitKind unit;
    const char* tab;
    const char* noun;
    tacmap::Miniature shape;
  };
  constexpr std::array<Kind, 4> k_kinds{{{UnitKind::Tank, "Tank", "tank", tacmap::Miniature::Tank},
                                        {UnitKind::Mechanized, "Carrier", "carrier", tacmap::Miniature::Apc},
                                        {UnitKind::Artillery, "Artillery", "artillery", tacmap::Miniature::Gun},
                                        {UnitKind::Recon, "Scout", "scout", tacmap::Miniature::Technical}}};
  const Kind* kind = &k_kinds.front();
  for (const auto& k : k_kinds) {
    v.kinds.push_back({k_design_kind + static_cast<int>(k.unit), k.tab, k.unit == design_.unit});
    if (k.unit == design_.unit) kind = &k;
  }
  v.vehicle = kind->shape;

  // A finished design picked from the list, or the one on the drawing board.
  const auto list = designs_of(world, player, design_.unit);
  const auto shown = std::find_if(list.begin(), list.end(), [&](const auto* d) { return d->id == design_id_; });
  const bool viewing = shown != list.end();
  int serial = 1;
  for (const auto& d : world.forces().designs()) {
    const auto* s = d.owner == player ? find_equipment(d.id) : nullptr;
    if (s && s->unit == design_.unit) ++serial;
  }
  const EquipmentSpec spec = viewing ? *find_equipment(design_id_) : design_spec(player, design_, serial);
  const DesignChoice choice = viewing ? design_choice_of(design_id_).value_or(design_) : design_;
  for (int g = k_generation_basic; g <= k_generation_next; ++g) {
    v.generations.push_back({k_design_generation + g, std::string(generation_name(g)), g == choice.generation, g <= best});
  }
  v.name = spec.name;
  v.summary = std::string(generation_name(choice.generation)) + " " + kind->noun;
  const int points = design_points(world, player, choice.generation);
  const int left = points - choice.points();
  if (!viewing) v.points_left = std::to_string(std::max(0, left)) + (left == 1 ? " point left" : " points left");

  struct Trait {
    Glyph glyph;
    const char* name;
    int points;
    double step;
  };
  const std::array<Trait, 3> traits{{{Glyph::Swords, "Firepower", choice.firepower, DesignParams::k_power_step},
                                     {Glyph::Defend, "Armor", choice.armor, DesignParams::k_power_step},
                                     {Glyph::Speed, "Speed", choice.speed, DesignParams::k_speed_step}}};
  for (std::size_t i = 0; i < traits.size(); ++i) {
    const auto& t = traits[i];
    tacmap::TraitRow row;
    row.glyph = t.glyph;
    row.name = t.name;
    row.points = t.points;
    row.max_points = k_design_trait_max;
    row.ordinary = k_design_ordinary;
    const int percent = static_cast<int>(std::lround(100.0 * t.step * (t.points - k_design_ordinary)));
    row.effect = percent == 0 ? "" : (percent > 0 ? "+" : "") + std::to_string(percent) + "%";
    row.effect_color = percent > 0 ? tacmap::k_tone_good : tacmap::k_tone_warn;
    row.minus_id = k_design_trait + static_cast<int>(i) * 2;
    row.plus_id = row.minus_id + 1;
    row.minus_enabled = !viewing && t.points > 1;
    row.plus_enabled = !viewing && t.points < k_design_trait_max && left > 0;
    v.traits.push_back(std::move(row));
  }
  for (std::size_t i = 0; i < list.size() && i < static_cast<std::size_t>(k_designs_per_unit); ++i) {
    const auto& d = *list[i];
    const auto* s = find_equipment(d.id);
    v.designs.push_back({k_design_chip + static_cast<int>(i), s->name,
                         d.progress01 < 1.0 ? "Ready in " + days_text(design_days_left(world, d))
                                            : std::string(generation_name(s->generation)),
                         d.id == design_id_});
  }

  const auto& standard = standard_equipment(design_.unit);
  v.tiles = {{price_text(equipment_set_cost_musd(spec)), "a platoon", tacmap::k_tone_plain},
             {times_text(spec.attack / standard.attack), "standard attack",
              spec.attack >= standard.attack ? tacmap::k_tone_good : tacmap::k_tone_warn},
             {times_text(spec.defense / standard.defense), "standard armor",
              spec.defense >= standard.defense ? tacmap::k_tone_good : tacmap::k_tone_warn}};

  const auto quote = design_quote(world, player, design_);
  v.action_id = k_design_action;
  const auto* busy = current_design(world, player);
  if (viewing) {
    const bool done = (*shown)->progress01 >= 1.0;
    v.action = done ? "Retire " + spec.name : "Cancel " + spec.name;
    v.action_note = done ? "Makes room for another. Those in service stay." : "The money spent is lost";
    if (!done) v.action_note_color = tacmap::k_tone_warn;
  } else if (busy) {
    const auto* s = find_equipment(busy->id);
    v.action = s->name + ", ready in " + days_text(design_days_left(world, *busy));
    v.progress01 = static_cast<float>(busy->progress01);
    v.action_enabled = false;
    v.action_note = "Your engineers work on one design at a time";
  } else {
    v.action = "Develop for " + price_text(quote.cost_musd);
    v.action_enabled = quote.error == ForcesError::None;
    switch (quote.error) {
    case ForcesError::None:
      v.action_note = "Ready in " + days_text(quote.days) + ". More research makes it faster.";
      break;
    case ForcesError::NotEnoughMoney:
      v.action_note = "You are " + price_text(quote.cost_musd - treasury) + " short";
      v.action_note_color = tacmap::k_tone_bad;
      break;
    case ForcesError::TooManyDesigns:
      v.action_note = "Pick one of the three above to retire it first";
      v.action_note_color = tacmap::k_tone_warn;
      break;
    default:
      v.action_note = std::string(forces_error_text(quote.error));
      v.action_note_color = tacmap::k_tone_bad;
      break;
    }
  }
  v.hovered = hovered_id_;
  const Screen screen(image);
  RectF area = screen.card_area();
  area.w = std::max(area.w, 420.f);
  area.x = screen.w - area.w - k_card_margin;
  area.h = tacmap::design_panel_height(v);
  if (area.y + area.h > screen.h - 98.f) v.tiles.clear();
  area.h = tacmap::design_panel_height(v);
  for (const auto& h : tacmap::paint_design_panel(image, area, v, screen.scale)) {
    button_hits_.push_back({h.id, screen.to_window(h.rect)});
  }
  panel_rects_.push_back(screen.to_window(area));
}

void WarRoom::paint_resources(draw::Image& image, const WorldState& world) {
  const auto& player = world.player_country();
  const auto* pc = world.find_country(player);
  const auto& map = world.forces().map();
  if (!pc || !map) return;
  const double per = money_per_musd(world, player);
  const double treasury = per > 0.0 ? std::max(0.0, pc->treasury) / per : 0.0;
  const std::string where = buy_region(world);
  const auto* g = map->find(where);
  const auto* reg = find_region(world, where);

  tacmap::BuildPanelView v;
  v.title = region_name(world, where);
  v.subtitle = "Build here, or click another region";
  v.money = price_text(treasury);
  SiteLevels levels{};
  if (const auto it = world.forces().sites().find(where); it != world.forces().sites().end()) levels = it->second;
  const double scale = site_scale_for(world, player, g);
  const double infra = reg ? reg->infrastructure : 0.5;
  for (std::size_t k = 0; g && k < k_resource_kind_count; ++k) {
    if (g->deposits[k] <= 0.0) continue;
    const auto kind = static_cast<ResourceKind>(k);
    tacmap::BuildRow r;
    r.glyph = glyph_for(kind);
    r.name = std::string(resource_name(kind));
    r.level = levels[k];
    r.max_level = k_max_site_level;
    const double now = site_revenue_musd_year(kind, g->deposits[k], levels[k], infra) * scale;
    if (levels[k] < k_max_site_level) {
      const double cost = site_cost_musd(kind, levels[k]) * scale;
      const double gain = site_revenue_musd_year(kind, g->deposits[k], levels[k] + 1, infra) * scale - now;
      r.button = "Build " + price_text(cost);
      r.button_id = k_site_base + static_cast<int>(k);
      r.button_enabled = cost <= treasury;
      if (gain > 0.0) {
        r.note = signed_money(gain) + " a year";
        char hint[96];
        std::snprintf(hint, sizeof(hint), "Pays for itself in %.0f years. Earns %s a year now.",
                      std::max(1.0, cost / gain), price_text(now).c_str());
        r.hint = hint;
      } else {
        r.note = "No gain here";
        r.note_color = tacmap::k_tone_warn;
      }
    } else {
      r.note = "Full, " + signed_money(now) + " a year";
    }
    v.rows.push_back(std::move(r));
  }
  v.hint = v.rows.empty() ? "No resources in this region" : "Whoever holds the region gets the income";
  {
    // Fix log item 17: a supply depot extends how far armies are supplied
    // past held ground, and keeps a cut-off pocket supplied.
    tacmap::BuildRow r;
    r.glyph = Glyph::Headquarters;
    r.name = "Supply depot";
    const std::string reach = std::to_string(static_cast<int>(ForcesParams::k_depot_reach_km)) + " km";
    r.hint = "Supplies armies " + reach + " past your lines, " + price_text(ForcesParams::k_depot_upkeep_musd_year) +
             " a year";
    r.note_color = Rgba{166, 184, 194, 255};
    if (world.forces().has_depot(where)) {
      r.note = "Built";
      r.note_color = tacmap::k_tone_good;
    } else {
      const int held = depots_held(world, player);
      r.note = std::to_string(held) + " of " + std::to_string(ForcesParams::k_max_depots) + " used";
      r.button = "Build " + price_text(ForcesParams::k_depot_cost_musd);
      r.button_id = k_build_depot;
      r.button_enabled = ForcesParams::k_depot_cost_musd <= treasury && held < ForcesParams::k_max_depots;
    }
    v.rows.push_back(std::move(r));
  }
  const auto sum = world.forces().summary_of(player);
  const double net = sum.resource_revenue_musd_year - sum.upkeep_musd_year;
  v.tiles = {{signed_money(sum.resource_revenue_musd_year), "sites a year",
              sum.resource_revenue_musd_year > 0.0 ? tacmap::k_tone_good : tacmap::k_tone_plain},
             {signed_money(-sum.upkeep_musd_year), "army a year", tacmap::k_tone_plain},
             {signed_money(net), "net a year", net >= 0.0 ? tacmap::k_tone_good : tacmap::k_tone_bad}};
  v.hovered = hovered_id_;
  const Screen screen(image);
  v.pointer = {static_cast<float>(pointer_x_) / screen.scale, static_cast<float>(pointer_y_) / screen.scale};
  // Short windows: tighter rows keep the card clear of the unit bar.
  if (screen.h < 800.f) v.row_h = 43.f;
  RectF area = screen.card_area();
  area.h = tacmap::build_panel_height(v);
  for (const auto& h : tacmap::paint_build_panel(image, area, v, screen.scale)) {
    button_hits_.push_back({h.id, screen.to_window(h.rect)});
  }
  panel_rects_.push_back(screen.to_window(area));
}

void WarRoom::paint_reports(draw::Image& image, const WorldState& world) {
  const auto& player = world.player_country();
  std::vector<tacmap::NewsRow> rows;
  const auto name = [&](const std::string& id) {
    const auto* c = world.find_country(id);
    return c ? c->name : id;
  };
  // Wars declared by AI countries in the last 90 days (fix log item 8), with
  // their reason, newest first.
  const auto& decl = world.forces().war_declarations();
  for (auto it = decl.rbegin(); it != decl.rend() && rows.size() < 2; ++it) {
    if (world.forces().day() > it->day + 90) continue;
    tacmap::NewsRow row;
    row.color = tacmap::k_tone_warn;
    row.text = name(it->aggressor) + " attacks " + name(it->target);
    switch (it->reason) {
    case WarReason::DefendAlly: row.value = "for an ally"; break;
    case WarReason::ReclaimBreakaway: row.value = "breakaway"; break;
    case WarReason::BorderHostility: row.value = "border"; break;
    case WarReason::Opportunism: row.value = "turmoil"; break;
    }
    rows.push_back(std::move(row));
  }
  // A threat against the player, and how the last one that involved it ended.
  for (const auto& c : world.forces().crises()) {
    if (c.target != player || rows.size() >= 3) continue;
    tacmap::NewsRow row;
    row.color = tacmap::k_tone_bad;
    row.text = name(c.aggressor) + " threatens you";
    const auto today = world.forces().day();
    row.value = std::to_string(c.day_ends > today ? c.day_ends - today : 0) + " days";
    rows.push_back(std::move(row));
  }
  // Straits an enemy keeps the player's trade out of.
  const auto& sea = sea_lanes_.control;
  for (std::size_t s = 0; sea.map && s < sea.holder.size() && rows.size() < 3; ++s) {
    if ((sea_lanes_.closed & (1u << s)) == 0) continue;
    tacmap::NewsRow row;
    row.color = tacmap::k_tone_bad;
    row.text = sea.map->straits[s].name + " closed to you";
    row.value = world.countries()[sea.holder[s]].name;
    rows.push_back(std::move(row));
  }
  const auto& ended = world.forces().crisis_outcomes();
  for (auto it = ended.rbegin(); it != ended.rend(); ++it) {
    if (world.forces().day() > it->day + 60) break;
    if ((it->target != player && it->guarantor != player) || it->how == CrisisEnd::War ||
        it->how == CrisisEnd::TargetStruck) {
      continue;
    }
    tacmap::NewsRow row;
    row.color = tacmap::k_tone_good;
    row.text = name(it->aggressor) + " backed down";
    switch (it->how) {
    case CrisisEnd::Deterred: row.value = "deterred"; break;
    case CrisisEnd::Talks: row.value = "talks"; break;
    case CrisisEnd::Deal: row.value = "paid off"; break;
    case CrisisEnd::BluffCalled: row.value = "bluffing"; break;
    case CrisisEnd::CauseGone: row.value = "settled"; break;
    case CrisisEnd::Passed:
    case CrisisEnd::War:
    case CrisisEnd::TargetStruck: break;
    }
    rows.push_back(std::move(row));
    break;
  }
  // Peaces signed in the last 60 days, and whether land changed hands.
  const auto& peaces = world.forces().peaces();
  int shown_peaces = 0;
  for (auto it = peaces.rbegin(); it != peaces.rend() && shown_peaces < 2; ++it) {
    if (world.forces().day() > it->day + 60) continue;
    ++shown_peaces;
    const int moved = it->a_gained + it->b_gained;
    tacmap::NewsRow row;
    row.color = tacmap::k_tone_good;
    row.text = "Peace: " + name(it->a) + " and " + name(it->b);
    row.value = moved == 0 ? "old borders"
                           : std::to_string(moved) + (moved == 1 ? " region ceded" : " regions ceded");
    rows.push_back(std::move(row));
  }
  // The player's own elections, coups and crackdowns, newest first.
  const auto& politics = world.politics_events();
  int shown_politics = 0;
  for (auto it = politics.rbegin(); it != politics.rend() && shown_politics < 2; ++it) {
    if (it->country != player || world.forces().day() > it->day + 60) continue;
    ++shown_politics;
    rows.push_back(politics_row(*it));
  }
  // The player's civil wars.
  for (auto& row : uprising_news(world, rows.size() > 3 ? 2 : 3)) rows.push_back(std::move(row));
  for (auto& row : naval_news(world, 3)) rows.push_back(std::move(row));
  // Companies wiped out for good, and those that rose a tier (D-055).
  int shown_lost = 0;
  const auto& fallen = world.forces().fallen();
  for (auto it = fallen.rbegin(); it != fallen.rend() && shown_lost < 2; ++it) {
    if (it->owner != player || world.forces().day() > it->day + 90) continue;
    ++shown_lost;
    rows.push_back({tacmap::k_tone_bad, short_name(it->name) + " is gone",
                    std::string(company_tier_name(company_tier(it->experience))) + ", " + std::to_string(it->battles) +
                        (it->battles == 1 ? " battle" : " battles")});
  }
  for (auto it = world.forces().recent_reports().rbegin(); it != world.forces().recent_reports().rend(); ++it) {
    const bool mine = (it->attacker_promoted && it->attacker_country == player) ||
                      (it->defender_promoted && it->defender_country == player);
    if (!mine || world.forces().day() > it->day + 60) continue;
    const auto& name = it->attacker_promoted && it->attacker_country == player ? it->attacker_name : it->defender_name;
    const auto& all = world.forces().companies();
    const auto co = std::find_if(all.begin(), all.end(),
                                 [&](const Company& c) { return c.owner == player && c.name == name; });
    if (co == all.end()) continue;
    rows.push_back({tacmap::rank_color(static_cast<int>(company_tier(*co))), short_name(name),
                    "now " + std::string(company_tier_name(company_tier(*co)))});
    break;
  }
  int battles = 0;
  const auto& reports = world.forces().recent_reports();
  for (auto it = reports.rbegin(); it != reports.rend() && battles < 3; ++it) {
    const bool attacked = it->attacker_country == player;
    if (!attacked && it->defender_country != player) continue;
    const auto winner = it->outcome.winner;
    const bool won = winner == (attacked ? EngagementWinner::Attacker : EngagementWinner::Defender);
    const bool drawn = winner == EngagementWinner::Inconclusive;
    // A town changing hands already has its own line.
    if (!it->place.empty() && (attacked ? won : !won && !drawn)) continue;
    ++battles;
    const std::string where = it->place.empty() ? region_name(world, it->region) : it->place;
    tacmap::NewsRow row;
    row.color = won ? tacmap::k_tone_good : drawn ? tacmap::k_tone_warn : tacmap::k_tone_bad;
    if (!it->place.empty() && won) {
      row.text = "Held " + where;
    } else if (it->region_captured && attacked) {
      row.text = "Took " + where;
    } else if (it->region_captured) {
      row.text = "Lost " + where;
    } else {
      row.text = (won ? "Won in " : drawn ? "Stalemate in " : "Beaten in ") + where;
    }
    row.value = std::to_string(attacked ? it->outcome.attacker_killed + it->outcome.attacker_wounded
                                        : it->outcome.defender_killed + it->outcome.defender_wounded) +
                " casualties";
    rows.push_back(std::move(row));
  }
  if (rows.empty()) return;
  const Screen screen(image);
  const float w = screen.card_area().w * 0.82f;
  const float h = tacmap::news_height(rows.size());
  const RectF area{screen.w - w - k_card_margin, screen.h - h - 108.f, w, h};
  const RectF on_window = screen.to_window(area);
  for (const auto& r : panel_rects_) {
    if (on_window.overlaps(r)) return;
  }
  tacmap::paint_news(image, area, rows, screen.scale);
  panel_rects_.push_back(on_window);
}

} // namespace gsg::warroom
