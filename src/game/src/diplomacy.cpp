#include "gsg/game/diplomacy.hpp"

#include "gsg/game/market.hpp"
#include "gsg/game/play_pages.hpp"
#include "gsg/sim/assessment.hpp"
#include "gsg/sim/diplomacy.hpp"
#include "gsg/sim/equipment.hpp"
#include "gsg/sim/forces.hpp"
#include "gsg/sim/inertia.hpp"
#include "gsg/sim/laws.hpp"
#include "gsg/sim/macro.hpp"
#include "gsg/sim/missiles.hpp"
#include "gsg/sim/nuclear.hpp"
#include "gsg/sim/report.hpp"
#include "gsg/sim/reputation.hpp"
#include "gsg/sim/settlement.hpp"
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

/// What the player's aid to a country costs, in treasury units.
[[nodiscard]] double aid_cost(const gsg::WorldState& world, const gsg::CountryState& me) {
  return gsg::aid_amount(world, me.id);
}

void show_actions(gsg::ui::PlayHud& hud, bool foreign, bool wartime, bool sanctioned,
                  bool allied) {
  // Declare war only while at peace. Aid, sanctions and alliance follow the
  // same rules as the country menu; peace has its own card.
  const auto show = [&](gsg::ui::WidgetId id, bool on) {
    gsg::ui::set_content_visible(hud, id, on);
  };
  show(hud.war_btn, foreign && !wartime);
  show(hud.alliance_btn, foreign && !wartime && !sanctioned && !allied);
  show(hud.sanction_btn, foreign && !sanctioned);
  show(hud.lift_btn, foreign && sanctioned);
  show(hud.aid_btn, foreign && !wartime);
}

/// What the world thinks of the player's word, and the last thing that hurt it.
[[nodiscard]] gsg::ui::MeterView reputation_view(const gsg::WorldState& world,
                                                 const std::string& me) {
  const auto* record = gsg::standing_record(world, me);
  const double standing = record ? record->standing : 0.0;
  gsg::ui::MeterView view;
  view.level = standing;
  view.value = standing <= -0.5    ? "Pariah"
               : standing <= -0.25 ? "Distrusted"
               : standing <= -0.05 ? "Damaged"
               : standing >= 0.25  ? "Respected"
                                   : "Clean";
  view.tone = standing <= -0.25   ? TextStyle::Bad
              : standing <= -0.05 ? TextStyle::Warning
              : standing >= 0.25  ? TextStyle::Good
                                  : TextStyle::Body;
  if (record) {
    view.note = std::string(gsg::deed_text(record->deed));
    view.trend = standing < 0.0 ? gsg::ui::Trend::UpGood : gsg::ui::Trend::DownBad;
  } else {
    view.note = "You keep your word";
  }
  return view;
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
  lines.emplace_back(allies.empty() ? "No allies yet" : "Allied with " + name_list(allies),
                     TextStyle::Body);
  if (!sanctions.empty()) {
    lines.emplace_back("Sanctions on " + name_list(sanctions), TextStyle::Body);
  }
  gsg::ui::set_diplo_lines(hud, lines);
  gsg::ui::set_meter(hud, hud.diplo_reputation, reputation_view(world, me));
  (void)hud.ui.set_label_text(hud.diplo_status,
                              "Click a country on the map to deal with it");
}

