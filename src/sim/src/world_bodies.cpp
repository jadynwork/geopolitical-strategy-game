// The UN Security Council and IMF loans (world_bodies.hpp, D-053).
#include "gsg/sim/world_bodies.hpp"

#include "gsg/sim/forces.hpp"
#include "gsg/sim/nuclear.hpp"
#include "gsg/sim/reputation.hpp"
#include "gsg/sim/world_state.hpp"
#include "world_state_detail.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace gsg {

using namespace detail;

namespace {

using WP = WorldBodiesParams;

struct GroupList {
  UnGroup group;
  std::string_view countries;  ///< separated by single spaces
};
/// Shipped as data/world/rules/council.csv, which has the sources.
constexpr std::array<GroupList, static_cast<std::size_t>(UnGroup::Count)> k_groups{{
    {UnGroup::Africa,
     "DZA AGO BEN BWA BFA BDI CPV CMR CAF TCD COM COG CIV COD DJI EGY GNQ ERI SWZ "
     "ETH GAB GMB GHA GIN GNB KEN LSO LBR LBY MDG MWI MLI MRT MUS MAR MOZ NAM NER "
     "NGA RWA STP SEN SYC SLE SOM ZAF SSD SDN TGO TUN UGA TZA ZMB ZWE"},
    {UnGroup::AsiaPacific,
     "AFG BHR BGD BTN BRN KHM CHN CYP PRK FJI IND IDN IRN IRQ JPN JOR KAZ KIR KWT "
     "KGZ LAO LBN MYS MDV MHL FSM MNG MMR NRU NPL OMN PAK PLW PNG PHL QAT KOR WSM "
     "SAU SGP SLB LKA SYR TJK THA TLS TON TKM TUV ARE UZB VUT VNM YEM"},
    {UnGroup::EasternEurope,
     "ALB ARM AZE BLR BIH BGR HRV CZE EST GEO HUN LVA LTU MNE MKD POL MDA ROU RUS "
     "SRB SVK SVN UKR"},
    {UnGroup::LatinAmerica,
     "ATG ARG BHS BRB BLZ BOL BRA CHL COL CRI CUB DMA DOM ECU SLV GRD GTM GUY HTI "
     "HND JAM MEX NIC PAN PRY PER KNA LCA VCT SUR TTO URY VEN"},
    {UnGroup::Western,
     "AND AUS AUT BEL CAN DNK FIN FRA DEU GRC ISL IRL ISR ITA LIE LUX MLT MCO NLD "
     "NZL NOR PRT SMR ESP SWE CHE TUR GBR USA"},
}};
constexpr std::string_view k_permanent = "CHN FRA GBR RUS USA";
constexpr std::string_view k_until_2026 = "DNK GRC PAK PAN SOM";
constexpr std::string_view k_until_2027 = "BHR COL COD LVA LBR";
constexpr std::string_view k_until_2028 = "AUT PRT TTO ZWE KGZ";

[[nodiscard]] bool lists(std::string_view list, std::string_view id) noexcept {
  return list.find(id) != std::string_view::npos;
}

[[nodiscard]] std::string name_of(const WorldState& world, std::string_view id) {
  const auto* c = world.find_country(id);
  return c && !c->name.empty() ? c->name : std::string(id);
}

/// Count when it is not a member.
[[nodiscard]] UnGroup group_of(std::string_view id) noexcept {
  const auto members = un_members();
  const auto it = std::find_if(members.begin(), members.end(),
                               [&](const UnMember& m) { return m.country == id; });
  return it == members.end() ? UnGroup::Count : it->group;
}

[[nodiscard]] double need_of(ResolutionKind kind) noexcept {
  switch (kind) {
    case ResolutionKind::Sanction: return WP::k_need_sanction;
    case ResolutionKind::Authorise: return WP::k_need_authorise;
    default: return WP::k_need_condemn;
  }
}

void tell(WorldState& world, CouncilEvent e) {
  auto& all = world.bodies().events;
  e.day = world.forces().day();
  all.push_back(std::move(e));
  if (all.size() > WP::k_event_keep) all.erase(all.begin());
}

/// Put a passed resolution into force.
void enact(WorldState& world, const Resolution& r) {
  const std::uint64_t day = world.forces().day();
  const std::string& player = world.player_country();
  if (r.kind == ResolutionKind::Condemn) {
    record_deed(world, r.target, Deed::Condemned, r.proposer);
    return;
  }
  CouncilOrder order;
  order.kind = r.kind;
  order.target = r.target;
  order.day = day;
  order.until = day + WP::k_order_days;
  if (r.kind == ResolutionKind::Sanction) {
    std::vector<std::string> join;
    for (const auto& c : world.countries()) {
      if (c.id == r.target || c.id == player || world.allied(c.id, r.target) ||
          world.sanctioning(c.id, r.target) ||
          world.relation_between(c.id, r.target) >= WP::k_join_relation) {
        continue;
      }
      join.push_back(c.id);
    }
    for (const auto& id : join) {
      if (world.set_sanction(id, r.target, true)) order.by.push_back(id);
    }
  }
  world.bodies().orders.push_back(std::move(order));
}

void hold_vote(WorldState& world) {
  auto& s = world.bodies();
  const Resolution r = s.floor.front();
  s.floor.clear();
  if (!world.find_country(r.target)) return;
  const Tally t = count_votes(world, r);
  CouncilEvent e;
  e.kind = r.kind;
  e.target = r.target;
  e.yes = t.yes;
  e.country = r.proposer;
  if (t.passes()) {
    e.outcome = CouncilOutcome::Passed;
    enact(world, r);
  } else if (!t.veto.empty() && t.yes >= WP::k_votes_needed) {
    // The world minds a veto that decided the matter.
    e.outcome = CouncilOutcome::Vetoed;
    e.country = std::string(t.veto);
    record_deed(world, e.country, Deed::Vetoed, r.target);
  } else {
    e.outcome = CouncilOutcome::Failed;
  }
  tell(world, std::move(e));
}

void run_orders(WorldState& world) {
  auto& orders = world.bodies().orders;
  const std::uint64_t day = world.forces().day();
  const std::string player = world.player_country();
  for (auto& o : orders) {
    if (day < o.until) {
      if (o.kind == ResolutionKind::Sanction && !player.empty() && player != o.target &&
          !o.defied && day >= o.day + WP::k_join_days && !world.sanctioning(player, o.target)) {
        o.defied = true;
        record_deed(world, player, Deed::DefiedCouncil, o.target);
      }
      continue;
    }
    for (const auto& id : o.by) {
      if (!world.at_war(id, o.target)) (void)world.set_sanction(id, o.target, false);
    }
  }
  std::erase_if(orders, [&](const CouncilOrder& o) { return day >= o.until; });
}

/// The seats that fell free at the end of last year go to the same groups.
void hold_election(WorldState& world, int year) {
  auto& s = world.bodies();
  const std::string& player = world.player_country();
  std::array<int, static_cast<std::size_t>(UnGroup::Count)> open{};
  const auto members = un_members();
  std::vector<std::string> leaving;
  for (const auto& seat : s.seats) {
    if (seat.permanent || seat.until >= year) continue;
    leaving.push_back(seat.country);
  }
  std::erase_if(s.seats, [&](const CouncilSeat& c) { return !c.permanent && c.until < year; });
  // Already elected when the game began.
  std::vector<std::string> joined;
  for (const auto& m : members) {
    if (m.until == year + 1 && !m.permanent && !council_seat(world, m.country) &&
        world.find_country(m.country)) {
      s.seats.push_back({m.country, false, year, year + 1});
      joined.push_back(m.country);
    }
  }
  if (joined.empty()) {
    for (const auto& id : leaving) {
      if (const auto g = group_of(id); g != UnGroup::Count) ++open[static_cast<std::size_t>(g)];
    }
    for (std::size_t g = 0; g < open.size(); ++g) {
      std::vector<std::pair<double, std::string>> field;
      for (const auto& m : members) {
        const auto* c = world.find_country(m.country);
        if (static_cast<std::size_t>(m.group) != g || !c || council_seat(world, m.country) ||
            std::find(leaving.begin(), leaving.end(), m.country) != leaving.end()) {
          continue;
        }
        const bool runs = std::find(s.campaigns.begin(), s.campaigns.end(), m.country) !=
                          s.campaigns.end();
        // The player only stands when it says so.
        if (m.country == player && !runs) continue;
        const double score =
            WP::k_elect_standing * standing_of(world, m.country) +
            WP::k_elect_mass * clamp01(c->inertia.mass) +
            WP::k_elect_luck * seeded_roll({m.country, "council"}, static_cast<std::uint64_t>(year)) +
            (runs ? WP::k_elect_campaign : 0.0);
        field.emplace_back(-score, m.country);
      }
      std::sort(field.begin(), field.end());
      for (std::size_t i = 0; i < field.size() && static_cast<int>(i) < open[g]; ++i) {
        s.seats.push_back({field[i].second, false, year, year + 1});
        joined.push_back(field[i].second);
      }
    }
    if (std::find(s.campaigns.begin(), s.campaigns.end(), player) != s.campaigns.end()) {
      const bool won = std::find(joined.begin(), joined.end(), player) != joined.end();
      CouncilEvent e;
      e.outcome = won ? CouncilOutcome::Elected : CouncilOutcome::LostRace;
      e.country = player;
      tell(world, std::move(e));
    }
    s.campaigns.clear();
  }
}

void run_loans(WorldState& world) {
  const std::uint64_t day = world.forces().day();
  for (auto& loan : world.bodies().loans) {
    if (loan.broken || day < loan.day + WP::k_loan_grace_days || day >= loan.until) continue;
    if (!keeps_loan_terms(world, loan.country)) {
      loan.broken = true;
      loan.until = day + WP::k_loan_ban_days;
      record_deed(world, loan.country, Deed::BrokeLoanTerms, {});
    }
  }
  for (const auto& loan : world.bodies().loans) {
    if (!loan.broken && day >= loan.until) record_deed(world, loan.country, Deed::KeptLoanTerms, {});
  }
  std::erase_if(world.bodies().loans,
                [&](const EmergencyLoan& l) { return day >= l.until; });
}

/// AI members bring the player's conduct before the council.
void ai_month(WorldState& world) {
  const std::string player = world.player_country();
  auto& s = world.bodies();
  const std::uint64_t day = world.forces().day();
  if (player.empty() || !s.floor.empty()) return;
  if (s.last_case != 0 && day < s.last_case + WP::k_case_days) return;
  const double strength = council_case(world, player);
  if (strength < WP::k_ai_condemn) return;
  const auto kind = strength >= WP::k_ai_sanction &&
                            !council_order(world, ResolutionKind::Sanction, player)
                        ? ResolutionKind::Sanction
                        : ResolutionKind::Condemn;
  // Whoever likes the player least, and is no ally.
  const CouncilSeat* by = nullptr;
  double worst = 0.05;
  for (const auto& seat : s.seats) {
    if (seat.country == player || world.allied(seat.country, player)) continue;
    const double r = world.relation_between(seat.country, player);
    if (r < worst) {
      worst = r;
      by = &seat;
    }
  }
  if (!by) return;
  Resolution r;
  r.kind = kind;
  r.proposer = by->country;
  r.target = player;
  r.day_vote = day + WP::k_floor_days;
  r.player = Vote::No;
  s.floor.push_back(std::move(r));
  s.last_case = std::max<std::uint64_t>(1, day);
}

} // namespace

