// The player's answers to a crisis, and how a crisis ends (crisis.hpp, D-045).
#include "gsg/sim/crisis.hpp"

#include "gsg/sim/assessment.hpp"
#include "gsg/sim/settlement.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace gsg {

namespace {

using CP = CrisisParams;
using FP = ForcesParams;

[[nodiscard]] double clamp01(double v) noexcept { return std::clamp(v, 0.0, 1.0); }

[[nodiscard]] std::string name_of(const WorldState& world, std::string_view id) {
  const auto* c = world.find_country(id);
  return c && !c->name.empty() ? c->name : std::string(id);
}

[[nodiscard]] double base_war_chance(WarReason reason) noexcept {
  return reason == WarReason::ReclaimBreakaway ? FP::k_crisis_war_chance_reclaim
                                               : FP::k_crisis_war_chance;
}

/// Seeded roll in [0, 1), the same on every platform and after a load.
[[nodiscard]] double crisis_roll(const Crisis& c, std::uint64_t day) noexcept {
  std::uint64_t h = 1469598103934665603ULL ^ (day * 0x9E3779B97F4A7C15ULL);
  const auto eat = [&](std::string_view s) {
    for (const char ch : s) {
      h ^= static_cast<unsigned char>(ch);
      h *= 1099511628211ULL;
    }
    h ^= 0xFF;
    h *= 1099511628211ULL;
  };
  eat(c.aggressor);
  eat(c.target);
  h = (h ^ (h >> 30)) * 0xBF58476D1CE4E5B9ULL;
  h = (h ^ (h >> 27)) * 0x94D049BB133111EBULL;
  h ^= h >> 31;
  return static_cast<double>(h >> 11) * (1.0 / 9007199254740992.0);
}

/// The aggressor's army against what it takes to hold it off, given what
/// `crisis` says about who has mobilised or stands behind the target. `crisis`
/// may be a "what if" copy, so this does not read the world's own list.
struct Balance {
  double own{0.0};
  double needed{0.0};
  bool deterred{true};
};

[[nodiscard]] Balance balance_of(const WorldState& world, const Crisis& crisis) {
  Balance b;
  const auto* a = world.find_country(crisis.aggressor);
  const auto* t = world.find_country(crisis.target);
  if (!a || !t) return b;
  b.own = std::max(0.0, a->army_strength);
  const bool posture = crisis.stood_firm || !crisis.guarantor.empty();
  if (crisis.reason == WarReason::ReclaimBreakaway && !posture) {
    // A former owner only asks whether its army is the larger one.
    b.needed = std::max(0.0, t->army_strength);
    b.deterred = !(b.own > b.needed);
    return b;
  }
  const WarReadiness r = war_readiness(world, *a, *t, &crisis);
  if (crisis.reason == WarReason::ReclaimBreakaway) {
    b.needed = r.defence;
    b.deterred = !(b.own > b.needed);
    return b;
  }
  b.needed = r.ratio_needed * r.defence;
  b.deterred = r.deterred;
  return b;
}

/// `relation_gain` is goodwill the move under review would add.
[[nodiscard]] bool reason_holds(const WorldState& world, const Crisis& c, double relation_gain,
                                bool deterred) {
  const auto* a = world.find_country(c.aggressor);
  const auto* t = world.find_country(c.target);
  if (!a || !t || deterred || world.allied(c.aggressor, c.target)) return false;
  switch (c.reason) {
    case WarReason::ReclaimBreakaway:
      return t->seceded_from == a->id;
    case WarReason::BorderHostility:
      return world.relation_between(a->id, t->id) + relation_gain <=
             EconomyParams::k_relation_hostile_threshold;
    case WarReason::Opportunism:
      if (country_personality(*a) != GovernmentPersonality::militarist) return false;
      // Open hostility is a border quarrel, a grievance of its own.
      if (world.relation_between(a->id, t->id) + relation_gain <=
          EconomyParams::k_relation_hostile_threshold) {
        return false;
      }
      return t->approval < FP::k_ai_war_turmoil_approval ||
             std::any_of(world.regions().begin(), world.regions().end(), [&](const RegionState& r) {
               return r.country == t->id && r.rebelling;
             });
    case WarReason::DefendAlly:
      return true;
  }
  return false;
}

[[nodiscard]] CrisisOutlook outlook_if(const WorldState& world, const Crisis& c,
                                       double relation_gain) {
  CrisisOutlook o;
  const std::uint64_t day = world.forces().day();
  const Balance b = balance_of(world, c);
  o.deterred = b.deterred;
  o.defence = b.own > 0.0 ? b.needed / b.own : 1.0;
  o.reason_holds = reason_holds(world, c, relation_gain, b.deterred);
  o.days_left = c.day_ends > day ? c.day_ends - day : 0;
  const auto* a = world.find_country(c.aggressor);
  o.can_fight = a && ai_can_declare_war(world, *a, std::max(day, c.day_ends));

  // The aggressor weighs the matter once a month until the deadline.
  double g = c.grievance;
  const std::uint64_t reviews = (o.days_left + FP::k_ai_period_days - 1) / FP::k_ai_period_days;
  for (std::uint64_t i = 0; i < reviews && g > 0.0; ++i) {
    g += o.reason_holds ? FP::k_grievance_step : -FP::k_grievance_relief;
    g = std::clamp(g, 0.0, FP::k_grievance_max);
  }
  o.grievance_end = g;
  if (o.can_fight && g >= FP::k_crisis_threshold) {
    const double span = std::max(1e-9, CP::k_full_grievance - FP::k_crisis_threshold);
    const double scale = std::clamp((g - FP::k_crisis_threshold) / span, 0.0, CP::k_war_scale_max);
    o.war_chance = clamp01(base_war_chance(c.reason) * scale);
  }
  return o;
}

/// Chance they attack when told to put up or shut up.
[[nodiscard]] double bluff_war_chance(const WorldState& world, const Crisis& c) {
  const auto* a = world.find_country(c.aggressor);
  const Balance b = balance_of(world, c);
  if (!a || b.deterred || !ai_can_declare_war(world, *a, world.forces().day())) return 0.0;
  const double edge = b.needed > 0.0 ? b.own / b.needed : 1e9;
  return std::min(CP::k_bluff_max,
                  base_war_chance(c.reason) + CP::k_bluff_pressure * std::max(0.0, edge - 1.0));
}

/// What one round of talks takes off the grievance.
[[nodiscard]] double talks_relief(const WorldState& world, std::string_view speaker,
                                  const Crisis& c) {
  const auto* s = world.find_country(speaker);
  const auto* a = world.find_country(c.aggressor);
  if (!s || !a) return 0.0;
  const double trust = s->inertia.seeded ? clamp01(s->inertia.institutional_trust) : 0.0;
  double relief = CP::k_talks_base + CP::k_talks_trust * trust;
  if (c.reason == WarReason::ReclaimBreakaway ||
      country_personality(*a) == GovernmentPersonality::militarist) {
    relief *= CP::k_talks_stubborn;
  }
  return speaker == c.target ? relief : relief * CP::k_mediate_share;
}

[[nodiscard]] double gdp_cost(const WorldState& world, std::string_view country, double share) {
  return share * std::max(0.0, world.national_gdp(country));
}

/// What a deal takes off the grievance: its size against the receiver's own
/// economy, so a small country cannot simply buy off a giant.
[[nodiscard]] double deal_relief(const WorldState& world, const Crisis& c) {
  const double paid = world.convert_treasury(c.target, c.aggressor,
                                             gdp_cost(world, c.target, CP::k_deal_gdp_share));
  const double gdp = world.national_gdp(c.aggressor);
  const double full = CP::k_deal_full_share * gdp;
  return CP::k_deal_relief * (full > 0.0 ? std::clamp(paid / full, CP::k_deal_floor, 1.0) : 1.0);
}

[[nodiscard]] Crisis* crisis_ptr(WorldState& world, std::uint32_t id) {
  auto& all = world.forces().crises();
  const auto it = std::find_if(all.begin(), all.end(), [&](const Crisis& c) { return c.id == id; });
  return it == all.end() ? nullptr : &*it;
}

/// Move the grievance behind a crisis, in the list the AI turn reads as well.
void shift_grievance(WorldState& world, Crisis& c, double delta) {
  c.grievance = std::clamp(c.grievance + delta, 0.0, FP::k_grievance_max);
  auto& all = world.forces().grievances();
  for (auto& g : all) {
    if (g.aggressor == c.aggressor && g.target == c.target && g.reason == c.reason) {
      g.value = c.grievance;
    }
  }
  std::erase_if(all, [](const Grievance& g) { return !(g.value > 0.0); });
}

void warm(WorldState& world, std::string_view a, std::string_view b, double gain) {
  (void)world.set_relation(a, b, world.relation_between(a, b) + gain);
}

/// How much a government favours each answer to a threat against it.
struct AnswerLiking {
  double talks{1.0};
  double deal{0.0};
  double firm{1.0};
  double bluff{0.0};

