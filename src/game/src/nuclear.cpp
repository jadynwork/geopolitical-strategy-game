#include "gsg/game/nuclear.hpp"

#include "gsg/game/policy.hpp"
#include "gsg/sim/espionage.hpp"
#include "gsg/sim/forces.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>

namespace gsg::game {

namespace {

using gsg::NuclearEventKind;
using gsg::NuclearParams;
using gsg::NuclearPosture;
using gsg::text::Icon;
using gsg::ui::TextStyle;
using gsg::ui::Trend;
using Action = gsg::ui::CrisisCardView::Action;
using Order = NuclearFocus::Order;
using View = gsg::ui::TopicCardView;

/// Three seconds at month speed.
constexpr std::uint64_t k_reply_days = 90;
constexpr std::uint64_t k_notice_days = 30;
constexpr std::uint64_t k_news_days = 365;

[[nodiscard]] std::string name_of(const gsg::WorldState& world, std::string_view id) {
  const auto* c = world.find_country(id);
  return c ? display_or_id(c->name, c->id) : std::string(id);
}

/// "4,400"
[[nodiscard]] std::string grouped(double value) {
  std::string s = std::to_string(std::llround(std::max(0.0, value)));
  for (std::size_t at = s.size(); at > 3; at -= 3) s.insert(at - 3, ",");
  return s;
}

[[nodiscard]] std::string warheads_text(double n) {
  const std::string count = grouped(n);
  return count + (count == "1" ? " warhead" : " warheads");
}

[[nodiscard]] std::string years_text(double years) {
  const long whole = std::lround(years);
  return whole < 1 ? "less than a year left"
                   : "about " + std::to_string(whole) + (whole == 1 ? " year left" : " years left");
}

[[nodiscard]] TextStyle event_tone(const gsg::NuclearEvent& e, const std::string& me) {
  switch (e.kind) {
    case NuclearEventKind::Disarmed: return TextStyle::Good;
    case NuclearEventKind::Armed: return e.country == me ? TextStyle::Good : TextStyle::Bad;
    case NuclearEventKind::Exposed: return e.country == me ? TextStyle::Bad : TextStyle::Warning;
    case NuclearEventKind::Warned: return e.target == me ? TextStyle::Bad : TextStyle::Warning;
    default: return TextStyle::Bad;
  }
}

void add_news(View& view, const gsg::WorldState& world, const std::string& me,
              const std::string& with, std::size_t limit) {
  const auto day = world.forces().day();
  const auto& all = world.nuclear().events;
  std::size_t added = 0;
  for (auto it = all.rbegin(); it != all.rend() && added < limit; ++it) {
    if (day > it->day + k_news_days) break;
    if (!with.empty() && it->country != with && it->target != with) continue;
    view.lines.push_back(
        {Icon::AlertTriangle, gsg::nuclear_event_text(world, *it, me), event_tone(*it, me)});
    ++added;
  }
}

/// What keeps `attacker` (anyone when empty) from attacking `country`.
[[nodiscard]] gsg::ui::MeterView shield_view(const gsg::WorldState& world,
                                             const std::string& country,
                                             const std::string& attacker, bool ours) {
  const auto shield = gsg::nuclear_shield(world, country, attacker);
  gsg::ui::MeterView m;
  m.level = std::clamp(shield.strength, 0.0, 1.0);
  m.value = shield.backer.empty() ? "None" : format_percent(m.level);
  if (shield.backer.empty()) {
    m.note = "No nuclear weapons, no nuclear ally";
  } else if (shield.backer == country) {
    m.note = warheads_text(gsg::warheads_of(world, country)) + (shield.warned ? ", warning given" : "");
  } else {
    m.note = "Covered by " + (shield.backer == world.player_country()
                                  ? std::string("you")
                                  : name_of(world, shield.backer));
  }
  m.tone = ours && m.level >= 0.5 ? TextStyle::Good : TextStyle::Body;
  return m;
}

[[nodiscard]] gsg::ui::MeterView program_view(double progress, const std::string& note) {
  gsg::ui::MeterView m;
  m.level = progress;
  m.value = format_percent(std::min(progress, 0.99));
  m.note = note;
  m.trend = Trend::None;
  m.tone = TextStyle::Warning;
  return m;
}

struct Builder {
  View& view;
  NuclearFocus& focus;
  void add(Action a, Order order) {
    view.actions.push_back(std::move(a));
    focus.orders.push_back(order);
  }
};

/// The player's own weapons and everybody else's.
[[nodiscard]] View overview(const gsg::WorldState& world, const gsg::CountryState& me,
                            NuclearFocus& focus) {
  View view;
  view.title = "Nuclear weapons";
  view.icon = Icon::Shield;
  Builder build{view, focus};
  const auto money = [&](double units) { return format_money(treasury_musd(world, me, units)); };
  const auto* mine = gsg::find_arsenal(world, me.id);
  const bool power = gsg::nuclear_power(world, me.id);

  auto shield = shield_view(world, me.id, {}, true);
  if (power) {
    shield.trend = mine->posture == NuclearPosture::BuildUp  ? Trend::UpGood
                   : mine->posture == NuclearPosture::Reduce ? Trend::DownGood
                                                             : Trend::None;
  }
  view.meters.push_back({"Your protection", shield, false});
  if (mine && !power) {
    view.meters.push_back(
        {"Your program",
         program_view(mine->program, mine->pursuing
                                         ? years_text(gsg::program_years_left(world, me.id))
                                         : "Stopped, know-how is fading"),
         false});
  }
  std::vector<const gsg::Arsenal*> others;
  double most = 1.0;
  for (const auto& a : world.nuclear().arsenals) {
    most = std::max(most, a.warheads);
    if (a.warheads >= 1.0 && a.country != me.id) others.push_back(&a);
  }
  std::stable_sort(others.begin(), others.end(),
                   [](const auto* a, const auto* b) { return a->warheads > b->warheads; });
  for (const auto* a : others) {
    if (view.meters.size() >= gsg::ui::k_topic_meters) break;
    gsg::ui::MeterView m;
    m.level = std::sqrt(a->warheads / most);  // so the small ones can be seen
    m.value = grouped(a->warheads);
    m.note = world.at_war(me.id, a->country)          ? "At war with you"
             : world.allied(me.id, a->country)        ? "Your ally"
             : a->posture == NuclearPosture::BuildUp ? "Building more"
                                                      : "";
    m.note_tone = world.at_war(me.id, a->country)          ? TextStyle::Bad
                  : world.allied(me.id, a->country)        ? TextStyle::Good
                  : a->posture == NuclearPosture::BuildUp ? TextStyle::Warning
                                                           : TextStyle::Muted;
    m.trend = a->posture == NuclearPosture::BuildUp ? Trend::UpBad : Trend::None;
    view.meters.push_back({name_of(world, a->country), m, false});
  }

  if (mine && mine->pursuing) {
    view.lines.push_back(
        mine->exposed
            ? gsg::ui::DecisionLine{Icon::Users, "The world knows about your program",
                                    TextStyle::Warning}
            : gsg::ui::DecisionLine{Icon::Users,
                                    format_percent(gsg::exposure_chance(world, me.id)) +
                                        " chance a month of being found out",
                                    TextStyle::Body});
  }
  add_news(view, world, me.id, {}, 2);

  if (power) {
    if (mine->posture != NuclearPosture::BuildUp) {
      build.add({"Build more", "+" + std::to_string(std::max(1L, std::lround(gsg::build_up_rate(
                                                                      world, me.id)))) +
                                   " a year, rivals follow",
                 TextStyle::Warning, money(gsg::build_up_cost(world, me.id)) + " a year", true,
                 false},
                Order::BuildUp);
    }
    if (mine->posture != NuclearPosture::Hold) {
      build.add({"Keep it as it is", "No more changes", TextStyle::Body, "Free", true, false},
                Order::Hold);
    }
    if (mine->posture != NuclearPosture::Reduce) {
      const bool can = me.government.political_capital >= NuclearParams::k_reduce_capital;
      build.add({"Cut the arsenal", "Earns reputation slowly", TextStyle::Good,
                 can ? format_fixed(NuclearParams::k_reduce_capital, 1) + " political capital"
                     : "Not enough political capital",
                 can, false},
                Order::Reduce);
    }
  } else if (mine && mine->pursuing) {
    build.add({"Stop the program", "Know-how fades over years", TextStyle::Body,
               "Saves " + money(gsg::program_cost(world, me.id)) + " a year", true, false},
              Order::Stop);
  } else {
    const std::string blocked = gsg::program_blocked(world, me.id);
    build.add({"Start a secret program", "Reputation falls if found", TextStyle::Warning,
               blocked.empty() ? format_fixed(NuclearParams::k_program_capital, 1) +
                                     " political capital, " +
                                     money(gsg::program_cost(world, me.id)) + " a year"
                               : blocked,
               blocked.empty(), false},
              Order::Start);
  }
  return view;
}

[[nodiscard]] View target_view(const gsg::WorldState& world, const gsg::CountryState& me,
                               const std::string& target, NuclearFocus& focus) {
  View view;
  view.country = true;
  view.title = name_of(world, target);
  Builder build{view, focus};
  const bool war = world.at_war(me.id, target);
  const bool power = gsg::nuclear_power(world, target);
  const auto* theirs = gsg::find_arsenal(world, target);

  view.meters.push_back({"Their protection from you", shield_view(world, target, me.id, false), false});
  view.meters.push_back({"Your protection from them", shield_view(world, me.id, target, true), false});
  // A secret program shows once it is exposed, or to a good enough network.
  if (theirs && !power && theirs->pursuing &&
      (theirs->exposed || gsg::spy_insight(world, me.id, target).sees)) {
    view.meters.push_back(
        {"Their weapons program",
         program_view(theirs->program, years_text(gsg::program_years_left(world, target))), false});
  }
  if (war && power) {
    const double risk = gsg::strike_risk(world, target);
    gsg::ui::MeterView m;
    m.level = risk;
    m.value = risk > 0.0 ? format_percent(risk) + " a month" : "Low";
    m.tone = risk > 0.0 ? TextStyle::Bad : TextStyle::Body;
    m.note = "Rises as you overrun them";
    view.meters.push_back({"Risk they strike", m, false});
  }

  const std::string answer(gsg::strike_answer(world, me.id, target));
  if (!war && !world.allied(me.id, target)) {
    if (power) {
      view.lines.push_back(
          {Icon::AlertTriangle, "War with them could turn nuclear", TextStyle::Warning});
    } else if (!answer.empty()) {
      view.lines.push_back({Icon::AlertTriangle, name_of(world, answer) + " stands behind them",
                            TextStyle::Warning});
    } else {
      view.lines.push_back(
          {Icon::Shield, "A war with them would not turn nuclear", TextStyle::Body});
    }
  }
  add_news(view, world, me.id, target, 2);

  if (gsg::nuclear_power(world, me.id) && !world.allied(me.id, target)) {
    const std::string blocked = gsg::warning_blocked(world, me.id, target);
    build.add({"Issue a nuclear warning", war ? "Tires them of the war" : "They think twice",
               TextStyle::Good,
               blocked.empty() ? format_fixed(NuclearParams::k_warn_capital, 1) +
                                     " capital, hurts reputation"
                               : blocked,
               blocked.empty(), false},
              Order::Warn);
  }
  if (war && gsg::nuclear_power(world, me.id)) {
    const bool sure = focus.confirm == target;
    build.add({sure ? "Confirm the strike" : "Launch a nuclear strike",
               answer.empty()     ? "Destroys a whole region"
               : answer == target ? "They will answer in kind"
                                  : name_of(world, answer) + " will answer",
               TextStyle::Bad, "Every ally leaves you", true, true},
              Order::Strike);
  }
  return view;
}

} // namespace

gsg::ui::TopicCardView nuclear_view(const gsg::WorldState& world,
                                    const std::optional<PlaceSelection>& selection,
                                    NuclearFocus& focus) {
  focus.orders.clear();
  focus.target.clear();
  const auto* me = world.find_country(world.player_country());
  if (!me) return {};
  const bool picked = selection && selection->place.found && !selection->place.iso.empty();
  const auto* target = picked ? find_sim_country(world, selection->place.iso) : nullptr;
  if (target && target->id != me->id) focus.target = target->id;
  if (focus.confirm != focus.target) focus.confirm.clear();
  View view = focus.target.empty() ? overview(world, *me, focus)
                                   : target_view(world, *me, focus.target, focus);
  if (!focus.reply.empty() && focus.reply_to == focus.target &&
      world.forces().day() <= focus.reply_day + k_reply_days) {
    view.reply = focus.reply;
  }
  return view;
}

void refresh_nuclear(gsg::ui::PlayHud& hud, const gsg::WorldState& world,
                     const std::optional<PlaceSelection>& selection, NuclearFocus& focus) {
  if (hud.topic != gsg::ui::DiploTopic::Nuclear) {
    focus.confirm.clear();
    return;
  }
  const auto view = nuclear_view(world, selection, focus);
  gsg::ui::set_topic_card(hud, view);
  if (view.country) set_country_swatch(hud, hud.topic_card.swatch, world, focus.target);
}

bool click_nuclear(gsg::ui::PlayHud& hud, gsg::WorldState& world, NuclearFocus& focus,
                   gsg::ui::WidgetId id) {
  if (hud.topic != gsg::ui::DiploTopic::Nuclear) return false;
  const auto at = gsg::ui::topic_action_for_button(hud, id);
  if (!at || *at >= focus.orders.size()) return false;
  const std::string me = world.player_country();
  const Order order = focus.orders[*at];
  gsg::NuclearResult result;
  if (order == Order::Strike && focus.confirm != focus.target) {
    focus.confirm = focus.target;
    result.message = "Click again to launch. This cannot be undone";
  } else {
    focus.confirm.clear();
    switch (order) {
      case Order::Start: result = gsg::start_program(world, me); break;
      case Order::Stop: result = gsg::stop_program(world, me); break;
      case Order::BuildUp: result = gsg::set_posture(world, me, NuclearPosture::BuildUp); break;
      case Order::Hold: result = gsg::set_posture(world, me, NuclearPosture::Hold); break;
      case Order::Reduce: result = gsg::set_posture(world, me, NuclearPosture::Reduce); break;
      case Order::Warn: result = gsg::issue_warning(world, me, focus.target); break;
      case Order::Strike: result = gsg::launch_strike(world, me, focus.target); break;
    }
  }
  focus.reply = result.message;
  focus.reply_to = focus.target;
  focus.reply_day = world.forces().day();
  return true;
}

bool refresh_nuclear_notice(gsg::ui::PlayHud& hud, const gsg::WorldState& world) {
  const auto& me = world.player_country();
  if (me.empty()) return false;
  const auto day = world.forces().day();
  const auto& all = world.nuclear().events;
  // The worst of the last month, the newest of its kind.
  const auto weight = [&](const gsg::NuclearEvent& e) {
    return e.kind == NuclearEventKind::Struck || e.kind == NuclearEventKind::Answered ? 2
           : e.country == me || e.target == me                                        ? 1
                                                                                      : 0;
  };
  const gsg::NuclearEvent* pick = nullptr;
  for (const auto& e : all) {
    if (day > e.day + k_notice_days) continue;
    if (!pick || weight(e) >= weight(*pick)) pick = &e;
  }
  if (!pick) return false;
  gsg::ui::set_notice(hud, gsg::nuclear_event_text(world, *pick, me), event_tone(*pick, me));
  return true;
}

} // namespace gsg::game
