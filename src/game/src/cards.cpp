#include "gsg/game/cards.hpp"

#include "gsg/game/play_pages.hpp"
#include "gsg/sim/assessment.hpp"
#include "gsg/sim/diplomacy.hpp"
#include "gsg/sim/inertia.hpp"
#include "gsg/sim/laws.hpp"
#include "gsg/sim/macro.hpp"
#include "gsg/sim/report.hpp"
#include "gsg/text/utf8.hpp"
#include "gsg/ui/cause_list.hpp"
#include "gsg/ui/stat_label.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <numeric>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace gsg::game {

void refresh_inspector(gsg::ui::PlayHud& hud, const gsg::WorldState& world,
                       const gsg::ui::SimTimeController& sim_time,
                       const std::optional<PlaceSelection>& selection,
                       const gsg::data::WorldData& roster,
                       const StatIndex& debt_index,
                       const StatIndex& gdp_pc_index) {
  if (!selection) {
    set_insp_value(hud.ui, hud.insp_name_val, k_unavailable);
    set_insp_value(hud.ui, hud.insp_iso_val, k_unavailable);
    set_insp_value(hud.ui, hud.insp_region_val, k_unavailable);
    set_insp_value(hud.ui, hud.insp_coords_val, k_unavailable);
    clear_overview(hud);
    return;
  }

  char coords[64];
  std::snprintf(coords, sizeof(coords), "%+.2f, %+.2f",
                selection->hit.latitude_deg, selection->hit.longitude_deg);
  set_insp_value(hud.ui, hud.insp_coords_val, coords);

  if (!selection->place.found || selection->place.iso.empty()) {
    set_insp_value(hud.ui, hud.insp_name_val, k_unavailable);
    set_insp_value(hud.ui, hud.insp_iso_val, k_unavailable);
    set_insp_value(hud.ui, hud.insp_region_val, k_unavailable);
    clear_overview(hud);
    return;
  }

  set_insp_value(hud.ui, hud.insp_name_val, country_status_text(selection->place));
  set_insp_value(hud.ui, hud.insp_iso_val, selection->place.iso);
  if (selection->place.has_region && !selection->place.region_id.empty()) {
    set_insp_value(hud.ui, hud.insp_region_val, region_status_text(selection->place, world));
  } else {
    set_insp_value(hud.ui, hud.insp_region_val, k_unavailable);
  }

  const auto* facts = find_data_country(roster, selection->place.iso);
  const auto* country = find_sim_country(world, selection->place.iso);
  if (!country) {
    std::string name = country_status_text(selection->place);
    if (name.size() > 48) {
      name.resize(48);
    }
    (void)hud.ui.set_label_text(hud.overview_name, std::move(name));
    set_swatch(hud, selection->place.iso);
    const gsg::ui::WidgetId values[] = {
        hud.overview_pop_value,      hud.overview_gdp_value,
        hud.overview_per_value,      hud.overview_treasury_value,
        hud.overview_approval_value, hud.overview_stability_value,
        hud.overview_debt_value,     hud.overview_army_value,
        hud.overview_upkeep_value,   hud.overview_unrest_value,
        hud.overview_resources_value};
    for (const gsg::ui::WidgetId id : values) {
      set_overview_value(hud, id, k_unavailable);
    }
    set_overview_politics(hud, facts);
    return;
  }
  std::string name = country->name.empty() ? country->id : country->name;
  if (name.empty()) {
    name = k_unavailable;
  }
  if (name.size() > 48) {
    name.resize(48);
  }
  (void)hud.ui.set_label_text(hud.overview_name, std::move(name));
  set_swatch(hud, country->iso2.empty() ? selection->place.iso : country->iso2);
  if (!facts) {
    facts = find_data_country(roster, country->id);
  }
  set_overview_politics(hud, facts);

  const auto report = gsg::make_country_report(
      world, sim_time.clock().current_date(), country->id);
  if (!report) {
    clear_overview(hud);
    return;
  }
  set_overview_value(hud, hud.overview_pop_value,
                     format_people(report->population));
  set_overview_value(hud, hud.overview_gdp_value, format_fixed(report->gdp, 1));
  set_overview_value(hud, hud.overview_per_value,
                     gdp_per_person_text(gdp_pc_index, country->id));
  set_overview_value(hud, hud.overview_treasury_value,
                     format_fixed(report->treasury, 1));
  set_overview_value(hud, hud.overview_approval_value,
                     format_percent(report->approval));
  // Trust replaces the old "Stability" line, which showed programme
  // spending (D-016); the three engine lines follow the resources row (P3b).
  refresh_overview_engines(hud, world, *country);
  set_overview_value(hud, hud.overview_debt_value,
                     debt_value_text(report->debt, debt_index, country->id));
  set_overview_value(hud, hud.overview_army_value,
                     format_fixed(report->army_strength, 1) + " rdy " +
                         format_percent(report->readiness));
  // Period costs are per simulated day; the overview shows per year.
  set_overview_value(hud, hud.overview_upkeep_value,
                     format_fixed(report->army_upkeep * gsg::MacroParams::k_days_per_year, 1));
  // Mean unrest, plus the worst stage any region has reached (five stages:
  // grumbling, protests, strikes and riots, insurgency, civil war).
  std::string unrest_text = format_percent(report->unrest);
  if (report->worst_stage != gsg::UnrestStage::Calm) {
    unrest_text += " ";
    unrest_text += gsg::unrest_stage_name(report->worst_stage);
  }
  set_overview_value(hud, hud.overview_unrest_value, unrest_text);
  // Short form, so large stocks stay inside the card.
  const std::string resources = "F " + format_people(report->food) + "  E " +
                                format_people(report->energy) + "  M " +
                                format_people(report->materials);
  set_overview_value(hud, hud.overview_resources_value, resources);
}