std::string_view un_group_id(UnGroup group) noexcept {
  constexpr std::array<std::string_view, static_cast<std::size_t>(UnGroup::Count)> k_ids{
      "africa", "asia_pacific", "eastern_europe", "latin_america", "western"};
  const auto i = static_cast<std::size_t>(group);
  return i < k_ids.size() ? k_ids[i] : std::string_view{};
}

std::vector<UnMember> default_un_members() {
  std::vector<UnMember> out;
  for (const auto& g : k_groups) {
    for (std::size_t at = 0; at + 3 <= g.countries.size(); at += 4) {
      const auto id = g.countries.substr(at, 3);
      UnMember m;
      m.country = std::string(id);
      m.group = g.group;
      m.permanent = lists(k_permanent, id);
      m.until = lists(k_until_2026, id)   ? 2026
                : lists(k_until_2027, id) ? 2027
                : lists(k_until_2028, id) ? 2028
                                          : 0;
      out.push_back(std::move(m));
    }
  }
  return out;
}

void seed_council(WorldState& world) {
  world.bodies() = {};
  auto& seats = world.bodies().seats;
  const int year = WP::k_first_year;
  for (const auto& m : un_members()) {
    if (m.permanent && world.find_country(m.country)) seats.push_back({m.country, true, 0, 0});
  }
  for (const auto& m : un_members()) {
    if (!m.permanent && (m.until == year || m.until == year + 1) && world.find_country(m.country)) {
      seats.push_back({m.country, false, m.until - 1, m.until});
    }
  }
}