  [[nodiscard]] double of(CrisisMove move) const {
    switch (move) {
      case CrisisMove::Talks: return talks;
      case CrisisMove::Deal: return deal;
      case CrisisMove::StandFirm: return firm;
      case CrisisMove::CallBluff: return bluff;
      case CrisisMove::Mediate:
      case CrisisMove::Guarantee: break;
    }
    return 0.0;
  }
};

[[nodiscard]] AnswerLiking answer_liking(GovernmentPersonality p) {
  switch (p) {
    // Trade matters more than pride.
    case GovernmentPersonality::growth: return {1.0, 0.9, 0.8, 0.0};
    // Talk is cheap; money and mobilising are not.
    case GovernmentPersonality::austerity: return {1.2, 0.3, 0.6, 0.0};
    // Paying up looks weak at home.
    case GovernmentPersonality::populist: return {0.7, 0.1, 1.2, 0.3};
    case GovernmentPersonality::militarist: return {0.4, 0.0, 1.5, 0.7};
  }
  return {};
}

} // namespace

bool ai_can_declare_war(const WorldState& world, const CountryState& country, std::uint64_t day) {
  if (day < FP::k_ai_war_grace_days) return false;
  for (const auto& d : world.forces().war_declarations()) {
    if (d.aggressor == country.id && day < d.day + FP::k_ai_war_cooldown_days) return false;
  }
  const auto& regions = world.regions();
  const auto cap = std::find_if(regions.begin(), regions.end(), [&](const RegionState& r) {
    return r.id == country.capital_region;
  });
  if (cap == regions.end() || cap->country != country.id || cap->rebelling) return false;
  int ready = 0;
  for (const auto& c : world.forces().companies()) {
    if (c.owner == country.id && c.engagement == 0 && c.training_days == 0) ++ready;
  }
  return ready >= FP::k_ai_war_min_companies;
}