/// How the target sees the player, and the war between them (P3d). A crisis has
/// its own card (crisis.hpp).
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
  }

  if (world.allied(me, target.id)) {
    lines.emplace_back("You are allies", TextStyle::Good);
  }
  if (world.sanctioning(me, target.id)) {
    lines.emplace_back("You have sanctions on them", TextStyle::Warning);
  }
  if (gsg::nuclear_power(world, target.id)) {
    const double risk = gsg::strike_risk(world, target.id);
    lines.emplace_back(risk > 0.0 ? format_percent(risk) +
                                        " risk a month that they use nuclear weapons"
                                  : "They have nuclear weapons",
                       risk > 0.0 ? TextStyle::Bad : TextStyle::Warning);
  }
  if (!wartime) {
    if (const auto deed = gsg::judge_war(world, me, target.id); deed != gsg::Deed::Count) {
      lines.emplace_back(deed == gsg::Deed::AttackedPartner
                             ? "Attacking a partner would ruin your reputation"
                         : deed == gsg::Deed::BrokePeace
                             ? "Attacking so soon after making peace would ruin your reputation"
                             : "Attacking without cause would hurt your reputation",
                         TextStyle::Muted);
    }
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

/// The regions at stake in the order the card lists them: what the player
/// took, then what was taken from it, most people first.
[[nodiscard]] std::vector<gsg::OccupiedRegion> at_stake(const gsg::WorldState& world,
                                                        const std::string& target) {
  const auto& me = world.player_country();
  auto list = gsg::occupied_between(world, me, target);
  std::unordered_map<std::string_view, double> people;
  for (const auto& r : world.regions()) people.emplace(r.id, r.population);
  std::stable_sort(list.begin(), list.end(), [&](const auto& a, const auto& b) {
    const bool mine_a = a.holder == me;
    const bool mine_b = b.holder == me;
    return mine_a != mine_b ? mine_a : people[a.region] > people[b.region];
  });
  return list;
}

/// What the player's peace offer to the target would settle, and their answer.
void show_peace(gsg::ui::PlayHud& hud, const gsg::WorldState& world, const std::string& target,
                bool wartime) {
  auto& card = hud.peace;
  if (!wartime || card.target != target) {
    card.choices.clear();
    card.best = false;
    card.first = 0;
    card.target = target;
  }
  gsg::ui::set_peace_card(hud, wartime);
  if (!wartime) {
    return;
  }
  const auto& me = world.player_country();
  const auto terms = peace_card_terms(hud, world, target);
  const auto balance = gsg::weigh_peace(world, me, target, terms);
  const bool yes = gsg::accepts(balance.answer);
  (void)hud.ui.set_label_text(card.answer,
                              name_of(world, target) + (yes ? " accepts: " : " refuses: ") +
                                  std::string(gsg::peace_answer_text(balance.answer)));
  (void)hud.ui.set_label_style(card.answer, yes ? TextStyle::Good : TextStyle::Bad);

  const auto stake = at_stake(world, target);
  if (card.first >= stake.size()) {
    card.first = 0;
  }
  std::unordered_map<std::string_view, const gsg::RegionState*> regions;
  for (const auto& r : world.regions()) regions.emplace(r.id, &r);
  std::size_t shown = 0;
  for (std::size_t i = 0; i < card.rows.size(); ++i) {
    if (card.first + i >= stake.size()) {
      gsg::ui::set_peace_row(hud, i, {}, {}, {}, {}, false);
      continue;
    }
    const auto& o = stake[card.first + i];
    const bool mine = o.holder == me;
    const bool stays = std::binary_search(terms.ceded.begin(), terms.ceded.end(), o.region);
    const auto it = regions.find(o.region);
    const std::string name = it != regions.end() ? display_or_id(it->second->name, o.region) : o.region;
    gsg::ui::set_peace_row(hud, i, o.region, name, mine ? "You keep" : "They keep",
                           mine ? "Give back" : "Get back", stays);
    set_country_swatch(hud, card.rows[i].swatch, world, stays ? o.holder : o.owner);
    ++shown;
  }
  const bool paged = stake.size() > card.rows.size();
  (void)hud.ui.set_label_text(card.more_label,
                              std::to_string(card.first + 1) + " to " +
                                  std::to_string(card.first + shown) + " of " +
                                  std::to_string(stake.size()) + " regions");
  gsg::ui::set_content_visible(hud, card.more_label, paged);
  gsg::ui::set_content_visible(hud, card.more_btn, paged);

  // The bar only means something when the size of the ask decides.
  const bool sized = !stake.empty() && balance.answer != gsg::PeaceAnswer::AcceptBeaten &&
                     (yes || balance.answer == gsg::PeaceAnswer::RefuseTooMuch);
  gsg::ui::set_meter_visible(hud, card.ask, sized);
  if (sized) {
    constexpr double k_limit_at = 0.7;  // where on the bar their limit sits
    const double share = balance.yield > 0.0 ? balance.cost / balance.yield : 0.0;
    gsg::ui::MeterView view;
    view.level = std::min(1.0, share * k_limit_at);
    view.mark = k_limit_at;
    view.tone = yes ? TextStyle::Good : TextStyle::Bad;
    view.value = !yes ? "Too much" : balance.cost > 0.0 ? "Within reach" : "Nothing";
    view.note = "the line is their limit";
    gsg::ui::set_meter(hud, card.ask, view);
  }
  const auto best = gsg::best_terms(world, me, target);
  if (auto* button = hud.ui.find(card.best_btn)) {
    button->text = gsg::regions_lost(world, me, target, best) > 0 ? "See what they would accept"
                                                                  : "Best deal";
  }
  gsg::ui::set_content_visible(hud, card.best_btn, !(terms == best));
  gsg::ui::set_content_visible(hud, hud.peace_btn, yes);
}

} // namespace