void show_diplo_action(gsg::ui::PlayHud& hud, gsg::ui::WidgetId id, bool on) {
  gsg::ui::set_content_visible(hud, id, on);
}

// Header badge: the player's name in capitals, then its three-letter code.
void refresh_player_badge(gsg::ui::PlayHud& hud, const gsg::WorldState& world) {
  const auto* player = world.find_country(world.player_country());
  if (!player) {
    gsg::ui::set_player_badge(hud, "PLAYER  unavailable", 72, 80, 90);
    return;
  }
  std::string name = player->name.empty() ? player->id : player->name;
  for (char& c : name) {
    if (c >= 'a' && c <= 'z') {
      c = static_cast<char>(c - 'a' + 'A');
    }
  }
  std::string text = name + "  [" + player->id + "]";
  text.resize(gsg::text::prefix_bytes(text, 40));
  // Green marks the player's own country everywhere, as on the globe.
  gsg::ui::set_player_badge(hud, text, 120, 230, 150);
}

// Banner over the country card when it shows a country other than the
// player's, with a way back. The card's swatch is green for the player.
void refresh_viewing_banner(gsg::ui::PlayHud& hud, const gsg::WorldState& world,
                            const std::optional<PlaceSelection>& selection) {
  const auto* player = world.find_country(world.player_country());
  if (!player || !selection || !selection->place.found ||
      selection->place.iso.empty()) {
    gsg::ui::set_overview_banner(hud, false, "", "");
    return;
  }
  if (selection->place.iso == player->id) {
    gsg::ui::set_overview_banner(hud, false, "", "");
    (void)hud.ui.set_fill(hud.overview_swatch, 120, 230, 150, 255);
    return;
  }
  const auto* target = find_sim_country(world, selection->place.iso);
  const std::string target_name =
      (target && !target->name.empty()) ? target->name : selection->place.iso;
  const std::string player_name =
      player->name.empty() ? player->id : player->name;
  gsg::ui::set_overview_banner(hud, true,
                               "Viewing: " + target_name + " (not your country)",
                               "Back to " + player_name);
}