bool crisis_reason_holds(const WorldState& world, const Crisis& crisis) {
  return reason_holds(world, crisis, 0.0, balance_of(world, crisis).deterred);
}

CrisisOutlook crisis_outlook(const WorldState& world, const Crisis& crisis) {
  return outlook_if(world, crisis, 0.0);
}

const Crisis* find_crisis(const WorldState& world, std::uint32_t id) noexcept {
  for (const auto& c : world.forces().crises()) {
    if (c.id == id) return &c;
  }
  return nullptr;
}

const Crisis* crisis_against(const WorldState& world, std::string_view country) {
  const Crisis* best = nullptr;
  double worst = -1.0;
  if (country.empty()) return nullptr;
  for (const auto& c : world.forces().crises()) {
    if (c.target != country) continue;
    const double chance = crisis_outlook(world, c).war_chance;
    if (chance > worst) {
      worst = chance;
      best = &c;
    }
  }
  return best;
}

bool in_respite(const WorldState& world, std::string_view aggressor,
                std::string_view target) noexcept {
  if (truce_between(world, aggressor, target) > 0) return true;
  const auto& all = world.forces().crisis_outcomes();
  return std::any_of(all.begin(), all.end(), [&](const CrisisOutcome& o) {
    return o.aggressor == aggressor && o.target == target &&
           world.forces().day() < o.respite_until;
  });
}