int council_year(const WorldState& world) noexcept {
  return WP::k_first_year + static_cast<int>(world.forces().day() / 365);
}

const CouncilSeat* council_seat(const WorldState& world, std::string_view country) noexcept {
  for (const auto& s : world.bodies().seats) {
    if (s.country == country) return &s;
  }
  return nullptr;
}

std::vector<CasePart> council_case_parts(const WorldState& world, std::string_view target) {
  const std::uint64_t day = world.forces().day();
  const auto within = [&](std::uint64_t then, std::uint64_t days) { return day <= then + days; };
  std::vector<CasePart> parts;
  const auto add = [&](CaseReason reason, double weight) {
    if (weight > 0.0) parts.push_back({reason, weight});
  };
  const auto& goals = world.forces().war_goals();
  if (std::any_of(goals.begin(), goals.end(), [&](const WarGoal& g) {
        return g.aggressor == target && world.at_war(g.aggressor, g.target) &&
               !council_order(world, ResolutionKind::Authorise, g.target);
      })) {
    add(CaseReason::War, WP::k_case_war);
  }
  const auto* record = standing_record(world, target);
  if (record && within(record->day, WP::k_case_memory_days) &&
      (record->deed == Deed::AttackedPartner || record->deed == Deed::AttackedUnprovoked ||
       record->deed == Deed::BrokePeace)) {
    add(CaseReason::Unprovoked, WP::k_case_unprovoked);
  }
  // The worst it did with nuclear weapons.
  CasePart nuclear;
  const auto worst = [&](CaseReason reason, double weight) {
    if (weight > nuclear.weight) nuclear = {reason, weight};
  };
  for (const auto& e : world.nuclear().events) {
    if (e.country != target || !within(e.day, WP::k_case_memory_days)) continue;
    switch (e.kind) {
      case NuclearEventKind::Struck: worst(CaseReason::NuclearUse, WP::k_case_nuclear_use); break;
      case NuclearEventKind::Warned:
        worst(CaseReason::NuclearThreat, WP::k_case_nuclear_threat);
        break;
      case NuclearEventKind::Exposed:
      case NuclearEventKind::Armed:
        worst(CaseReason::NuclearProgram, WP::k_case_nuclear_program);
        break;
      default: break;
    }
  }
  add(nuclear.reason, nuclear.weight);
  const auto& crises = world.forces().crises();
  if (std::any_of(crises.begin(), crises.end(),
                  [&](const auto& c) { return c.aggressor == target; })) {
    add(CaseReason::Crisis, WP::k_case_crisis);
  }
  add(CaseReason::Standing, WP::k_case_standing * -standing_of(world, target));
  std::stable_sort(parts.begin(), parts.end(),
                   [](const CasePart& a, const CasePart& b) { return a.weight > b.weight; });
  return parts;
}

