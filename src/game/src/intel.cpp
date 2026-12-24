#include "gsg/game/intel.hpp"

#include "gsg/game/policy.hpp"
#include "gsg/sim/forces.hpp"

#include <algorithm>
#include <cstddef>
#include <utility>

namespace gsg::game {

namespace {

using gsg::EspionageParams;
using gsg::SpyEvent;
using gsg::SpyOp;
using gsg::text::Icon;
using gsg::ui::TextStyle;
using gsg::ui::Trend;
using View = gsg::ui::TopicCardView;

/// Three seconds at month speed.
constexpr std::uint64_t k_reply_days = 90;
constexpr std::uint64_t k_notice_days = 30;
constexpr std::uint64_t k_news_days = 365;
constexpr std::size_t k_news_lines = 3;

[[nodiscard]] std::string name_of(const gsg::WorldState& world, const std::string& id) {
  const auto* c = world.find_country(id);
  return c ? display_or_id(c->name, c->id) : id;
}

[[nodiscard]] std::string days_text(std::uint64_t days) {
  return std::to_string(days) + (days == 1 ? " day" : " days");
}

/// What the next level of reach opens, or nothing at the top.
struct Step {
  double at = -1.0;
  const char* what = "";
};

[[nodiscard]] Step next_step(double reach) {
  if (reach < EspionageParams::k_reach_warn) return {EspionageParams::k_reach_warn, "early warning"};
  if (reach < EspionageParams::k_reach_steal) return {EspionageParams::k_reach_steal, "stealing secrets"};
  if (reach < EspionageParams::k_reach_damage) return {EspionageParams::k_reach_damage, "sabotage"};
  return {};
}

/// "Sabotage industry, 40 days left", or how the network is doing.
[[nodiscard]] std::string network_note(const gsg::WorldState& world, const gsg::SpyNetwork& n) {
  if (!n.active) return "Fading";
  if (n.op != SpyOp::None) {
    const auto day = world.forces().day();
    return std::string(gsg::spy_op_name(n.op)) + ", " +
           days_text(n.op_ends > day ? n.op_ends - day : 0) + " left";
  }
  const Step next = next_step(n.reach);
  return next.at > 0.0 ? "Next: " + std::string(next.what) : "Can do anything you ask";
}

[[nodiscard]] TextStyle report_tone(const gsg::SpyReport& r, const std::string& me) {
  if (r.owner == me) {
    return r.traced || r.event == SpyEvent::NetworkFound ? TextStyle::Bad
           : r.event == SpyEvent::Failed                 ? TextStyle::Warning
                                                         : TextStyle::Good;
  }
  return r.event == SpyEvent::Worked ? TextStyle::Bad : TextStyle::Good;
}

[[nodiscard]] Icon report_icon(const gsg::SpyReport& r) {
  switch (r.event) {
    case SpyEvent::BecameMaster: return Icon::TrendingUp;
    case SpyEvent::Worked: return r.op == SpyOp::StirUnrest ? Icon::Flame : Icon::Target;
    default: return Icon::AlertTriangle;
  }
}

/// The latest news about the player, newest first, about `with` when given.
void add_news(View& view, const gsg::WorldState& world, const std::string& me,
              const std::string& with, std::size_t limit) {
  const auto day = world.forces().day();
  const auto& all = world.espionage().reports;
  std::size_t added = 0;
  for (auto it = all.rbegin(); it != all.rend() && added < limit; ++it) {
    if (day > it->day + k_news_days) break;
    if (!with.empty()) {
      // Never name an unknown attacker by listing it under its country.
      const bool ours = it->owner == me && it->target == with;
      const bool theirs = it->owner == with && it->target == me &&
                          (it->traced || it->event == SpyEvent::NetworkFound);
      if (!ours && !theirs) continue;
    }
    const std::string text = gsg::spy_report_text(world, *it, me);
    if (text.empty()) continue;
    view.lines.push_back({report_icon(*it), text, report_tone(*it, me)});
    ++added;
  }
}

/// The player's own service: how good it is, how well it guards home, and
/// every network it runs.
[[nodiscard]] View overview(const gsg::WorldState& world, const std::string& me) {
  View view;
  view.title = "Intelligence";
  view.icon = Icon::Target;
  const double skill = gsg::spy_skill(world, me);
  const bool master = gsg::master_service(world, me);
  gsg::ui::MeterView service;
  service.level = skill;
  service.value = format_percent(skill);
  service.mark = master ? -1.0 : EspionageParams::k_master_up;
  service.note = master ? "Master service: caught half as often" : "Next: master service";
  service.note_tone = master ? TextStyle::Good : TextStyle::Muted;
  service.trend = gsg::running_networks(world, me) > 0 ? Trend::UpGood : Trend::None;
  view.meters.push_back({"Skill", service});
  const double guard = gsg::spy_guard(world, me);
  gsg::ui::MeterView home;
  home.level = guard;
  home.value = format_percent(guard);
  home.note = "Policing and trust raise it";
  home.tone = tone_low_bad(guard, 0.35, 0.2);
  view.meters.push_back({"Guard at home", home});

  const int running = gsg::running_networks(world, me);
  const int slots = gsg::max_networks(world, me);
  view.lines.push_back({Icon::Users,
                        running == 0 ? "No spy networks yet, room for " + std::to_string(slots)
                                     : std::to_string(running) + " of " + std::to_string(slots) +
                                           " spy networks in use",
                        TextStyle::Body});
  std::vector<const gsg::SpyNetwork*> mine;
  for (const auto& n : world.espionage().networks) {
    if (n.owner == me) mine.push_back(&n);
  }
  std::stable_sort(mine.begin(), mine.end(),
                   [](const auto* a, const auto* b) { return a->reach > b->reach; });
  for (const auto* n : mine) {
    if (view.meters.size() >= gsg::ui::k_topic_meters) break;
    gsg::ui::MeterView m;
    m.level = n->reach;
    m.value = format_percent(n->reach);
    m.mark = n->active ? next_step(n->reach).at : -1.0;
    m.note = network_note(world, *n);
    m.tone = n->active ? TextStyle::Body : TextStyle::Muted;
    view.meters.push_back({name_of(world, n->target), m});
  }
  add_news(view, world, me, {}, k_news_lines);
  view.lines.push_back({Icon::Flag, "Click a country on the map to spy on it", TextStyle::Muted});
  return view;
}

/// The network in one country.
[[nodiscard]] View target_view(const gsg::WorldState& world, const gsg::CountryState& me,
                               const std::string& target, IntelFocus& focus) {
  View view;
  view.country = true;
  view.title = name_of(world, target);
  const auto* n = gsg::find_network(world, me.id, target);
  const double reach = n ? n->reach : 0.0;
  const double ceiling = gsg::reach_ceiling(world, me.id, target);
  const double guard = gsg::spy_guard(world, target);
  const auto money = [&](double units) { return format_money(treasury_musd(world, me, units)); };
  const auto day = world.forces().day();

  gsg::ui::MeterView ours;
  ours.level = reach;
  ours.value = format_percent(reach);
  if (n) {
    const Step next = next_step(reach);
    ours.mark = next.at;
    ours.note = n->active && next.at > 0.0
                    ? "Next: " + std::string(next.what) + " at " + format_percent(next.at)
                    : network_note(world, *n);
    if (n->active && next.at > ceiling) ours.note = "Their guard keeps you below " + format_percent(ceiling);
    ours.trend = !n->active             ? Trend::DownBad
                 : ceiling > reach + 0.01 ? Trend::UpGood
                                          : Trend::None;
  } else {
    ours.note = "You could reach " + format_percent(ceiling);
  }
  view.meters.push_back({"Your reach", ours});
  gsg::ui::MeterView theirs;
  theirs.level = guard;
  theirs.value = format_percent(guard);
  theirs.note = guard >= 0.6 ? "Hard to spy on" : guard <= 0.35 ? "Easy to spy on" : "";
  view.meters.push_back({"Their guard", theirs});

  const auto seen = gsg::spy_insight(world, me.id, target);
  if (seen.sees) {
    const auto& crises = world.forces().crises();
    const bool open = std::any_of(crises.begin(), crises.end(), [&](const gsg::Crisis& c) {
      return c.aggressor == target && c.target == me.id;
    });
    if (open) {
      view.lines.push_back({Icon::AlertTriangle, "They are threatening you openly", TextStyle::Bad});
    } else if (seen.case_against > 0.0) {
      view.lines.push_back({Icon::AlertTriangle,
                            "They are preparing a crisis: about " + days_text(seen.days_to_crisis),
                            TextStyle::Bad});
    } else if (!world.at_war(me.id, target)) {
      view.lines.push_back({Icon::Shield, "They plan nothing against you", TextStyle::Good});
    }
    view.lines.push_back({Icon::Users,
                          seen.spies_on_us ? "They have spies in your country"
                                           : "They have no spies in your country",
                          seen.spies_on_us ? TextStyle::Warning : TextStyle::Body});
  } else {
    view.lines.push_back({Icon::Shield,
                          format_percent(EspionageParams::k_reach_warn) +
                              ": see what they plan against you",
                          TextStyle::Muted});
    if (!n) {
      view.lines.push_back({Icon::Package,
                            format_percent(EspionageParams::k_reach_steal) +
                                ": steal technology, leak war plans",
                            TextStyle::Muted});
      view.lines.push_back({Icon::Flame,
                            format_percent(EspionageParams::k_reach_damage) +
                                ": sabotage industry, stir up unrest",
                            TextStyle::Muted});
    }
  }
  if (n && n->op != SpyOp::None) {
    view.lines.push_back({Icon::Target, "At work: " + network_note(world, *n), TextStyle::Accent});
  } else if (n && n->active && day < n->rest_until) {
    view.lines.push_back({Icon::Target,
                          "Your agents lie low for " + days_text(n->rest_until - day),
                          TextStyle::Muted});
  }
  add_news(view, world, me.id, target, 2);

  using Order = IntelFocus::Order;
  const auto add = [&](gsg::ui::CrisisCardView::Action a, Order order) {
    view.actions.push_back(std::move(a));
    focus.orders.push_back(order);
  };
  if (!n || !n->active) {
    const bool room = gsg::running_networks(world, me.id) < gsg::max_networks(world, me.id);
    gsg::ui::CrisisCardView::Action a;
    a.label = n ? "Rebuild the network" : "Build a spy network";
    a.enabled = room;
    a.effect = "Takes about a year";
    a.cost = room ? money(gsg::network_cost(world, me.id)) + " a year"
                  : "All your networks are in use";
    add(a, {Order::Kind::Start, SpyOp::None});
    return view;
  }
  // Agents who are busy or lying low say so once, above.
  if (n->op == SpyOp::None && day >= n->rest_until) {
    for (const auto& o : gsg::spy_options(world, me.id, target)) {
      gsg::ui::CrisisCardView::Action a;
      a.label = std::string(gsg::spy_op_name(o.op));
      a.enabled = o.available;
      if (o.available) {
        a.effect = "Works " + format_percent(o.works) + ", traced " + format_percent(o.traced);
        a.effect_tone = o.works >= 0.6 && o.traced <= 0.3 ? TextStyle::Good
                        : o.works < 0.3 || o.traced > 0.5 ? TextStyle::Bad
                                                          : TextStyle::Warning;
        a.cost = format_fixed(o.capital, 1) + " political capital, " + money(o.money);
      } else {
        a.cost = o.why_not;
      }
      add(a, {Order::Kind::Operation, o.op});
    }
  }
  gsg::ui::CrisisCardView::Action stop;
  stop.label = "Pull out";
  stop.enabled = true;
  stop.effect = "It fades over a year";
  stop.cost = "Saves " + money(gsg::network_cost(world, me.id)) + " a year";
  add(stop, {Order::Kind::Stop, SpyOp::None});
  return view;
}

} // namespace

gsg::ui::TopicCardView intel_view(const gsg::WorldState& world,
                                  const std::optional<PlaceSelection>& selection,
                                  IntelFocus& focus) {
  focus.orders.clear();
  focus.target.clear();
  const auto* me = world.find_country(world.player_country());
  if (!me) return {};
  const bool picked = selection && selection->place.found && !selection->place.iso.empty();
  const auto* target = picked ? find_sim_country(world, selection->place.iso) : nullptr;
  if (!target || target->id == me->id) return overview(world, me->id);
  focus.target = target->id;
  View view = target_view(world, *me, target->id, focus);
  if (focus.reply_to == target->id && world.forces().day() <= focus.reply_day + k_reply_days) {
    view.reply = focus.reply;
  }
  return view;
}

void refresh_intel(gsg::ui::PlayHud& hud, const gsg::WorldState& world,
                   const std::optional<PlaceSelection>& selection, IntelFocus& focus) {
  if (hud.topic != gsg::ui::DiploTopic::Intelligence) return;
  const auto view = intel_view(world, selection, focus);
  gsg::ui::set_topic_card(hud, view);
  if (view.country) set_country_swatch(hud, hud.topic_card.swatch, world, focus.target);
}

bool click_intel(gsg::ui::PlayHud& hud, gsg::WorldState& world, IntelFocus& focus,
                 gsg::ui::WidgetId id) {
  if (const auto topic = gsg::ui::topic_for_button(hud, id)) {
    gsg::ui::set_diplo_topic(hud, *topic);
    return true;
  }
  if (hud.topic != gsg::ui::DiploTopic::Intelligence) return false;
  const auto at = gsg::ui::topic_action_for_button(hud, id);
  if (!at || *at >= focus.orders.size() || focus.target.empty()) return false;
  const std::string me = world.player_country();
  const auto order = focus.orders[*at];
  using Kind = IntelFocus::Order::Kind;
  const auto result = order.kind == Kind::Start  ? gsg::start_network(world, me, focus.target)
                      : order.kind == Kind::Stop ? gsg::stop_network(world, me, focus.target)
                                                 : gsg::start_operation(world, me, focus.target,
                                                                        order.op);
  focus.reply = result.message;
  focus.reply_to = focus.target;
  focus.reply_day = world.forces().day();
  return true;
}

bool refresh_intel_notice(gsg::ui::PlayHud& hud, const gsg::WorldState& world) {
  const auto& me = world.player_country();
  if (me.empty()) return false;
  const auto day = world.forces().day();
  const auto& all = world.espionage().reports;
  for (auto it = all.rbegin(); it != all.rend(); ++it) {
    if (day > it->day + k_notice_days) break;
    const std::string text = gsg::spy_report_text(world, *it, me);
    if (text.empty()) continue;
    gsg::ui::set_notice(hud, text, report_tone(*it, me));
    return true;
  }
  return false;
}

} // namespace gsg::game