std::vector<CrisisOption> crisis_options(const WorldState& world, std::string_view actor,
                                         const Crisis& crisis) {
  std::vector<CrisisOption> out;
  const auto* me = world.find_country(actor);
  if (!me || !world.find_country(crisis.aggressor) || !world.find_country(crisis.target) ||
      actor == crisis.aggressor) {
    return out;
  }
  const auto add = [&](CrisisMove move, double capital, double money, std::string why_not) {
    CrisisOption o;
    o.move = move;
    o.capital = capital;
    o.money = money;
    if (why_not.empty() && me->government.political_capital < capital) {
      why_not = "Not enough political capital";
    }
    if (why_not.empty() && me->treasury < money) why_not = "Your treasury is too low";
    o.available = why_not.empty();
    o.why_not = std::move(why_not);
    return o;
  };
  const std::uint64_t day = world.forces().day();
  std::string wait;
  if (crisis.talks_day > 0 && day < crisis.talks_day + CP::k_talks_wait_days) {
    const auto left = crisis.talks_day + CP::k_talks_wait_days - day;
    wait = "Next round in " + std::to_string(left) + (left == 1 ? " day" : " days");
  }
  const auto after_talks = [&](double relation_gain) {
    Crisis then = crisis;
    then.grievance = std::max(0.0, then.grievance - talks_relief(world, actor, crisis));
    return outlook_if(world, then, relation_gain).war_chance;
  };

  if (actor != crisis.target) {
    std::string fighting;
    if (world.at_war(actor, crisis.aggressor)) {
      fighting = "You are at war with " + name_of(world, crisis.aggressor);
    } else if (world.at_war(actor, crisis.target)) {
      fighting = "You are at war with " + name_of(world, crisis.target);
    }
    std::string mediate_no = fighting;
    if (mediate_no.empty() && world.relation_between(actor, crisis.aggressor) <=
                                  EconomyParams::k_relation_hostile_threshold) {
      mediate_no = "They will not listen to you";
    }
    if (mediate_no.empty()) mediate_no = wait;
    CrisisOption mediate = add(CrisisMove::Mediate, CP::k_talks_capital, 0.0, mediate_no);
    mediate.war_chance = after_talks(CP::k_talks_relation);
    out.push_back(std::move(mediate));

    std::string back_no = fighting;
    if (crisis.guarantor == actor) {
      back_no = "You stand behind them";
    } else if (back_no.empty() && !crisis.guarantor.empty()) {
      back_no = name_of(world, crisis.guarantor) + " backs them already";
    } else if (back_no.empty() && world.allied(actor, crisis.aggressor)) {
      back_no = name_of(world, crisis.aggressor) + " is your ally";
    }
    CrisisOption back = add(CrisisMove::Guarantee, CP::k_guarantee_capital, 0.0, back_no);
    Crisis then = crisis;
    if (then.guarantor.empty()) then.guarantor = std::string(actor);
    back.war_chance = outlook_if(world, then, 0.0).war_chance;
    out.push_back(std::move(back));
    return out;
  }

  CrisisOption talks = add(CrisisMove::Talks, CP::k_talks_capital, 0.0, wait);
  talks.war_chance = after_talks(CP::k_talks_relation);
  out.push_back(std::move(talks));

  CrisisOption deal = add(CrisisMove::Deal, 0.0, gdp_cost(world, actor, CP::k_deal_gdp_share),
                          crisis.deal_relief > 0.0 ? "They took your money already" : "");
  {
    Crisis then = crisis;
    then.grievance = std::max(0.0, then.grievance - deal_relief(world, crisis));
    deal.war_chance = outlook_if(world, then, CP::k_deal_relation).war_chance;
  }
  out.push_back(std::move(deal));

  CrisisOption firm = add(CrisisMove::StandFirm, CP::k_firm_capital,
                          gdp_cost(world, actor, CP::k_firm_gdp_share),
                          crisis.stood_firm ? "Your army is mobilised" : "");
  {
    Crisis then = crisis;
    if (!then.stood_firm) {
      then.stood_firm = true;
      if (!balance_of(world, then).deterred) then.grievance += CP::k_firm_provocation;
    }
    firm.war_chance = outlook_if(world, then, 0.0).war_chance;
  }
  out.push_back(std::move(firm));

  CrisisOption bluff = add(CrisisMove::CallBluff, 0.0, 0.0, "");
  bluff.war_chance = bluff_war_chance(world, crisis);
  out.push_back(std::move(bluff));
  return out;
}

CrisisEnd peaceful_end(const WorldState& world, const Crisis& crisis) {
  if (crisis.grievance >= FP::k_crisis_threshold) return CrisisEnd::Passed;
  const bool posture = crisis.stood_firm || !crisis.guarantor.empty();
  if (balance_of(world, crisis).deterred &&
      (posture || !(crisis.talks_relief + crisis.deal_relief > 0.0))) {
    return CrisisEnd::Deterred;
  }
  if (crisis.talks_relief > 0.0 && crisis.talks_relief >= crisis.deal_relief) {
    return CrisisEnd::Talks;
  }
  if (crisis.deal_relief > 0.0) return CrisisEnd::Deal;
  return CrisisEnd::CauseGone;
}