std::string_view case_reason_text(CaseReason reason) noexcept {
  switch (reason) {
    case CaseReason::War: return "Started a war";
    case CaseReason::Unprovoked: return "Attacked without cause";
    case CaseReason::NuclearUse: return "Used a nuclear weapon";
    case CaseReason::NuclearThreat: return "Threatened nuclear war";
    case CaseReason::NuclearProgram: return "Nuclear weapons program";
    case CaseReason::Crisis: return "Threatening a neighbour";
    case CaseReason::Standing: return "Poor reputation";
    case CaseReason::Count: break;
  }
  return {};
}

double council_case(const WorldState& world, std::string_view target) {
  double strength = 0.0;
  for (const auto& part : council_case_parts(world, target)) strength += part.weight;
  return clamp01(strength);
}

Ballot ballot_of(const WorldState& world, const CouncilSeat& member, const Resolution& r) {
  Ballot b;
  b.country = member.country;
  b.permanent = member.permanent;
  const auto decided = [&](Vote v) {
    b.vote = v;
    b.score = v == Vote::Yes ? 1.0 : v == Vote::No ? -1.0 : 0.0;
    return b;
  };
  if (member.country == world.player_country()) return decided(r.player);
  if (member.country == r.target) return decided(Vote::No);
  if (member.country == r.proposer) return decided(Vote::Yes);
  double score = council_case(world, r.target) - need_of(r.kind);
  if (world.allied(member.country, r.target)) score -= WP::k_vote_ally;
  if (world.at_war(member.country, r.target)) score += WP::k_vote_ally;
  score -= WP::k_vote_relation * world.relation_between(member.country, r.target);
  if (world.find_country(r.proposer)) {
    score += WP::k_vote_proposer * world.relation_between(member.country, r.proposer);
    score += WP::k_vote_standing * standing_of(world, r.proposer);
  }
  const auto* me = world.find_country(member.country);
  const auto* them = world.find_country(r.target);
  if (me && them && me->politics.seeded && them->politics.seeded) {
    if (me->politics.regime == them->politics.regime) score -= WP::k_vote_regime;
    else score += 0.5 * WP::k_vote_regime;
  }
  if (me && them) {
    score -= WP::k_vote_fear * std::max(0.0, them->inertia.mass - me->inertia.mass);
  }
  if (const auto g = group_of(r.target); g != UnGroup::Count && g == group_of(member.country)) {
    score -= WP::k_vote_group;
  }
  for (const auto& l : r.lobbied) {
    if (l.country == member.country) score += l.yes ? WP::k_vote_lobby : -WP::k_vote_lobby;
  }
  b.score = score;
  b.vote = score > WP::k_vote_band    ? Vote::Yes
           : score < -WP::k_vote_band ? Vote::No
                                      : Vote::Abstain;
  return b;
}

