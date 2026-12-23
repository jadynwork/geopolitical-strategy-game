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
  case PoliticsEventKind::ElectionLost: row = {tacmap::k_tone_bad, "You lost the election", share}; break;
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
  // Orders appear only while one of the player's companies is selected, and
  // only the ones it can use now.
  if (co && co->owner == player) {
    tacmap::UnitSummary u;
    u.glyph = glyph_for(company_role(co->units));
    u.name = co->name;
    u.status = company_status(world, *co);
    u.strength = men_text(co->troops, co->vehicles);
    u.strength01 = static_cast<float>(co->strength01());
    const auto& map = world.forces().map();
    const double supply = map && supply_.country == player ? supply_.at(*map, co->region) : 1.0;
    if (supply < ForcesParams::k_attrition_supply) {
      u.warning = "Out of supply, losing men";
    } else if (needs_rotation(*co)) {
      u.warning = std::to_string(co->wounded) + " wounded, rest away from front";
    } else if (supply < ForcesParams::k_refit_supply) {
      u.warning = "Low on supply";
    }
    v.unit = std::move(u);
    const bool free = co->engagement == 0 && co->training_days == 0;
    const auto* here = find_region(world, co->region);
    const bool abroad = here && here->country != player;
    if (free) {
      add(Command::Move, Glyph::Move, "Move", "M", armed_ == Command::Move);
      if (!co->path.empty()) add(Command::Waypoint, Glyph::Waypoint, "Then to", "W", armed_ == Command::Waypoint);
      add(Command::Defend, Glyph::Defend, "Defend", "F", co->order == CompanyOrder::Defend && co->path.empty());
      if (abroad || !co->path.empty()) {
        add(Command::Retreat, Glyph::Retreat, abroad ? "Retreat" : "Stop", "T", co->order == CompanyOrder::Retreat);
      }
    }
    add(Command::Reinforce, Glyph::Reinforce, "Reinforce", "E", raise_open_ && reinforce_mode_);
  }
  add(Command::Raise, Glyph::Recruit, "Recruit", "C", raise_open_ && !reinforce_mode_);
  add(Command::Resources, Glyph::Oil, "Build", "G", resources_open_);
  v.hovered = hovered_id_;
  const Screen screen(image);
  for (const auto& h : tacmap::paint_unit_bar(image, v, screen.scale)) {
    button_hits_.push_back({h.id, screen.to_window(h.rect)});
  }
  const RectF bar = tacmap::unit_bar_rect(v, screen.w, screen.h);
  panel_rects_.push_back(screen.to_window(bar));

  // What the last order did, for a few seconds.
  constexpr float k_status_seconds = 6.f;
  if (status_ != shown_status_) {
    shown_status_ = status_;
    shown_since_s_ = last_time_s_;
  }
  const float age = last_time_s_ - shown_since_s_;
  if (armed_ || (age >= 0.f && age < k_status_seconds)) {
    tacmap::paint_toast(image, screen.w * 0.5f, bar.y - 10.f, status_, screen.scale);
  }
}

void WarRoom::paint_raise(draw::Image& image, const WorldState& world) {
  const auto& player = world.player_country();
  const auto* pc = world.find_country(player);
  if (!pc) return;
  const double per = money_per_musd(world, player);
  const double treasury = per > 0.0 ? pc->treasury / per : 0.0;
  const auto* co = world.forces().find_company(selected_);
  const bool reinforcing = reinforce_mode_ && co != nullptr;
  const std::string where = reinforcing ? co->region : buy_region(world);

  tacmap::BuildPanelView v;
  v.title = reinforcing ? "Reinforce " + short_name(co->name) : "Raise a company";
  v.subtitle = "In " + region_name(world, where);
  v.money = price_text(treasury);
  double top_attack = 0.0;
  double top_defense = 0.0;
  for (std::size_t k = 0; k < k_unit_kind_count; ++k) {
    top_attack = std::max(top_attack, unit_spec(static_cast<UnitKind>(k)).attack);
    top_defense = std::max(top_defense, unit_spec(static_cast<UnitKind>(k)).defense);
  }
  int total = reinforcing ? co->unit_count() : 0;
  for (const auto n : basket_) total += n;
  int men = 0;
  int days = 0;
  double attack = 0.0;
  double upkeep = 0.0;
  for (std::size_t k = 0; k < k_unit_kind_count; ++k) {
    const auto& s = unit_spec(static_cast<UnitKind>(k));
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
    r.price = price_text(s.cost_musd);
    r.attack01 = static_cast<float>(s.attack / top_attack);
    r.defense01 = static_cast<float>(s.defense / top_defense);
    r.hint = "Each: " + men_text(s.troops, s.vehicles) + ", " + price_text(s.upkeep_musd_year) + " a year to keep";
    v.rows.push_back(std::move(r));
    men += basket_[k] * s.troops;
    attack += basket_[k] * s.attack;
    upkeep += basket_[k] * s.upkeep_musd_year;
    if (basket_[k] > 0) days = std::max(days, static_cast<int>(s.build_days));
  }
  v.hint = std::to_string(total) + " of " + std::to_string(k_max_units_per_company) + " units";

  // Firepower next to the player's average company: a plain number means
  // little on its own.
  double average = 0.0;
  int companies = 0;
  for (const auto& c : world.forces().companies()) {
    if (c.owner != player) continue;
    double a = 0.0;
    for (std::size_t k = 0; k < k_unit_kind_count; ++k) a += c.units[k] * unit_spec(static_cast<UnitKind>(k)).attack;
    average += a * c.strength01();
    ++companies;
  }
  if (companies > 0) average /= companies;
  char power[24];
  if (average > 0.0) {
    std::snprintf(power, sizeof(power), "%.1fx", attack / average);
  } else {
    std::snprintf(power, sizeof(power), "%.0f", attack);
  }
  v.tiles = {{std::to_string(men), "men", tacmap::k_tone_plain},
             {power, average > 0.0 ? "your average" : "attack", tacmap::k_tone_plain},
             {std::to_string(days), days == 1 ? "day to train" : "days to train", tacmap::k_tone_plain}};

  const double cost = units_cost_musd(basket_);
  v.action = (reinforcing ? "Reinforce for " : "Raise for ") + price_text(cost);
  v.action_id = k_raise_action;
  v.action_enabled = cost > 0.0 && cost <= treasury && !where.empty();
  // One line on what follows, coloured only when it is a problem.
  const auto sum = world.forces().summary_of(player);
  const double after = sum.upkeep_musd_year + upkeep;
  if (cost <= 0.0) {
    v.action = "Add units first";
    v.action_note = "Use + to choose what the company is made of";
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
  if (screen.h < 800.f) v.row_h = 43.f;
  RectF area = screen.card_area();
  area.h = tacmap::build_panel_height(v);
  for (const auto& h : tacmap::paint_build_panel(image, area, v, screen.scale)) {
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
  const double treasury = per > 0.0 ? pc->treasury / per : 0.0;
  const std::string where = buy_region(world);
  const auto* g = map->find(where);
  const auto* reg = find_region(world, where);

  tacmap::BuildPanelView v;
  v.title = region_name(world, where);
  v.subtitle = "Build here, or click another region";
  v.money = price_text(treasury);
  SiteLevels levels{};
  if (const auto it = world.forces().sites().find(where); it != world.forces().sites().end()) levels = it->second;
  const double scale = g ? std::clamp(g->area_km2 / 20000.0, 0.25, 4.0) : 1.0;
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
