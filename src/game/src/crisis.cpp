#include "gsg/game/crisis.hpp"

#include "gsg/game/policy.hpp"
#include "gsg/sim/forces.hpp"
#include "gsg/sim/nuclear.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <utility>

namespace gsg::game {

namespace {

using gsg::CrisisMove;
using gsg::ui::TextStyle;

/// Three seconds at month speed.
constexpr std::uint64_t k_reply_days = 90;
constexpr std::uint64_t k_news_days = 30;

[[nodiscard]] std::string name_of(const gsg::WorldState& world, const std::string& id) {
  const auto* c = world.find_country(id);
  return c ? display_or_id(c->name, c->id) : id;
}

[[nodiscard]] std::string days_text(std::uint64_t days) {
  return std::to_string(days) + (days == 1 ? " day" : " days");
}

[[nodiscard]] std::string threat_text(const gsg::WorldState& world, const gsg::Crisis& c) {
  const bool me = c.target == world.player_country();
  return name_of(world, c.aggressor) + " threatens " + (me ? "you" : name_of(world, c.target));
}

/// Why it started, and what would end it, in one line.
[[nodiscard]] std::string cause_text(const gsg::WorldState& world, const gsg::Crisis& c) {
  const bool me = c.target == world.player_country();
  const auto* t = world.find_country(c.target);
  switch (c.reason) {
    case gsg::WarReason::ReclaimBreakaway:
      return me ? "They want their breakaway state back" : "It wants its breakaway state back";
    case gsg::WarReason::BorderHostility:
      return me ? "You are on hostile terms. Better relations would end it"
                : "The two are on hostile terms";
    case gsg::WarReason::DefendAlly:
      return me ? "You are fighting their ally" : "It wants to protect an ally";
    case gsg::WarReason::Opportunism: {
      if (!me) return name_of(world, c.target) + " is in turmoil and looks weak";
      const double need = gsg::ForcesParams::k_ai_war_turmoil_approval;
      const bool unpopular = t && t->approval < need;
      const bool rebels = std::any_of(
          world.regions().begin(), world.regions().end(),
          [&](const gsg::RegionState& r) { return r.country == c.target && r.rebelling; });
      if (unpopular && rebels) return "You look weak: low approval and a rebellion";
      if (rebels) return "You look weak. Ending the rebellion would end it";
      if (unpopular) return "You look weak. Approval above " + format_percent(need) + " would end it";
      return "Your turmoil tempted them, and it is over. This should pass";
    }
  }
  return {};
}

[[nodiscard]] gsg::ui::MeterView risk_view(const gsg::CrisisOutlook& o) {
  gsg::ui::MeterView v;
  v.level = o.war_chance;
  v.value = format_percent(o.war_chance);
  v.tone = o.war_chance <= 0.0    ? TextStyle::Good
           : o.war_chance < 0.20  ? TextStyle::Warning
                                  : TextStyle::Bad;
  v.note = days_text(o.days_left) + " left";
  return v;
}

/// What has been done about it so far, in a few words. Empty when nothing.
[[nodiscard]] std::string answer_text(const gsg::WorldState& world, const gsg::Crisis& c) {
  const bool me = c.target == world.player_country();
  if (c.guarantor == world.player_country() && !c.guarantor.empty()) return "You stand with them";
  if (!c.guarantor.empty()) {
    return name_of(world, c.guarantor) + (me ? " stands with you" : " stands with them");
  }
  if (me) return {};
  if (c.stood_firm) return "Their army is mobilised";
  if (c.deal_relief > 0.0) return "They paid to be left alone";
  if (c.talks_relief > 0.0) return "The two are talking";
  return {};
}

[[nodiscard]] gsg::ui::MeterView defence_view(const gsg::CrisisOutlook& o, bool nuclear,
                                              const std::string& answer) {
  gsg::ui::MeterView v;
  v.level = std::clamp(o.defence, 0.0, 1.0);
  // Never "100%" while it falls short.
  v.value = format_percent(o.deterred ? 1.0 : std::min(o.defence, 0.99));
  v.tone = o.deterred ? TextStyle::Good : TextStyle::Body;
  v.note = !answer.empty()  ? answer
           : o.deterred     ? (nuclear ? "Nuclear weapons hold them back"
                                       : "Strong enough to scare them off")
           : !o.can_fight   ? "Their army is not ready to attack"
                            : "At 100% they back down";
  return v;
}

[[nodiscard]] std::string label_of(CrisisMove move) {
  switch (move) {
    case CrisisMove::Talks: return "Hold talks";
    case CrisisMove::Deal: return "Pay them off";
    case CrisisMove::StandFirm: return "Mobilise the army";
    case CrisisMove::CallBluff: return "Call their bluff";
    case CrisisMove::Mediate: return "Mediate";
    case CrisisMove::Guarantee: return "Promise to defend them";
  }
  return {};
}

[[nodiscard]] gsg::ui::CrisisCardView::Action action_view(const gsg::WorldState& world,
                                                          const gsg::CountryState& me,
                                                          double now,
                                                          const gsg::CrisisOption& o) {
  gsg::ui::CrisisCardView::Action a;
  a.label = label_of(o.move);
  a.enabled = o.available;
  if (!o.available) {
    a.cost = o.why_not;
    return a;
  }
  const std::string before = format_percent(now);
  const std::string after = format_percent(o.war_chance);
  if (o.move == CrisisMove::CallBluff) {
    a.effect = o.war_chance > 0.0 ? after + " risk of war today" : "They will back down";
    a.effect_tone = o.war_chance > 0.0 ? TextStyle::Bad : TextStyle::Good;
    a.danger = o.war_chance > 0.0;
    a.cost = o.war_chance > 0.0 ? "Or they back down for a year" : "And stay away for a year";
    return a;
  }
  a.effect = before == after ? "Risk stays at " + after : "Risk " + before + " to " + after;
  a.effect_tone = o.war_chance < now   ? TextStyle::Good
                  : o.war_chance > now ? TextStyle::Bad
                                       : TextStyle::Body;
  if (o.capital > 0.0) a.cost = format_fixed(o.capital, 1) + " political capital";
  if (o.money > 0.0) {
    a.cost += (a.cost.empty() ? "" : ", ") + format_money(treasury_musd(world, me, o.money));
  }
  if (o.move == CrisisMove::Deal) a.cost += ", costs approval";
  return a;
}

} // namespace

const gsg::Crisis* crisis_in_focus(const gsg::WorldState& world,
                                   const std::optional<PlaceSelection>& selection,
                                   const CrisisFocus& focus) {
  const std::string picked = selection && selection->place.found ? selection->place.iso : "";
  if (focus.pinned != 0 && focus.pinned_with == picked) {
    if (const auto* c = gsg::find_crisis(world, focus.pinned)) return c;
  }
  const auto& me = world.player_country();
  const auto* target = picked.empty() ? nullptr : find_sim_country(world, picked);
  const gsg::Crisis* best = nullptr;
  double best_score = -1.0;
  for (const auto& c : world.forces().crises()) {
    double score = gsg::crisis_outlook(world, c).war_chance;
    if (c.target == me) score += 2.0;
    if (target && target->id != me && (c.aggressor == target->id || c.target == target->id)) {
      score += 4.0;
    }
    if (score > best_score) {
      best_score = score;
      best = &c;
    }
  }
  return best;
}

void refresh_crisis_card(gsg::ui::PlayHud& hud, const gsg::WorldState& world,
                         const std::optional<PlaceSelection>& selection, CrisisFocus& focus) {
  const auto* me = world.find_country(world.player_country());
  const auto* c = me ? crisis_in_focus(world, selection, focus) : nullptr;
  focus.shown = c ? c->id : 0;
  focus.others.clear();
  if (!c) {
    gsg::ui::hide_crisis_card(hud);
    return;
  }
  const auto outlook = gsg::crisis_outlook(world, *c);
  gsg::ui::CrisisCardView view;
  view.title = threat_text(world, *c);
  view.cause = cause_text(world, *c);
  view.risk = risk_view(outlook);
  view.defence_label =
      c->target == me->id ? "Your defence" : name_of(world, c->target) + (name_of(world, c->target).ends_with('s') ? "' defence" : "'s defence");
  view.defence = defence_view(
      outlook, gsg::nuclear_shield(world, c->target, c->aggressor).strength > 0.0,
      answer_text(world, *c));
  for (const auto& o : gsg::crisis_options(world, me->id, *c)) {
    const bool face = o.move == CrisisMove::StandFirm || o.move == CrisisMove::CallBluff ||
                      o.move == CrisisMove::Guarantee;
    view.actions[face ? 1 : 0].push_back(action_view(world, *me, outlook.war_chance, o));
  }
  const auto day = world.forces().day();
  if (focus.reply_to == c->id && day <= focus.reply_day + k_reply_days) {
    view.reply = focus.reply;
  }

  // The rest of the world's crises, against the player first, then by risk.
  std::vector<std::pair<double, const gsg::Crisis*>> rest;
  for (const auto& other : world.forces().crises()) {
    if (other.id == c->id) continue;
    rest.emplace_back(gsg::crisis_outlook(world, other).war_chance +
                          (other.target == me->id ? 1.0 : 0.0),
                      &other);
  }
  std::stable_sort(rest.begin(), rest.end(),
                   [](const auto& a, const auto& b) { return a.first > b.first; });
  for (std::size_t i = 0; i < rest.size() && i < gsg::ui::k_crisis_others; ++i) {
    focus.others.push_back(rest[i].second->id);
    view.others.push_back(threat_text(world, *rest[i].second));
  }
  gsg::ui::set_crisis_card(hud, view);
}

bool click_crisis_card(gsg::ui::PlayHud& hud, gsg::WorldState& world,
                       const std::optional<PlaceSelection>& selection, CrisisFocus& focus,
                       gsg::ui::WidgetId id) {
  if (!hud.crisis.on || id == gsg::ui::k_invalid_id) return false;
  for (std::size_t i = 0; i < hud.crisis.others.size() && i < focus.others.size(); ++i) {
    if (id == hud.crisis.others[i]) {
      focus.pinned = focus.others[i];
      focus.pinned_with = selection && selection->place.found ? selection->place.iso : "";
      refresh_crisis_card(hud, world, selection, focus);
      return true;
    }
  }
  const auto* c = gsg::find_crisis(world, focus.shown);
  if (!c) return false;
  // The buttons follow crisis_options: talking on the left, facing on the
  // right, each in that order.
  std::array<std::size_t, 2> row{};
  for (const auto& o : gsg::crisis_options(world, world.player_country(), *c)) {
    const std::size_t side = o.move == CrisisMove::StandFirm || o.move == CrisisMove::CallBluff ||
                                     o.move == CrisisMove::Guarantee
                                 ? 1
                                 : 0;
    const std::size_t at = row[side]++;
    if (at >= gsg::ui::k_crisis_rows || id != hud.crisis.actions[side][at].button) continue;
    const std::uint32_t crisis_id = c->id;
    const auto result =
        gsg::perform_crisis_move(world, world.player_country(), crisis_id, o.move);
    focus.reply = result.message;
    focus.reply_to = crisis_id;
    focus.reply_day = world.forces().day();
    if (!gsg::find_crisis(world, crisis_id)) {
      // It is settled, and its card is gone: say how in the tab bar.
      (void)hud.ui.set_label_text(hud.message_label, result.message);
    }
    refresh_crisis_card(hud, world, selection, focus);
    return true;
  }
  return false;
}

bool refresh_crisis_notice(gsg::ui::PlayHud& hud, const gsg::WorldState& world) {
  hud.notice_is_crisis = false;
  const auto& me = world.player_country();
  if (me.empty()) return false;
  const auto day = world.forces().day();
  if (const auto* c = gsg::crisis_against(world, me)) {
    const auto left = c->day_ends > day ? c->day_ends - day : 0;
    gsg::ui::set_notice(hud, threat_text(world, *c) + ", " + days_text(left) + " left",
                        TextStyle::Bad);
    hud.notice_is_crisis = true;
    return true;
  }
  const auto& past = world.forces().crisis_outcomes();
  for (auto it = past.rbegin(); it != past.rend(); ++it) {
    if (day > it->day + k_news_days) break;
    if (it->target != me && it->guarantor != me) continue;
    gsg::ui::set_notice(hud, gsg::crisis_outcome_text(world, *it, me),
                        it->how == gsg::CrisisEnd::War || it->how == gsg::CrisisEnd::TargetStruck
                            ? TextStyle::Bad
                            : TextStyle::Good);
    return true;
  }
  return false;
}

void focus_on_threat(const gsg::WorldState& world, const std::optional<PlaceSelection>& selection,
                     CrisisFocus& focus) {
  if (const auto* c = gsg::crisis_against(world, world.player_country())) {
    focus.pinned = c->id;
    focus.pinned_with = selection && selection->place.found ? selection->place.iso : "";
  }
}

const gsg::Crisis* new_threat_since(const gsg::WorldState& world, std::uint64_t day) {
  const auto& me = world.player_country();
  if (me.empty()) return nullptr;
  for (const auto& c : world.forces().crises()) {
    if (c.target == me && c.day_started > day) return &c;
  }
  return nullptr;
}

} // namespace gsg::game