Tally count_votes(const WorldState& world, const Resolution& r) {
  Tally t;
  for (const auto& seat : world.bodies().seats) {
    t.ballots.push_back(ballot_of(world, seat, r));
    const Ballot& b = t.ballots.back();
    if (b.vote == Vote::Yes) ++t.yes;
    if (b.vote == Vote::No && b.permanent && t.veto.empty()) t.veto = b.country;
  }
  return t;
}

Tally forecast(const WorldState& world, std::string_view proposer, std::string_view target,
               ResolutionKind kind) {
  Resolution r;
  r.kind = kind;
  r.proposer = std::string(proposer);
  r.target = std::string(target);
  if (proposer == world.player_country()) r.player = Vote::Yes;
  return count_votes(world, r);
}

std::string proposal_blocked(const WorldState& world, std::string_view proposer,
                             std::string_view target, ResolutionKind kind) {
  const auto* me = world.find_country(proposer);
  if (!me || !world.find_country(target) || proposer == target || world.bodies().seats.empty()) {
    return "Not possible right now";
  }
  if (!world.bodies().floor.empty()) return "The council is busy";
  if (kind != ResolutionKind::Condemn && council_order(world, kind, target)) {
    return "Already in force";
  }
  const std::uint64_t day = world.forces().day();
  const auto& events = world.bodies().events;
  if (kind == ResolutionKind::Condemn &&
      std::any_of(events.begin(), events.end(), [&](const CouncilEvent& e) {
        return e.kind == kind && e.outcome == CouncilOutcome::Passed && e.target == target &&
               day < e.day + WP::k_order_days;
      })) {
    return "Condemned within the last year";
  }
  if (!(council_case(world, target) > 0.0)) return "They have done nothing wrong";
  if (me->government.political_capital < WP::k_propose_capital) return "Not enough political capital";
  return {};
}

BodyResult propose_resolution(WorldState& world, std::string_view proposer,
                              std::string_view target, ResolutionKind kind) {
  BodyResult res;
  res.message = proposal_blocked(world, proposer, target, kind);
  if (!res.message.empty()) return res;
  world.find_country(proposer)->government.political_capital -= WP::k_propose_capital;
  Resolution r;
  r.kind = kind;
  r.proposer = std::string(proposer);
  r.target = std::string(target);
  r.day_vote = world.forces().day() + WP::k_floor_days;
  r.player = proposer == world.player_country()   ? Vote::Yes
             : target == world.player_country() ? Vote::No
                                                : Vote::Abstain;
  world.bodies().floor.push_back(std::move(r));
  (void)world.set_relation(proposer, target, world.relation_between(proposer, target) -
                                                 WP::k_propose_relation);
  res.done = true;
  res.message = "The council votes in " + std::to_string(WP::k_floor_days) + " days";
  return res;
}