// Military and trade pages: the player's latest figures, per day for flows.
void refresh_info_cards(gsg::ui::PlayHud& hud, const gsg::WorldState& world) {
  const auto* c = world.find_country(world.player_country());
  auto set_value = [&](gsg::ui::WidgetId id, const std::string& text) {
    (void)hud.ui.set_label_text(id, text);
  };
  auto pair_text = [](double exported, double imported) {
    char buf[48];
    std::snprintf(buf, sizeof(buf), "%.1f / %.1f", exported, imported);
    return std::string(buf);
  };
  if (!c) {
    for (const auto& [label, value] : hud.military.rows) {
      (void)label;
      set_value(value, k_unavailable);
    }
    for (const auto& [label, value] : hud.trade.rows) {
      (void)label;
      set_value(value, k_unavailable);
    }
    return;
  }
  const auto& mil = hud.military.rows;
  set_value(mil[0].second, format_fixed(c->army_strength, 1) + " units");
  set_value(mil[1].second,
            format_percent(c->readiness));
  (void)hud.ui.set_label_style(
      mil[1].second, c->readiness < 0.5 ? gsg::ui::TextStyle::Warning
                                        : gsg::ui::TextStyle::Body);
  const auto& n = c->inertia;
  {
    std::string doctrine = n.seeded ? format_percent(n.doctrine) : std::string(k_unavailable);
    const std::string held = engine_milestone(*c, 2);
    if (n.seeded && !held.empty()) {
      doctrine += "  " + held;
    }
    set_value(mil[2].second, doctrine);
  }
  set_value(mil[3].second, format_percent(c->military_spending));
  set_value(mil[4].second,
            format_percent(gsg::veteran_experience_floor(*c)) + " experience");
  // Credible defence: what an AI weighs before it attacks (assessment.hpp):
  // the army, raised by doctrine gained since the start, plus half of each
  // ally's army.
  {
    double defence = std::max(0.0, c->army_strength) *
                     (1.0 + (n.seeded ? std::max(0.0, n.doctrine - n.anchor[2]) : 0.0));
    for (const auto& ally : world.countries()) {
      if (ally.id != c->id && world.allied(c->id, ally.id)) {
        defence += gsg::AssessmentParams::k_allied_projection * std::max(0.0, ally.army_strength);
      }
    }
    std::string text = format_fixed(defence, 1);
    if (gsg::ratchet_tier(*c, gsg::Ratchet::CredibleDeterrent) > 0) {
      text += "  deters 3:1";
    }
    set_value(mil[5].second, text);
  }
  set_value(mil[6].second, format_fixed(c->last_army_tied_down, 1) + " units");
  set_value(mil[7].second, n.seeded ? format_percent(n.war_exhaustion) : std::string(k_unavailable));
  (void)hud.ui.set_label_style(
      mil[7].second, n.seeded && n.war_exhaustion >= gsg::ForcesParams::k_peace_exhaustion
                         ? gsg::ui::TextStyle::Warning
                         : gsg::ui::TextStyle::Body);
  // Wounded heal only away from the front (P2d): a company with a quarter or
  // more of its men wounded should rotate out.
  {
    int rotate = 0;
    int companies = 0;
    for (const auto& co : world.forces().companies()) {
      if (co.owner != c->id) {
        continue;
      }
      ++companies;
      if (gsg::needs_rotation(co)) {
        ++rotate;
      }
    }
    set_value(mil[8].second, std::to_string(rotate) + " of " + std::to_string(companies) +
                                 " companies");
  }

  const auto& trade = hud.trade.rows;
  char balance[32];
  std::snprintf(balance, sizeof(balance), "%+.1f", c->last_trade_balance);
  set_value(trade[0].second, balance);
  // Colour the balance by its sign: a surplus reads good, a deficit bad.
  const double net = c->last_trade_balance;
  (void)hud.ui.set_label_style(
      trade[0].second, net > 0.0   ? gsg::ui::TextStyle::Good
                       : net < 0.0 ? gsg::ui::TextStyle::Bad
                                   : gsg::ui::TextStyle::Body);
  set_value(trade[1].second, pair_text(c->goods_exports, c->goods_imports));
  // Supply chains (stage 6a) and what makes them resilient (P2e).
  const double f = c->industry.supply_factor;
  set_value(trade[2].second, c->industry.active() ? format_percent(f) : std::string(k_unavailable));
  (void)hud.ui.set_label_style(trade[2].second, c->industry.active() && f < 0.995
                                                    ? gsg::ui::TextStyle::Bad
                                                    : gsg::ui::TextStyle::Body);
  set_value(trade[3].second, c->industry.trades()
                                 ? format_percent(c->industry_explain.missing)
                                 : std::string(k_unavailable));
  {
    std::string depth = n.seeded ? format_percent(n.industrial_depth) : std::string(k_unavailable);
    const std::string held = engine_milestone(*c, 0);
    if (n.seeded && !held.empty()) {
      depth += "  " + held;
    }
    set_value(trade[4].second, depth);
  }
  set_value(trade[5].second, format_percent(gsg::immediate_diversion(*c)));
}

} // namespace gsg::game