void close_crisis(WorldState& world, std::uint32_t id, CrisisEnd how) {
  auto& f = world.forces();
  const auto* open = find_crisis(world, id);
  if (!open) return;
  const Crisis c = *open;
  const std::uint64_t day = f.day();
  const bool answered = c.talks_relief > 0.0 || c.deal_relief > 0.0 || c.stood_firm ||
                        !c.guarantor.empty() || how == CrisisEnd::BluffCalled;

  CrisisOutcome o;
  o.day = day;
  o.aggressor = c.aggressor;
  o.target = c.target;
  o.reason = c.reason;
  o.how = how;
  o.guarantor = c.guarantor;
  // Only an answer buys lasting quiet.
  if (answered) {
    switch (how) {
      case CrisisEnd::BluffCalled: o.respite_until = day + CP::k_respite_bluff_days; break;
      case CrisisEnd::Deterred: o.respite_until = day + CP::k_respite_deterred_days; break;
      case CrisisEnd::Talks:
      case CrisisEnd::Passed:
      case CrisisEnd::CauseGone: o.respite_until = day + CP::k_respite_talks_days; break;
      case CrisisEnd::Deal:
      case CrisisEnd::War:
      case CrisisEnd::TargetStruck: break;
    }
  }
  std::erase_if(f.grievances(), [&](const Grievance& g) {
    return g.aggressor == c.aggressor && g.target == c.target && g.reason == c.reason;
  });
  // Paying teaches them that threats pay.
  if (how == CrisisEnd::Deal && CP::k_deal_memory > 0.0) {
    f.grievances().push_back({c.aggressor, c.target, c.reason, CP::k_deal_memory});
  }
  std::erase_if(f.crises(), [&](const Crisis& x) { return x.id == id; });

  auto& news = f.crisis_outcomes();
  news.push_back(std::move(o));
  if (news.size() > CP::k_outcome_keep) {
    // Drop the oldest one that no longer holds anyone back.
    const auto old = std::find_if(news.begin(), news.end(), [&](const CrisisOutcome& x) {
      return x.respite_until <= day;
    });
    news.erase(old == news.end() ? news.begin() : old);
  }

  if (how == CrisisEnd::War && !c.guarantor.empty() && !world.at_war(c.guarantor, c.target) &&
      declare_war(world, c.guarantor, c.aggressor)) {
    f.war_goals().back().reason = WarReason::DefendAlly;
  }
}

CrisisResult perform_crisis_move(WorldState& world, std::string_view actor,
                                 std::uint32_t crisis_id, CrisisMove move) {
  CrisisResult res;
  Crisis* c = crisis_ptr(world, crisis_id);
  if (!c) {
    res.message = "The crisis is over";
    return res;
  }
  const auto options = crisis_options(world, actor, *c);
  const auto it = std::find_if(options.begin(), options.end(),
                               [&](const CrisisOption& o) { return o.move == move; });
  if (it == options.end() || !it->available) {
    res.message = it == options.end() ? "Not possible right now" : it->why_not;
    return res;
  }
  auto* me = world.find_country(actor);
  const std::string them = name_of(world, c->aggressor);
  const std::string target = name_of(world, c->target);
  const std::uint64_t day = world.forces().day();
  me->government.political_capital -= it->capital;
  me->treasury -= it->money;
  res.done = true;
  switch (move) {
    case CrisisMove::Talks:
    case CrisisMove::Mediate: {
      const double relief = talks_relief(world, actor, *c);
      c->talks_day = std::max<std::uint64_t>(day, 1);
      c->talks_relief += relief;
      shift_grievance(world, *c, -relief);
      warm(world, c->aggressor, c->target, CP::k_talks_relation);
      res.message = move == CrisisMove::Talks ? "Talks with " + them + " eased the tension"
                                              : "You brought both sides to the table";
      break;
    }
    case CrisisMove::Deal: {
      const double relief = deal_relief(world, *c);
      auto* a = world.find_country(c->aggressor);
      const double received = world.convert_treasury(actor, c->aggressor, it->money);
      a->treasury += received;
      me->last_aid_sent += it->money;
      a->last_aid_received += received;
      me->approval = clamp01(me->approval - CP::k_deal_approval);
      c->deal_relief += relief;
      shift_grievance(world, *c, -relief);
      warm(world, c->aggressor, c->target, CP::k_deal_relation);
      res.message = them + " took the deal. Your people did not like it";
      break;
    }
    case CrisisMove::StandFirm:
      c->stood_firm = true;
      if (balance_of(world, *c).deterred) {
        res.message = "Your army is ready. " + them + " is having second thoughts";
      } else {
        shift_grievance(world, *c, CP::k_firm_provocation);
        res.message = "Your army is ready, but " + them + " is not impressed";
      }
      break;
    case CrisisMove::Guarantee:
      c->guarantor = me->id;
      warm(world, actor, c->target, CP::k_guarantee_relation);
      res.message = "You will fight beside " + target + " if " + them + " attacks";
      break;
    case CrisisMove::CallBluff: {
      const WarDeclaration d{day, c->aggressor, c->target, c->reason};
      if (crisis_roll(*c, day) < it->war_chance && ai_declare_war(world, d)) {
        close_crisis(world, crisis_id, CrisisEnd::War);
        res.message = them + " was not bluffing. You are at war";
        break;
      }
      close_crisis(world, crisis_id, CrisisEnd::BluffCalled);
      // Nobody cheers for facing down an army that could not attack.
      if (it->war_chance > 0.0) me->approval = clamp01(me->approval + CP::k_bluff_approval);
      res.message = them + " was bluffing and backed down";
      break;
    }
  }
  return res;
}