BodyResult cast_vote(WorldState& world, Vote vote) {
  BodyResult res;
  auto& floor = world.bodies().floor;
  if (floor.empty() || !council_seat(world, world.player_country()) || vote >= Vote::Count) {
    res.message = "There is nothing to vote on";
    return res;
  }
  floor.front().player = vote;
  res.done = true;
  res.message = vote == Vote::Yes  ? "You will vote for it"
                : vote == Vote::No ? "You will vote against it"
                                   : "You will abstain";
  return res;
}

std::string lobby_target(const WorldState& world, bool yes) {
  const auto& floor = world.bodies().floor;
  if (floor.empty()) return {};
  const auto& r = floor.front();
  std::string best;
  double closest = 1.0e9;
  for (const auto& seat : world.bodies().seats) {
    if (seat.country == world.player_country() || seat.country == r.target ||
        seat.country == r.proposer ||
        std::any_of(r.lobbied.begin(), r.lobbied.end(),
                    [&](const Lobbied& l) { return l.country == seat.country; })) {
      continue;
    }
    const Ballot b = ballot_of(world, seat, r);
    if (b.vote == (yes ? Vote::Yes : Vote::No)) continue;
    // How far it has to move, and whether a word can move it that far.
    const double gap = WP::k_vote_band + (yes ? -b.score : b.score);
    if (gap > WP::k_vote_lobby) continue;
    // A veto lifted, or won, is worth more than a vote.
    const double rank = gap - (seat.permanent && (!yes || b.vote == Vote::No) ? 1.0 : 0.0);
    if (rank < closest) {
      closest = rank;
      best = seat.country;
    }
  }
  return best;
}

double lobby_cost(const WorldState& world, std::string_view country) {
  return WP::k_lobby_gdp_share * std::max(0.0, world.national_gdp(country));
}

BodyResult lobby(WorldState& world, bool yes) {
  BodyResult res;
  auto* me = world.find_country(world.player_country());
  const std::string who = lobby_target(world, yes);
  if (!me || who.empty()) {
    res.message = "Nobody can be talked round";
    return res;
  }
  const double cost = lobby_cost(world, me->id);
  if (me->government.political_capital < WP::k_lobby_capital) {
    res.message = "Not enough political capital";
    return res;
  }
  if (me->treasury < cost) {
    res.message = "Your treasury is too low";
    return res;
  }
  me->government.political_capital -= WP::k_lobby_capital;
  me->treasury -= cost;
  world.bodies().floor.front().lobbied.push_back({who, yes});
  res.done = true;
  res.message = name_of(world, who) + " will vote your way";
  return res;
}

std::uint64_t next_election(const WorldState& world) noexcept {
  const std::uint64_t year = world.forces().day() / 365;
  // The first year's winners were elected before the game began.
  return std::max<std::uint64_t>(2, year + 1) * 365;
}

std::string campaign_blocked(const WorldState& world, std::string_view country) {
  const auto* c = world.find_country(country);
  const auto members = un_members();
  if (!c || std::none_of(members.begin(), members.end(),
                         [&](const UnMember& m) { return m.country == country; })) {
    return "Not a member of the UN";
  }
  if (council_seat(world, country)) return "You have a seat";
  const auto& runs = world.bodies().campaigns;
  if (std::find(runs.begin(), runs.end(), country) != runs.end()) return "You are running for a seat";
  if (c->government.political_capital < WP::k_campaign_capital) {
    return "Not enough political capital";
  }
  return {};
}

BodyResult start_campaign(WorldState& world, std::string_view country) {
  BodyResult res;
  res.message = campaign_blocked(world, country);
  if (!res.message.empty()) return res;
  world.find_country(country)->government.political_capital -= WP::k_campaign_capital;
  world.bodies().campaigns.emplace_back(country);
  res.done = true;
  res.message = "You are running for a council seat";
  return res;
}

