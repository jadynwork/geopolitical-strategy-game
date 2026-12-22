#include "gsg/game/diplomacy.hpp"

#include "gsg/game/play_pages.hpp"
#include "gsg/sim/assessment.hpp"
#include "gsg/sim/diplomacy.hpp"
#include "gsg/sim/forces.hpp"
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

// The reason behind the target's stance toward the player (P3d). The
// assessment walks the region map, so it is cached per pair and sim day.
[[nodiscard]] gsg::StanceReason stance_reason_cached(const gsg::WorldState& world,
                                                     const std::string& from,
                                                     const std::string& toward) {
  struct Cache {
    std::string from;
    std::string toward;
    std::uint64_t day = ~std::uint64_t{0};
    gsg::StanceReason reason = gsg::StanceReason::None;
  };
  static Cache cache;
  const std::uint64_t day = world.forces().day();
  if (cache.from != from || cache.toward != toward || cache.day != day) {
    cache = {from, toward, day, gsg::assess_pair(world, from, toward).reason};
  }
  return cache.reason;
}

namespace {

using gsg::ui::TextStyle;
using Lines = std::vector<std::pair<std::string, TextStyle>>;

[[nodiscard]] std::string name_of(const gsg::WorldState& world, const std::string& id) {
  const auto* c = world.find_country(id);
  return c ? display_or_id(c->name, c->id) : id;
}

[[nodiscard]] std::string days_left(const gsg::WorldState& world, const gsg::Crisis& crisis) {
  const auto today = world.forces().day();
  const auto left = crisis.day_ends > today ? crisis.day_ends - today : 0;
  return std::to_string(left) + (left == 1 ? " day left" : " days left");
}

/// "France, Germany and 3 more".
[[nodiscard]] std::string name_list(const std::vector<std::string>& names) {
  constexpr std::size_t k_named = 3;
  std::string out;
  for (std::size_t i = 0; i < names.size() && i < k_named; ++i) {
    out += (i == 0 ? "" : ", ") + names[i];
  }
  if (names.size() > k_named) {
    out += " and " + std::to_string(names.size() - k_named) + " more";
  }
  return out;
}

void show_actions(gsg::ui::PlayHud& hud, bool foreign, bool wartime, bool sanctioned,
                  bool allied) {
  // Offer peace only while at war, declare war only while at peace. Sanctions
  // and alliance follow the same rule.
  const auto show = [&](gsg::ui::WidgetId id, bool on) {
    gsg::ui::set_content_visible(hud, id, on);
  };
  show(hud.war_btn, foreign && !wartime);
  show(hud.peace_btn, foreign && wartime);
  show(hud.alliance_btn, foreign && !wartime && !sanctioned && !allied);
  show(hud.sanction_btn, foreign && !sanctioned);
  show(hud.lift_btn, foreign && sanctioned);
  show(hud.aid_btn, foreign);
}

/// With no other country picked: who the player fights, stands with and should
/// watch.
void show_overview(gsg::ui::PlayHud& hud, const gsg::WorldState& world) {
  const auto& me = world.player_country();
  std::vector<std::string> wars;
  std::vector<std::string> allies;
  std::vector<std::string> sanctions;
  for (const auto& c : world.countries()) {
    if (c.id == me) {
      continue;
    }
    if (world.at_war(me, c.id)) wars.push_back(display_or_id(c.name, c.id));
    if (world.allied(me, c.id)) allies.push_back(display_or_id(c.name, c.id));
    if (world.sanctioning(me, c.id)) sanctions.push_back(display_or_id(c.name, c.id));
  }
  Lines lines;
  if (wars.empty()) {
    lines.emplace_back("You are at peace", TextStyle::Good);
  } else {
    lines.emplace_back("At war with " + name_list(wars), TextStyle::Bad);
  }
  for (const auto& crisis : world.forces().crises()) {
    if (crisis.target == me || crisis.aggressor == me) {
      lines.emplace_back(gsg::crisis_text(world, crisis) + ", " + days_left(world, crisis),
                         TextStyle::Warning);
      break;
    }
  }
  lines.emplace_back(allies.empty() ? "No allies yet" : "Allied with " + name_list(allies),
                     TextStyle::Body);
  if (!sanctions.empty()) {
    lines.emplace_back("Sanctions on " + name_list(sanctions), TextStyle::Body);
  }
  gsg::ui::set_diplo_lines(hud, lines);
  (void)hud.ui.set_label_text(hud.diplo_status,
                              "Click a country on the map to deal with it");
}

/// How the target sees the player, any crisis, and the war between them (P3d).
void show_target(gsg::ui::PlayHud& hud, const gsg::WorldState& world,
                 const gsg::CountryState& target) {
  const auto& me = world.player_country();
  const bool wartime = world.at_war(me, target.id);

  const double stance = world.stance_toward(target.id, me);
  gsg::ui::MeterView view;
  view.level = wartime ? -1.0 : stance;
  view.tone = wartime || stance <= -0.05 ? TextStyle::Bad
              : stance >= 0.05           ? TextStyle::Good
                                         : TextStyle::Body;
  view.value = wartime            ? "At war"
               : stance >= 0.3    ? "Friendly"
               : stance >= 0.05   ? "Warming"
               : stance <= -0.3   ? "Hostile"
               : stance <= -0.05  ? "Wary"
                                  : "Neutral";
  const auto reason = stance_reason_cached(world, target.id, me);
  if (!wartime && reason != gsg::StanceReason::None && view.tone != TextStyle::Body) {
    view.note = "because of " + std::string(gsg::stance_reason_name(reason));
  }
  gsg::ui::set_meter(hud, hud.diplo_stance, view);

  Lines lines;
  // A crisis between the target and the player first, else any of the target's.
  const gsg::Crisis* crisis = nullptr;
  for (const auto& c : world.forces().crises()) {
    const bool with_me = (c.aggressor == target.id && c.target == me) ||
                         (c.aggressor == me && c.target == target.id);
    if (with_me || ((c.aggressor == target.id || c.target == target.id) && !crisis)) {
      crisis = &c;
      if (with_me) break;
    }
  }
  if (crisis) {
    lines.emplace_back(gsg::crisis_text(world, *crisis) + ", " + days_left(world, *crisis),
                       TextStyle::Warning);
  }

  for (const auto& meter : hud.diplo_exhaustion) {
    gsg::ui::set_meter_visible(hud, meter, wartime);
  }
  if (wartime) {
    const auto exhaustion = [](double v) {
      const double limit = gsg::ForcesParams::k_peace_exhaustion;
      gsg::ui::MeterView m;
      m.value = format_percent(v);
      m.level = v;
      m.mark = limit;
      m.tone = tone_high_bad(v, limit / 2.0, limit);
      return m;
    };
    const auto* mine = world.find_country(me);
    gsg::ui::set_meter(hud, hud.diplo_exhaustion[0],
                       exhaustion(mine ? mine->inertia.war_exhaustion : 0.0));
    gsg::ui::set_meter(hud, hud.diplo_exhaustion[1], exhaustion(target.inertia.war_exhaustion));
    for (const auto& g : world.forces().war_goals()) {
      const bool theirs = g.aggressor == target.id && g.target == me;
      if ((theirs || (g.aggressor == me && g.target == target.id)) && !g.regions.empty()) {
        const auto count = g.regions.size();
        lines.emplace_back((theirs ? "They want " : "You want ") + std::to_string(count) +
                               (count == 1 ? " region" : " regions"),
                           TextStyle::Body);
      }
    }
    const auto answer = gsg::peace_answer(world, me, target.id);
    const bool yes = gsg::accepts(answer);
    lines.emplace_back((yes ? "They would accept peace: " : "They would refuse peace: ") +
                           std::string(gsg::peace_answer_text(answer)),
                       yes ? TextStyle::Good : TextStyle::Muted);
  }

  if (world.allied(me, target.id)) {
    lines.emplace_back("You are allies", TextStyle::Good);
  }
  if (world.sanctioning(me, target.id)) {
    lines.emplace_back("You have sanctions on them", TextStyle::Warning);
  }
  // AI governments legislate too; show what the target has in force.
  std::string laws;
  for (const auto& id : target.government.adopted) {
    if (const auto* law = gsg::find_law(id)) {
      laws += (laws.empty() ? "Laws: " : ", ") + std::string(law->name);
    }
  }
  if (!laws.empty()) {
    lines.emplace_back(laws, TextStyle::Muted);
  }
  gsg::ui::set_diplo_lines(hud, lines);
}

} // namespace