gsg::PeaceTerms peace_card_terms(const gsg::ui::PlayHud& hud, const gsg::WorldState& world,
                                 const std::string& target) {
  const auto& me = world.player_country();
  auto terms = gsg::best_terms(world, me, target);
  const bool open = hud.peace.target == target;
  // Never propose giving up the player's own land unasked: the card then
  // shows their refusal, and Best deal shows their price.
  if (!open || !hud.peace.best) {
    for (const auto& o : gsg::occupied_between(world, me, target)) {
      if (o.owner == me) std::erase(terms.ceded, o.region);
    }
  }
  if (!open) {
    return terms;
  }
  for (const auto& o : gsg::occupied_between(world, me, target)) {
    const auto& picked = hud.peace.choices;
    const auto it = std::find_if(picked.begin(), picked.end(),
                                 [&](const auto& c) { return c.first == o.region; });
    if (it == picked.end()) {
      continue;
    }
    const auto at = std::lower_bound(terms.ceded.begin(), terms.ceded.end(), o.region);
    const bool there = at != terms.ceded.end() && *at == o.region;
    if (it->second && !there) {
      terms.ceded.insert(at, o.region);
    } else if (!it->second && there) {
      terms.ceded.erase(at);
    }
  }
  return terms;
}

bool peace_card_click(gsg::ui::PlayHud& hud, const gsg::WorldState& world,
                      const std::string& target, gsg::ui::WidgetId hit) {
  auto& card = hud.peace;
  if (!card.on || card.target != target) {
    return false;
  }
  if (hit == card.best_btn) {
    card.choices.clear();
    card.best = true;
    return true;
  }
  if (hit == card.more_btn) {
    card.first += card.rows.size();  // past the end starts over
    return true;
  }
  for (const auto& row : card.rows) {
    if (row.region.empty() || (hit != row.keep_btn && hit != row.back_btn)) {
      continue;
    }
    // From the first choice on, every region stays as the card shows it: the
    // suggestion no longer moves under the player's hand.
    if (card.choices.empty()) {
      const auto terms = peace_card_terms(hud, world, target);
      for (const auto& o : gsg::occupied_between(world, world.player_country(), target)) {
        card.choices.emplace_back(
            o.region, std::binary_search(terms.ceded.begin(), terms.ceded.end(), o.region));
      }
    }
    const bool stays = hit == row.keep_btn;
    const auto it = std::find_if(card.choices.begin(), card.choices.end(),
                                 [&](const auto& c) { return c.first == row.region; });
    if (it != card.choices.end()) {
      it->second = stays;
    } else {
      card.choices.emplace_back(row.region, stays);
    }
    return true;
  }
  return false;
}

std::string offer_peace_card(const gsg::ui::PlayHud& hud, gsg::WorldState& world,
                             const std::string& target) {
  const std::string me = world.player_country();
  const auto terms = peace_card_terms(hud, world, target);
  const std::string text = gsg::peace_terms_text(world, me, target, terms);
  const auto answer = gsg::offer_peace(world, me, target, terms);
  return gsg::accepts(answer) ? "Peace signed. " + text
                              : "Peace refused: " + std::string(gsg::peace_answer_text(answer));
}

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
  gsg::ui::set_meter_visible(hud, hud.diplo_reputation, !foreign && !me.empty());
  if (!foreign) {
    for (const auto& meter : hud.diplo_exhaustion) {
      gsg::ui::set_meter_visible(hud, meter, false);
    }
    show_peace(hud, world, {}, false);
    (void)hud.ui.set_label_text(hud.diplo_title, "Diplomacy");
    show_overview(hud, world);
    return;
  }
  if (const auto* mine = world.find_country(me)) {
    const std::string aid =
        "Send aid, " + format_money(treasury_musd(world, *mine, aid_cost(world, *mine)));
    set_button_text(hud.ui, hud.aid_btn, aid.c_str());
  }
  set_country_swatch(hud, hud.diplo_swatch, world, target->id);
  (void)hud.ui.set_label_text(hud.diplo_title, name_of(world, target->id));
  (void)hud.ui.set_label_text(hud.diplo_status, "");
  show_target(hud, world, *target);
  show_peace(hud, world, target->id, world.at_war(me, target->id));
}