const CouncilOrder* council_order(const WorldState& world, ResolutionKind kind,
                                  std::string_view target) noexcept {
  for (const auto& o : world.bodies().orders) {
    if (o.kind == kind && o.target == target) return &o;
  }
  return nullptr;
}

const EmergencyLoan* loan_of(const WorldState& world, std::string_view country) noexcept {
  for (const auto& l : world.bodies().loans) {
    if (l.country == country) return &l;
  }
  return nullptr;
}

double loan_size(const WorldState& world, std::string_view country) {
  return WP::k_loan_gdp_share * std::max(0.0, world.national_gdp(country));
}

std::string loan_blocked(const WorldState& world, std::string_view country) {
  const auto* c = world.find_country(country);
  if (!c) return "Not possible right now";
  if (const auto* l = loan_of(world, country)) {
    return l->broken ? "You broke the last loan's terms" : "You have a loan";
  }
  if (standing_of(world, country) < WP::k_loan_min_standing) return "Nobody trusts you enough";
  if (council_order(world, ResolutionKind::Sanction, country)) return "You are under UN sanctions";
  if (c->treasury >= WP::k_loan_need * std::max(0.0, world.national_gdp(country))) {
    return "Your treasury does not need it";
  }
  return {};
}

BodyResult take_loan(WorldState& world, std::string_view country) {
  BodyResult res;
  res.message = loan_blocked(world, country);
  if (!res.message.empty()) return res;
  auto* c = world.find_country(country);
  const double money = loan_size(world, country);
  c->treasury += money;
  c->debt += money;
  c->approval = clamp01(c->approval - WP::k_loan_approval);
  EmergencyLoan loan;
  loan.country = c->id;
  loan.day = world.forces().day();
  loan.until = loan.day + WP::k_loan_days;
  world.bodies().loans.push_back(std::move(loan));
  res.done = true;
  res.message = "The IMF has lent you the money";
  return res;
}

bool keeps_loan_terms(const WorldState& world, std::string_view country) noexcept {
  const auto* c = world.find_country(country);
  constexpr double k_slack = 1e-9;
  return c && c->spending_level <= WP::k_loan_spending_max + k_slack &&
         c->tax_rate >= WP::k_loan_tax_min - k_slack;
}

void apply_world_bodies_day(WorldState& world) noexcept {
  try {
    auto& s = world.bodies();
    if (s.seats.empty() && s.loans.empty()) return;
    const std::uint64_t day = world.forces().day();
    if (day > 0 && day % 365 == 0) hold_election(world, council_year(world));
    if (!s.floor.empty() && day >= s.floor.front().day_vote) hold_vote(world);
    run_orders(world);
    run_loans(world);
    if (day % WP::k_month_days == 0) ai_month(world);
  } catch (...) {
    // Out of memory: keep the day.
  }
}

std::string resolution_text(const WorldState& world, ResolutionKind kind, std::string_view target,
                            std::string_view viewer) {
  const std::string who = target == viewer ? "you" : name_of(world, target);
  switch (kind) {
    case ResolutionKind::Condemn: return "Condemn " + who;
    case ResolutionKind::Sanction: return "Sanctions on " + who;
    case ResolutionKind::Authorise: return "Force against " + who;
    case ResolutionKind::Count: break;
  }
  return {};
}

std::string council_event_text(const WorldState& world, const CouncilEvent& e,
                               std::string_view viewer) {
  const std::string who = e.target == viewer ? "you" : name_of(world, e.target);
  switch (e.outcome) {
    case CouncilOutcome::Passed:
      return e.kind == ResolutionKind::Condemn    ? "The UN condemned " + who
             : e.kind == ResolutionKind::Sanction ? "The UN imposed sanctions on " + who
                                                  : "The UN authorised force against " + who;
    case CouncilOutcome::Failed:
      return "The UN voted down a resolution against " + who;
    case CouncilOutcome::Vetoed:
      return (e.country == viewer ? "You" : name_of(world, e.country)) +
             std::string(" vetoed a resolution against ") + who;
    case CouncilOutcome::Elected: return "You won a seat on the Security Council";
    case CouncilOutcome::LostRace: return "You lost the race for a council seat";
    case CouncilOutcome::Count: break;
  }
  return {};
}

} // namespace gsg