void refresh_diplomacy(gsg::ui::PlayHud& hud, const gsg::WorldState& world,
                       const std::optional<PlaceSelection>& selection) {
  const auto& me = world.player_country();
  const bool picked = selection && selection->place.found && !selection->place.iso.empty();
  const auto* target = picked ? find_sim_country(world, selection->place.iso) : nullptr;
  const bool foreign = target && !me.empty() && target->id != me;
  show_actions(hud, foreign, foreign && world.at_war(me, target->id),
               foreign && world.sanctioning(me, target->id),
               foreign && world.allied(me, target->id));
  gsg::ui::set_content_visible(hud, hud.diplo_swatch, foreign);
  gsg::ui::set_meter_visible(hud, hud.diplo_stance, foreign);
  if (!foreign) {
    for (const auto& meter : hud.diplo_exhaustion) {
      gsg::ui::set_meter_visible(hud, meter, false);
    }
    (void)hud.ui.set_label_text(hud.diplo_title, "Diplomacy");
    show_overview(hud, world);
    return;
  }
  set_country_swatch(hud, hud.diplo_swatch, world, target->id);
  (void)hud.ui.set_label_text(hud.diplo_title, name_of(world, target->id));
  (void)hud.ui.set_label_text(hud.diplo_status, "");
  show_target(hud, world, *target);
}