std::optional<CrisisMove> ai_crisis_answer(const WorldState& world, const CountryState& actor,
                                           const Crisis& crisis) {
  if (world.at_war(actor.id, crisis.aggressor)) return std::nullopt;
  const double now = crisis_outlook(world, crisis).war_chance;
  if (now < CP::k_ai_answer_fear) return std::nullopt;
  const auto options = crisis_options(world, actor.id, crisis);

  if (actor.id != crisis.target) {
    // An ally steps in when that alone stops the attack, not to join a war.
    if (!world.allied(actor.id, crisis.target)) return std::nullopt;
    for (const auto& o : options) {
      if (o.move == CrisisMove::Guarantee && o.available && o.war_chance <= 0.0) return o.move;
    }
    return std::nullopt;
  }

  // One answer a crisis: a government commits to a course.
  if (crisis.stood_firm || crisis.talks_relief > 0.0 || crisis.deal_relief > 0.0) {
    return std::nullopt;
  }
  const auto liking = answer_liking(country_personality(actor));
  std::optional<CrisisMove> best;
  double best_gain = CP::k_ai_answer_gain;
  for (const auto& o : options) {
    if (!o.available) continue;
    const double gain = (now - o.war_chance) * liking.of(o.move);
    if (gain > best_gain) {
      best_gain = gain;
      best = o.move;
    }
  }
  return best;
}

void ai_answer_crises(WorldState& world, std::string_view country) {
  std::vector<std::uint32_t> ids; // a move can close the crisis
  for (const auto& c : world.forces().crises()) {
    if (c.aggressor != country) ids.push_back(c.id);
  }
  for (const auto id : ids) {
    const auto* actor = world.find_country(country);
    const auto* c = find_crisis(world, id);
    if (!actor || !c) continue;
    if (const auto move = ai_crisis_answer(world, *actor, *c)) {
      (void)perform_crisis_move(world, country, id, *move);
    }
  }
}

std::string crisis_outcome_text(const WorldState& world, const CrisisOutcome& o,
                                std::string_view viewer) {
  const bool me = !viewer.empty() && o.target == viewer;
  const std::string a = name_of(world, o.aggressor);
  const std::string t = me ? "you" : name_of(world, o.target);
  const std::string whose = a + (a.ends_with('s') ? "'" : "'s");
  switch (o.how) {
    case CrisisEnd::War: return a + " attacked " + t;
    case CrisisEnd::Passed: return a + " did not dare attack " + t;
    case CrisisEnd::CauseGone: return a + " let its quarrel with " + t + " go";
    case CrisisEnd::Deterred:
      return a + " backed down: " + t + (me ? " are" : " is") + " too well defended";
    case CrisisEnd::Talks:
      return me ? "You talked " + a + " down" : a + " and " + t + " talked it out";
    case CrisisEnd::Deal: return a + " took the money and left " + t + " alone";
    case CrisisEnd::BluffCalled: return (me ? std::string("You") : t) + " called " + whose + " bluff";
    case CrisisEnd::TargetStruck: return (me ? std::string("You") : t) + " attacked " + a + " first";
  }
  return {};
}

} // namespace gsg