namespace {

/// Selling or buying goods, which the Market page handles.
[[nodiscard]] bool moves_goods(gsg::DiploAction action) noexcept {
  return action >= gsg::DiploAction::SellFood && action <= gsg::DiploAction::BuyMaterials;
}

/// What an open action does, in a few words.
[[nodiscard]] std::string effect_text(const gsg::WorldState& world, const gsg::CountryState& me,
                                      const std::string& target, const gsg::DiploOption& option) {
  using A = gsg::DiploAction;
  const bool allied = world.allied(me.id, target);
  const auto money = [&](double units) { return format_money(treasury_musd(world, me, units)); };
  switch (option.action) {
    case A::ImproveRelations: return "They slowly warm to you";
    case A::StopImproving: return allied ? "Ends the alliance" : "Back to neutral";
    case A::Denounce: return allied ? "Ends the alliance, relations sour" : "Relations slowly sour";
    case A::ProposeTradePact:
      return "Earns " + money(world.trade_pact_yearly_income(me.id, target)) + " a year";
    case A::CancelTradePact:
      return "Loses " + money(world.trade_pact_yearly_income(me.id, target)) +
             " a year, hurts your reputation";
    case A::SendAid: {
      return "Costs " + money(aid_cost(world, me)) + ", wins goodwill";
    }
    case A::AskForAid:
      return "Get " + money(gsg::aid_on_request(world, me.id, target)) + " for political capital";
    case A::ProposeAlliance: return "They will accept";
    case A::LeaveAlliance: return "Ends the alliance, hurts your reputation";
    case A::ImposeSanctions: return "Trade stops, relations sour";
    case A::LiftSanctions: return "Trade can start again";
    case A::DeclareWar:
      return gsg::judge_war(world, me.id, target) == gsg::Deed::Count
                 ? "Ends trade and any alliance"
                 : "Ends trade, hurts your reputation";
    case A::MakePeace: {
      const auto terms = gsg::best_terms(world, me.id, target);
      const auto occupied = gsg::occupied_between(world, me.id, target);
      const auto mine = std::count_if(occupied.begin(), occupied.end(),
                                      [&](const auto& o) { return o.holder == me.id; });
      return mine == 0 ? "They accept the old borders"
                       : "You keep " +
                             std::to_string(gsg::regions_lost(world, target, me.id, terms)) +
                             " of the " + std::to_string(mine) + " you took";
    }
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
  if (option.action == A::ImproveRelations && !world.at_war(me, target)) return option.detail;
  if (option.action == A::AskForAid && !world.at_war(me, target) &&
      (option.detail.starts_with("Not enough") || option.detail.starts_with("They cannot"))) {
    return option.detail;
  }
  if ((option.action != A::ProposeAlliance && option.action != A::ProposeTradePact &&
       option.action != A::AskForAid) ||
      world.at_war(me, target)) {
    return {};
  }
  if (world.sanctioning(me, target)) return "Lift your sanctions first";
  if (world.sanctioning(target, me)) return "They have sanctions on you";
  return option.detail.starts_with("They distrust") ? "They do not trust you"
                                                    : "Relations are not good enough";
}

}  // namespace

namespace {

[[nodiscard]] std::string region_label(const gsg::WorldState& world, const std::string& id) {
  for (const auto& r : world.regions()) {
    if (r.id == id) return gsg::ui::elide(display_or_id(r.name, r.id), 150);
  }
  return "this region";
}

[[nodiscard]] std::string missile_name(std::size_t which) {
  const auto* spec = gsg::find_equipment(gsg::k_missile_items[which]);
  return spec ? spec->name : std::string(gsg::k_missile_items[which]);
}

[[nodiscard]] std::string missile_block_text(const gsg::WorldState& world, gsg::MissileBlock block,
                                             const std::string& region) {
  using B = gsg::MissileBlock;
  switch (block) {
    case B::None: return {};
    case B::NoneSpare: return "None spare, your companies have them";
    case B::OwnRegion: return "You hold " + region_label(world, region);
    case B::NotAtWar: return "Only in war";
    case B::OutOfReach: return "Too far, move a company closer";
    case B::NotAMissile:
    case B::NoTarget: break;
  }
  return "Right-click a state to aim";
}

/// One line for each missile the player owns.
void add_missiles(std::vector<gsg::ui::CountryMenuEntry>& out, const gsg::WorldState& world,
                  const std::string& me, const std::string& target, const std::string& region) {
  for (std::size_t i = 0; i < gsg::k_missile_items.size(); ++i) {
    const auto item = gsg::k_missile_items[i];
    if (gsg::equipment_held(world, me, item) < 1) continue;
    auto block = gsg::missile_blocked(world, me, item, region);
    // Without a war there is nothing to aim at yet.
    if (block == gsg::MissileBlock::NoTarget && !world.at_war(me, target)) {
      block = gsg::MissileBlock::NotAtWar;
    }
    gsg::ui::CountryMenuEntry e;
    e.label = "Launch " + missile_name(i);
    if (e.label.size() > 7) e.label[7] = static_cast<char>(std::tolower(static_cast<unsigned char>(e.label[7])));
    e.enabled = block == gsg::MissileBlock::None;
    e.danger = true;
    e.action = k_launch_action + static_cast<int>(i);
    e.detail = e.enabled ? "At " + region_label(world, region) + ", " +
                               std::to_string(gsg::arsenal_sets(world, me, item)) + " ready"
                         : missile_block_text(world, block, region);
    out.push_back(std::move(e));
  }
}

} // namespace

std::string menu_country(const gsg::WorldState& world, const gsg::borders::LookupResult& place) {
  if (!place.found) return {};
  const auto& me = world.player_country();
  if (place.has_region) {
    for (const auto& r : world.regions()) {
      if (r.id == place.region_id && world.at_war(me, r.country)) return r.country;
    }
  }
  const auto* c = place.iso.empty() ? nullptr : find_sim_country(world, place.iso);
  return c && c->id != me ? c->id : std::string();
}

LaunchReply launch_from_menu(gsg::WorldState& world, int action, const std::string& region) {
  const auto which = static_cast<std::size_t>(action - k_launch_action);
  if (action < k_launch_action || which >= gsg::k_missile_items.size()) return {};
  const std::string me = world.player_country();
  const auto hit = gsg::launch_missiles(world, me, gsg::k_missile_items[which], region);
  if (hit.block != gsg::MissileBlock::None) {
    return {missile_block_text(world, hit.block, region), false};
  }
  // One line of the menu: what it was, then men, vehicles and the state.
  const int men = hit.killed + hit.wounded;
  std::string text =
      "Hit " + (hit.company.empty() ? "the garrison" : gsg::ui::elide(hit.company, 160)) + ": " +
      std::to_string(men) + (men == 1 ? " man" : " men");
  if (hit.vehicles > 0) {
    text += ", " + std::to_string(hit.vehicles) + (hit.vehicles == 1 ? " vehicle" : " vehicles");
  }
  text += ", " + format_percent(hit.damage01) + " damage";
  return {std::move(text), true};
}

std::vector<gsg::ui::CountryMenuEntry> country_menu_entries(const gsg::WorldState& world,
                                                            const std::string& target,
                                                            const std::string& region) {
  std::vector<gsg::ui::CountryMenuEntry> out;
  const auto* me = world.find_country(world.player_country());
  if (!me) {
    return out;
  }
  const bool wartime = world.at_war(me->id, target);
  add_missiles(out, world, me->id, target, region);
  for (const auto& option : gsg::diplomacy_options(world, me->id, target)) {
    // Buying and selling happens on the Market page, one line for all of it.
    if (moves_goods(option.action)) {
      if (option.action == gsg::DiploAction::SellFood && world.can_trade(me->id, target)) {
        gsg::ui::CountryMenuEntry market;
        market.label = "Open the market";
        market.enabled = true;
        market.action = k_open_market_action;
        market.detail = "Buy from them or sell to them";
        out.push_back(std::move(market));
      }
      continue;
    }
    // Goodwill and harsh words mean nothing to a country you are fighting.
    if (wartime && (option.action == gsg::DiploAction::SendAid ||
                    option.action == gsg::DiploAction::AskForAid ||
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
  for (const auto& c : world.forces().crises()) {
    if (c.aggressor == target && c.target == me) {
      text += ", threatens you";
      break;
    }
  }
  return text;
}

std::string country_action_text(const gsg::WorldState& world, const std::string& target,
                                gsg::DiploAction action, const gsg::DiploResult& result) {
  if (!result.done) {
    return result.message;
  }
  const std::string them = name_of(world, target);
  if (action == gsg::DiploAction::AskForAid) return them + " sends you aid";
  return action == gsg::DiploAction::SendAid ? "Aid sent to " + them : result.message;
}

} // namespace gsg::game