namespace {

/// The good a resource deal moves, and whether the player sells it.
struct Deal {
  gsg::DealGood good;
  bool sell;
  const char* name;
};

[[nodiscard]] std::optional<Deal> deal_of(gsg::DiploAction action) {
  using A = gsg::DiploAction;
  using G = gsg::DealGood;
  switch (action) {
    case A::SellFood: return Deal{G::Food, true, "food"};
    case A::SellEnergy: return Deal{G::Energy, true, "energy"};
    case A::SellMaterials: return Deal{G::Materials, true, "materials"};
    case A::BuyFood: return Deal{G::Food, false, "food"};
    case A::BuyEnergy: return Deal{G::Energy, false, "energy"};
    case A::BuyMaterials: return Deal{G::Materials, false, "materials"};
    default: return std::nullopt;
  }
}

/// What an open action does, in a few words.
[[nodiscard]] std::string effect_text(const gsg::WorldState& world, const gsg::CountryState& me,
                                      const std::string& target, const gsg::DiploOption& option) {
  using A = gsg::DiploAction;
  const bool allied = world.allied(me.id, target);
  const auto money = [&](double units) { return format_money(treasury_musd(world, me, units)); };
  if (const auto deal = deal_of(option.action)) {
    const auto plan = deal->sell ? gsg::plan_resource_deal(world, me.id, target, deal->good)
                                 : gsg::plan_resource_deal(world, target, me.id, deal->good);
    return deal->sell ? "Earns " + money(plan.proceeds) : "Costs " + money(plan.price);
  }
  switch (option.action) {
    case A::ImproveRelations: return "They slowly warm to you";
    case A::StopImproving: return allied ? "Ends the alliance" : "Back to neutral";
    case A::Denounce: return allied ? "Ends the alliance, relations sour" : "Relations slowly sour";
    case A::ProposeTradePact:
      return "Earns " + money(world.trade_pact_yearly_income(me.id, target)) + " a year";
    case A::CancelTradePact:
      return "Loses " + money(world.trade_pact_yearly_income(me.id, target)) + " a year";
    case A::SendAid: {
      const double aid =
          std::min(std::max(0.0, me.treasury),
                   std::max(gsg::DiplomacyParams::k_aid_min,
                            gsg::DiplomacyParams::k_aid_gdp_share * world.national_gdp(me.id)));
      return "Costs " + money(aid) + ", wins goodwill";
    }
    case A::ProposeAlliance: return "They will accept";
    case A::LeaveAlliance: return "Ends the alliance";
    case A::ImposeSanctions: return "Trade stops, relations sour";
    case A::LiftSanctions: return "Trade can start again";
    case A::DeclareWar: return "Ends trade and any alliance";
    case A::MakePeace: return "They will accept";
    default: return option.detail;
  }
}

/// Why a closed action is closed, or empty when the player need not hear it.
[[nodiscard]] std::string refusal_text(const gsg::WorldState& world, const std::string& me,
                                       const std::string& target, const gsg::DiploOption& option) {
  using A = gsg::DiploAction;
  if (option.action == A::MakePeace) {
    const auto at = option.detail.find(": ");
    return at == std::string::npos ? option.detail : "No, " + option.detail.substr(at + 2);
  }
  if ((option.action != A::ProposeAlliance && option.action != A::ProposeTradePact) ||
      world.at_war(me, target)) {
    return {};
  }
  if (world.sanctioning(me, target)) return "Lift your sanctions first";
  if (world.sanctioning(target, me)) return "They have sanctions on you";
  return option.detail.starts_with("They distrust") ? "They do not trust you"
                                                    : "Relations are not good enough";
}

}  // namespace

