#include "gsg/game/bodies.hpp"

#include "gsg/game/policy.hpp"
#include "gsg/sim/diplomacy.hpp"
#include "gsg/sim/forces.hpp"
#include "gsg/sim/reputation.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>

namespace gsg::game {

namespace {

using gsg::CouncilOutcome;
using gsg::ResolutionKind;
using gsg::Vote;
using gsg::WorldBodiesParams;
using gsg::text::Icon;
using gsg::ui::TextStyle;
using gsg::ui::Trend;
using Action = gsg::ui::CrisisCardView::Action;
using Order = BodiesFocus::Order;
using View = gsg::ui::TopicCardView;

/// Three seconds at month speed.
constexpr std::uint64_t k_reply_days = 90;
constexpr std::uint64_t k_notice_days = 30;
constexpr std::uint64_t k_news_days = 365;
/// Relations a seat is coloured at while nothing is being voted on.
constexpr double k_friendly = 0.2;
/// The weakest case worth listing on the overview.
constexpr double k_case_shown = 0.1;

[[nodiscard]] std::string name_of(const gsg::WorldState& world, std::string_view id) {
  const auto* c = world.find_country(id);
  return c ? display_or_id(c->name, c->id) : std::string(id);
}

[[nodiscard]] std::string days_text(std::uint64_t from, std::uint64_t to) {
  const auto days = to > from ? to - from : 0;
  return std::to_string(days) + (days == 1 ? " day" : " days");
}

[[nodiscard]] TextStyle vote_tone(Vote v) {
  return v == Vote::Yes ? TextStyle::Good : v == Vote::No ? TextStyle::Bad : TextStyle::Body;
}

/// The seats, coloured by vote.
void show_votes(View& view, const gsg::Tally& tally, const std::string& me) {
  view.seats_head = "Green votes for, red against. The top row can veto";
  for (const auto& b : tally.ballots) {
    view.seats.push_back({b.country == me ? "YOU" : std::string(b.country), vote_tone(b.vote)});
  }
}

/// The seats, coloured by how each gets on with the player.
void show_members(View& view, const gsg::WorldState& world, const std::string& me) {
  view.seats_head = "Green likes you, red does not. The top row can veto";
  for (const auto& s : world.bodies().seats) {
    const double r = s.country == me                ? 0.0
                     : world.allied(s.country, me) ? 1.0
                     : world.at_war(s.country, me) ? -1.0
                                                   : world.relation_between(s.country, me);
    view.seats.push_back({s.country == me ? "YOU" : s.country,
                          r >= k_friendly    ? TextStyle::Good
                          : r <= -k_friendly ? TextStyle::Bad
                                             : TextStyle::Body});
  }
}

[[nodiscard]] gsg::ui::MeterView votes_view(const gsg::WorldState& world, const gsg::Tally& tally) {
  gsg::ui::MeterView m;
  const double seats = static_cast<double>(gsg::ui::k_council_seats);
  m.level = static_cast<double>(tally.yes) / seats;
  m.mark = static_cast<double>(WorldBodiesParams::k_votes_needed) / seats;
  m.value = std::to_string(tally.yes) + ", needs " + std::to_string(WorldBodiesParams::k_votes_needed);
  if (tally.passes()) {
    m.note = "Passes";
    m.note_tone = TextStyle::Good;
  } else if (tally.yes >= WorldBodiesParams::k_votes_needed) {
    m.note = name_of(world, tally.veto) + " vetoes it";
    m.note_tone = TextStyle::Bad;
  } else {
    m.note = "Falls short";
    m.note_tone = TextStyle::Warning;
  }
  return m;
}

/// The case against a country, with what an AI member needs to bring it up.
[[nodiscard]] gsg::ui::MeterView case_view(const gsg::WorldState& world, const std::string& id) {
  gsg::ui::MeterView m;
  const auto parts = gsg::council_case_parts(world, id);
  m.level = gsg::council_case(world, id);
  m.value = parts.empty() ? "None" : format_percent(m.level);
  if (parts.empty()) {
    m.note = id == world.player_country() ? "You have done nothing wrong" : "They have done nothing wrong";
  } else {
    m.note = std::string(gsg::case_reason_text(parts.front().reason));
    m.note_tone = TextStyle::Warning;
  }
  return m;
}

[[nodiscard]] TextStyle event_tone(const gsg::CouncilEvent& e, const std::string& me) {
  switch (e.outcome) {
    case CouncilOutcome::Passed: return e.target == me ? TextStyle::Bad : TextStyle::Warning;
    case CouncilOutcome::Failed:
    case CouncilOutcome::Vetoed: return e.target == me ? TextStyle::Good : TextStyle::Body;
    case CouncilOutcome::Elected: return TextStyle::Good;
    default: return TextStyle::Warning;
  }
}

[[nodiscard]] Icon event_icon(const gsg::CouncilEvent& e) {
  return e.outcome == CouncilOutcome::Elected || e.outcome == CouncilOutcome::LostRace
             ? Icon::Flag
             : Icon::Scale;
}

void add_news(View& view, const gsg::WorldState& world, const std::string& me,
              const std::string& with, std::size_t limit) {
  const auto day = world.forces().day();
  const auto& all = world.bodies().events;
  std::size_t added = 0;
  for (auto it = all.rbegin(); it != all.rend() && added < limit; ++it) {
    if (day > it->day + k_news_days) break;
    if (!with.empty() && it->country != with && it->target != with) continue;
    view.lines.push_back({event_icon(*it), gsg::council_event_text(world, *it, me),
                          event_tone(*it, me)});
    ++added;
  }
}

/// True while the player still has to join these sanctions.
[[nodiscard]] bool must_join(const gsg::WorldState& world, const gsg::CouncilOrder& o) {
  const auto& me = world.player_country();
  return o.kind == ResolutionKind::Sanction && o.target != me && !o.defied &&
         world.forces().day() < o.day + WorldBodiesParams::k_join_days &&
         !world.sanctioning(me, o.target);
}

[[nodiscard]] gsg::ui::DecisionLine order_line(const gsg::WorldState& world,
                                               const gsg::CouncilOrder& o, bool named) {
  const auto day = world.forces().day();
  const std::string who = o.target == world.player_country() ? "you" : name_of(world, o.target);
  if (must_join(world, o)) {
    return {Icon::Scale,
            "Join UN sanctions" + (named ? " on " + who : std::string()) + " within " +
                days_text(day, o.day + WorldBodiesParams::k_join_days),
            TextStyle::Warning};
  }
  const bool ours = o.target == world.player_country();
  const std::string left = ", " + days_text(day, o.until) + " left";
  if (o.kind == ResolutionKind::Sanction) {
    return {Icon::Scale, "UN sanctions" + (named ? " on " + who : std::string()) + left,
            ours ? TextStyle::Bad : TextStyle::Body};
  }
  return {Icon::Flag, "UN mandate for war" + (named ? " on " + who : std::string()) + left,
          ours ? TextStyle::Bad : TextStyle::Good};
}

struct Builder {
  View& view;
  BodiesFocus& focus;
  void add(Action a, Order order) {
    view.actions.push_back(std::move(a));
    focus.orders.push_back(order);
  }
};

/// The vote under way: how it stands and what the player can do about it.
void show_floor(Builder& build, const gsg::WorldState& world, const gsg::CountryState& me) {
  View& view = build.view;
  const auto& r = world.bodies().floor.front();
  const auto tally = gsg::count_votes(world, r);
  view.title = gsg::resolution_text(world, r.kind, r.target, me.id);
  show_votes(view, tally, me.id);
  view.meters.push_back({"Votes for", votes_view(world, tally), false});
  view.lines.push_back({Icon::Scale,
                        (r.proposer == me.id ? "You" : name_of(world, r.proposer)) +
                            std::string(" asked for it. The vote is in ") +
                            days_text(world.forces().day(), r.day_vote),
                        r.target == me.id ? TextStyle::Bad : TextStyle::Body});
  if (gsg::council_seat(world, me.id) && r.target != me.id) {
    const bool veto = gsg::council_seat(world, me.id)->permanent;
    if (r.player != Vote::Yes) {
      build.add({"Vote for it", "You abstain unless you choose", TextStyle::Body, "Free", true, false},
                Order::VoteYes);
      if (r.player == Vote::No) view.actions.back().effect = "You are voting against";
    }
    if (r.player != Vote::No) {
      build.add({veto ? "Veto it" : "Vote against it",
                 veto ? "It cannot pass" : "One vote fewer",
                 TextStyle::Warning,
                 veto && tally.yes >= WorldBodiesParams::k_votes_needed ? "Hurts your reputation"
                                                                        : "Free",
                 true, false},
                Order::VoteNo);
    }
  }
  const double cost = gsg::lobby_cost(world, me.id);
  const bool can = me.government.political_capital >= WorldBodiesParams::k_lobby_capital &&
                   me.treasury >= cost;
  const std::string price =
      !can ? (me.treasury < cost ? "Your treasury is too low" : "Not enough political capital")
           : format_fixed(WorldBodiesParams::k_lobby_capital, 1) + " political capital, " +
                 format_money(treasury_musd(world, me, cost));
  for (const bool yes : {true, false}) {
    if ((yes && r.target == me.id) || (!yes && r.proposer == me.id)) continue;
    const std::string who = gsg::lobby_target(world, yes);
    if (who.empty()) continue;
    build.add({"Win over " + name_of(world, who), yes ? "They vote for it" : "They vote against it",
               TextStyle::Good, price, can, false},
              yes ? Order::LobbyYes : Order::LobbyNo);
  }
}

[[nodiscard]] View overview(const gsg::WorldState& world, const gsg::CountryState& me,
                            BodiesFocus& focus) {
  View view;
  view.icon = Icon::Flag;
  view.title = "UN Security Council";
  Builder build{view, focus};
  const auto& s = world.bodies();
  const auto day = world.forces().day();
  if (!s.floor.empty()) {
    show_floor(build, world, me);
  } else {
    show_members(view, world, me.id);
  }
  auto against = case_view(world, me.id);
  against.mark = WorldBodiesParams::k_ai_condemn;
  against.tone = against.level >= WorldBodiesParams::k_ai_condemn ? TextStyle::Bad : TextStyle::Body;
  view.meters.push_back({"Case against you", against, false});

  if (const auto* loan = gsg::loan_of(world, me.id)) {
    gsg::ui::MeterView m;
    const bool keeps = gsg::keeps_loan_terms(world, me.id);
    const double span = static_cast<double>(loan->until - loan->day);
    m.level = std::clamp(static_cast<double>(day - loan->day) / std::max(1.0, span), 0.0, 1.0);
    m.value = loan->broken ? "Broken" : days_text(day, loan->until) + " left";
    m.note = loan->broken ? "No new loan for years"
             : keeps      ? "You keep the terms"
                          : "Taxes 50% or more, spending 45% or less";
    m.note_tone = loan->broken || !keeps ? TextStyle::Bad : TextStyle::Good;
    m.tone = loan->broken ? TextStyle::Bad : TextStyle::Body;
    view.meters.push_back({"IMF loan", m, false});
  }

  // Who else could be brought before the council.
  if (s.floor.empty()) {
    std::vector<std::pair<double, std::string>> cases;
    for (const auto& c : world.countries()) {
      if (c.id == me.id) continue;
      if (const double strength = gsg::council_case(world, c.id); strength >= k_case_shown) {
        cases.emplace_back(-strength, c.id);
      }
    }
    std::sort(cases.begin(), cases.end());
    for (std::size_t i = 0; i < cases.size() && i < 3; ++i) {
      view.meters.push_back(
          {"Case against " + name_of(world, cases[i].second), case_view(world, cases[i].second), false});
    }
  }

  std::size_t shown = 0;
  for (const auto& o : s.orders) {
    if (shown++ == 2) break;
    view.lines.push_back(order_line(world, o, true));
  }
  const auto* seat = gsg::council_seat(world, me.id);
  const bool runs = std::find(s.campaigns.begin(), s.campaigns.end(), me.id) != s.campaigns.end();
  if (seat && !seat->permanent) {
    view.lines.push_back(
        {Icon::Flag, "You have a seat until the end of " + std::to_string(seat->until),
         TextStyle::Good});
  } else if (runs) {
    view.lines.push_back({Icon::Flag,
                          "You are running for a seat. Election in " +
                              days_text(day, gsg::next_election(world)),
                          TextStyle::Good});
  }
  add_news(view, world, me.id, {}, s.floor.empty() ? 2 : 1);

  if (!seat && !runs) {
    const std::string blocked = gsg::campaign_blocked(world, me.id);
    build.add({"Run for a seat", "Election in " + days_text(day, gsg::next_election(world)),
               TextStyle::Good,
               blocked.empty()
                   ? format_fixed(WorldBodiesParams::k_campaign_capital, 1) + " political capital"
                   : blocked,
               blocked.empty(), false},
              Order::Run);
  }
  if (!gsg::loan_of(world, me.id)) {
    const std::string blocked = gsg::loan_blocked(world, me.id);
    build.add({"Ask for an IMF loan",
               "+" + format_money(treasury_musd(world, me, gsg::loan_size(world, me.id))) +
                   " now, as debt",
               TextStyle::Good, blocked.empty() ? "Two years of budget terms" : blocked,
               blocked.empty(), false},
              Order::Loan);
  }
  return view;
}

[[nodiscard]] View target_view(const gsg::WorldState& world, const gsg::CountryState& me,
                               const std::string& target, BodiesFocus& focus) {
  View view;
  Builder build{view, focus};
  const auto& s = world.bodies();
  const bool on_floor = !s.floor.empty() && s.floor.front().target == target;
  if (on_floor) {
    show_floor(build, world, me);
  } else {
    view.title = name_of(world, target);
  }
  view.country = true;
  view.meters.push_back({"Case against them", case_view(world, target), false});
  const bool open = gsg::council_case(world, target) > 0.0;
  if (!on_floor && open) {
    struct Kind {
      ResolutionKind kind;
      Order order;
      const char* meter;
      const char* button;
      const char* effect;
    };
    constexpr Kind kinds[] = {
        {ResolutionKind::Condemn, Order::Condemn, "Condemn them", "Ask to condemn them",
         "Costs them reputation"},
        {ResolutionKind::Sanction, Order::Sanction, "Sanctions", "Ask for sanctions",
         "Most countries stop trading"},
        {ResolutionKind::Authorise, Order::Authorise, "A mandate for war", "Ask for a mandate",
         "War on them costs no reputation"},
    };
    // The seats show the hardest measure that would pass, or the easiest.
    std::optional<gsg::Tally> seats;
    const char* seats_for = "";
    for (const auto& k : kinds) {
      if (k.kind != ResolutionKind::Condemn && gsg::council_order(world, k.kind, target)) continue;
      const auto tally = gsg::forecast(world, me.id, target, k.kind);
      view.meters.push_back({k.meter, votes_view(world, tally), false});
      if (!seats || tally.passes()) {
        seats = tally;
        seats_for = k.kind == ResolutionKind::Condemn    ? "to condemn them"
                    : k.kind == ResolutionKind::Sanction ? "on sanctions"
                                                         : "on a mandate";
      }
      const std::string blocked = gsg::proposal_blocked(world, me.id, target, k.kind);
      build.add({k.button, k.effect, TextStyle::Body,
                 blocked.empty() ? format_fixed(WorldBodiesParams::k_propose_capital, 1) +
                                       " political capital"
                                 : blocked,
                 blocked.empty(), false},
                k.order);
    }
    show_votes(view, *seats, me.id);
    view.seats_head = std::string("How they would vote ") + seats_for;
  }
  const auto parts = gsg::council_case_parts(world, target);
  if (parts.size() > 1) {
    view.lines.push_back({Icon::AlertTriangle, std::string(gsg::case_reason_text(parts[1].reason)),
                          TextStyle::Body});
  }
  for (const auto& o : s.orders) {
    if (o.target != target) continue;
    view.lines.push_back(order_line(world, o, false));
    if (must_join(world, o)) {
      build.add({"Join the sanctions", "Trade with them stops", TextStyle::Body,
                 "Ignoring it hurts your reputation", true, false},
                Order::Join);
    }
  }
  if (const auto* seat = gsg::council_seat(world, target); seat && !open) {
    view.lines.push_back({Icon::Flag,
                          seat->permanent ? "Permanent seat on the council, with a veto"
                                          : "On the council until the end of " +
                                                std::to_string(seat->until),
                          TextStyle::Body});
  }
  add_news(view, world, me.id, target, 1);
  return view;
}

} // namespace

gsg::ui::TopicCardView bodies_view(const gsg::WorldState& world,
                                   const std::optional<PlaceSelection>& selection,
                                   BodiesFocus& focus) {
  focus.orders.clear();
  focus.target.clear();
  const auto* me = world.find_country(world.player_country());
  if (!me) return {};
  const bool picked = selection && selection->place.found && !selection->place.iso.empty();
  const auto* target = picked ? find_sim_country(world, selection->place.iso) : nullptr;
  if (target && target->id != me->id) focus.target = target->id;
  View view = focus.target.empty() ? overview(world, *me, focus)
                                   : target_view(world, *me, focus.target, focus);
  if (!focus.reply.empty() && focus.reply_to == focus.target &&
      world.forces().day() <= focus.reply_day + k_reply_days) {
    view.reply = focus.reply;
  }
  return view;
}

void refresh_bodies(gsg::ui::PlayHud& hud, const gsg::WorldState& world,
                    const std::optional<PlaceSelection>& selection, BodiesFocus& focus) {
  if (hud.topic != gsg::ui::DiploTopic::Bodies) return;
  const auto view = bodies_view(world, selection, focus);
  gsg::ui::set_topic_card(hud, view);
  if (view.country) set_country_swatch(hud, hud.topic_card.swatch, world, focus.target);
}

bool click_bodies(gsg::ui::PlayHud& hud, gsg::WorldState& world, BodiesFocus& focus,
                  gsg::ui::WidgetId id) {
  if (hud.topic != gsg::ui::DiploTopic::Bodies) return false;
  const auto at = gsg::ui::topic_action_for_button(hud, id);
  if (!at || *at >= focus.orders.size()) return false;
  const std::string me = world.player_country();
  const std::string target = focus.target;
  gsg::BodyResult result;
  switch (focus.orders[*at]) {
    case Order::VoteYes: result = gsg::cast_vote(world, Vote::Yes); break;
    case Order::VoteNo: result = gsg::cast_vote(world, Vote::No); break;
    case Order::LobbyYes: result = gsg::lobby(world, true); break;
    case Order::LobbyNo: result = gsg::lobby(world, false); break;
    case Order::Run: result = gsg::start_campaign(world, me); break;
    case Order::Loan: result = gsg::take_loan(world, me); break;
    case Order::Condemn:
      result = gsg::propose_resolution(world, me, target, ResolutionKind::Condemn);
      break;
    case Order::Sanction:
      result = gsg::propose_resolution(world, me, target, ResolutionKind::Sanction);
      break;
    case Order::Authorise:
      result = gsg::propose_resolution(world, me, target, ResolutionKind::Authorise);
      break;
    case Order::Join: {
      const auto done =
          gsg::perform_diplomacy(world, me, target, gsg::DiploAction::ImposeSanctions);
      result.message = done.message;
      break;
    }
  }
  focus.reply = result.message;
  focus.reply_to = target;
  focus.reply_day = world.forces().day();
  return true;
}

bool refresh_bodies_notice(gsg::ui::PlayHud& hud, const gsg::WorldState& world) {
  const auto& me = world.player_country();
  if (me.empty()) return false;
  const auto& s = world.bodies();
  const auto day = world.forces().day();
  const auto show = [&](const std::string& text, TextStyle tone) {
    gsg::ui::set_notice(hud, text, tone);
    return true;
  };
  if (!s.floor.empty() && s.floor.front().target == me) {
    return show("The UN votes in " + days_text(day, s.floor.front().day_vote) + ": " +
                    gsg::resolution_text(world, s.floor.front().kind, me, me),
                TextStyle::Bad);
  }
  if (const auto* loan = gsg::loan_of(world, me);
      loan && !loan->broken && !gsg::keeps_loan_terms(world, me)) {
    const auto grace = loan->day + WorldBodiesParams::k_loan_grace_days;
    return show("Meet the IMF's terms within " + days_text(day, std::max(grace, day + 1)),
                TextStyle::Bad);
  }
  for (const auto& o : s.orders) {
    if (must_join(world, o)) {
      const auto line = order_line(world, o, true);
      return show(line.text, line.tone);
    }
  }
  if (!s.floor.empty() && gsg::council_seat(world, me) &&
      s.floor.front().player == Vote::Abstain) {
    return show("Your vote is needed at the UN", TextStyle::Warning);
  }
  if (!s.events.empty() && day <= s.events.back().day + k_notice_days) {
    const auto& e = s.events.back();
    return show(gsg::council_event_text(world, e, me), event_tone(e, me));
  }
  return false;
}

} // namespace gsg::game