std::vector<gsg::ui::CountryMenuEntry> country_menu_entries(const gsg::WorldState& world,
                                                            const std::string& target) {
  std::vector<gsg::ui::CountryMenuEntry> out;
  const auto* me = world.find_country(world.player_country());
  if (!me) {
    return out;
  }
  const bool wartime = world.at_war(me->id, target);
  for (const auto& option : gsg::diplomacy_options(world, me->id, target)) {
    // Goodwill and harsh words mean nothing to a country you are fighting.
    if (wartime && (option.action == gsg::DiploAction::SendAid ||
                    option.action == gsg::DiploAction::Denounce ||
                    option.action == gsg::DiploAction::StopImproving)) {
      continue;
    }
    gsg::ui::CountryMenuEntry entry;
    entry.label = option.label;
    entry.enabled = option.available;
    entry.danger = option.action == gsg::DiploAction::DeclareWar;
    entry.action = static_cast<int>(option.action);
    entry.detail = option.available ? effect_text(world, *me, target, option)
                                    : refusal_text(world, me->id, target, option);
    if (!entry.detail.empty()) {
      out.push_back(std::move(entry));
    }
  }
  return out;
}

std::string country_menu_summary(const gsg::WorldState& world, const std::string& target) {
  const auto& me = world.player_country();
  if (world.at_war(me, target)) {
    return "At war with you";
  }
  const double r = world.relation_between(me, target);
  std::string text = r >= gsg::EconomyParams::k_relation_friendly_threshold  ? "Friendly"
                     : r <= gsg::EconomyParams::k_relation_hostile_threshold ? "Hostile"
                     : r >= 0.05                                             ? "Warm"
                     : r <= -0.05                                            ? "Cool"
                                                                             : "Neutral";
  if (world.allied(me, target)) text += ", allied";
  if (world.trade_pact(me, target)) text += ", trade agreement";
  if (world.sanctioning(me, target)) text += ", under your sanctions";
  if (world.sanctioning(target, me)) text += ", sanctions you";
  return text;
}

std::string country_action_text(const gsg::WorldState& world, const std::string& target,
                                gsg::DiploAction action, const gsg::DiploResult& result) {
  if (!result.done) {
    return result.message;
  }
  const std::string them = name_of(world, target);
  if (const auto deal = deal_of(action)) {
    return std::string(deal->sell ? "Sold " : "Bought ") + deal->name +
           (deal->sell ? " to " : " from ") + them;
  }
  return action == gsg::DiploAction::SendAid ? "Aid sent to " + them : result.message;
}

} // namespace gsg::game
