// Offers AI countries make to the player (offers.hpp).
#include "gsg/sim/offers.hpp"

#include "gsg/sim/assessment.hpp"
#include "gsg/sim/diplomacy.hpp"
#include "gsg/sim/forces.hpp"
#include "gsg/sim/world_state.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <unordered_map>

namespace gsg {
namespace {

using OP = OfferParams;
using EP = EconomyParams;

constexpr std::size_t k_goods = static_cast<std::size_t>(DealGood::Count);

/// Days of its own use each country holds of each good; negative for a
/// country that uses none (no regions of its own).
[[nodiscard]] std::vector<std::array<double, k_goods>> stock_days(const WorldState& world) {
  const auto& countries = world.countries();
  std::unordered_map<std::string_view, std::size_t> index;
  for (std::size_t i = 0; i < countries.size(); ++i) index.emplace(countries[i].id, i);
  std::vector<std::array<double, k_goods>> stock(countries.size());
  std::vector<double> people(countries.size(), 0.0);
  for (const auto& r : world.regions()) {
    const auto it = index.find(r.country);
    if (it == index.end() || r.rebelling) continue;
    stock[it->second][0] += r.food;
    stock[it->second][1] += r.energy;
    stock[it->second][2] += r.materials;
    people[it->second] += std::max(0.0, r.population);
  }
  const std::array<double, k_goods> use{EP::k_food_consumption_per_population,
                                            EP::k_energy_consumption_per_population,
                                            EP::k_materials_consumption_per_population};
  for (std::size_t i = 0; i < countries.size(); ++i) {
    for (std::size_t g = 0; g < k_goods; ++g) {
      const double daily = people[i] * use[g];
      stock[i][g] = daily > 0.0 ? stock[i][g] / daily : -1.0;
    }
  }
  return stock;
}

struct Threat {
  std::string from;  ///< empty when nobody does
  double weight = 0.0;
};

/// Who threatens or attacks `country`, the most pressing first: an invader,
/// then a crisis, then a grievance on its way to one.
[[nodiscard]] Threat threat_to(const WorldState& world, const std::string& country) {
  const auto& f = world.forces();
  for (const auto& g : f.war_goals()) {
    if (g.target == country && world.at_war(country, g.aggressor)) {
      return {g.aggressor, OP::k_alliance_invaded};
    }
  }
  for (const auto& c : f.crises()) {
    if (c.target == country) return {c.aggressor, OP::k_alliance_threat};
  }
  for (const auto& g : f.grievances()) {
    if (g.target == country && g.value >= OP::k_alliance_grievance) {
      return {g.aggressor, OP::k_alliance_threat};
    }
  }
  return {};
}

/// What a democracy and an autocracy hold against each other.
[[nodiscard]] double regime_gap(const CountryState& a, const CountryState& b) noexcept {
  const auto is = [](const CountryState& c, Regime r) {
    return c.politics.seeded && c.politics.regime == r;
  };
  return (is(a, Regime::Democracy) && is(b, Regime::Autocracy)) ||
                 (is(a, Regime::Autocracy) && is(b, Regime::Democracy))
             ? OP::k_regime_gap
             : 0.0;
}

/// The player and `country` are in a crisis with each other.
[[nodiscard]] bool in_crisis(const WorldState& world, const std::string& player,
                             const std::string& country) {
  const auto& crises = world.forces().crises();
  return std::any_of(crises.begin(), crises.end(), [&](const Crisis& c) {
    return (c.aggressor == player && c.target == country) ||
           (c.aggressor == country && c.target == player);
  });
}

/// One side is fighting the other's ally: no alliance until that ends.
[[nodiscard]] bool wrong_side(const WorldState& world, const std::string& player,
                              const std::string& country) {
  return std::any_of(world.countries().begin(), world.countries().end(), [&](const auto& c) {
    return (world.at_war(country, c.id) && world.allied(player, c.id)) ||
           (world.at_war(player, c.id) && world.allied(country, c.id));
  });
}

[[nodiscard]] OfferReason reason_of(StanceReason reason, bool partners) noexcept {
  switch (reason) {
    case StanceReason::Trade: return partners ? OfferReason::Partner : OfferReason::Industry;
    case StanceReason::Security: return OfferReason::Security;
    case StanceReason::Trust: return OfferReason::Trust;
    default: return OfferReason::Friendship;
  }
}

struct Candidate {
  double score = 0.0;
  DiploOffer offer;
};

/// What the weighing needs to know about the player and the pair.
struct Pair {
  const CountryState& player;
  const CountryState& ai;
  double relation;
  double stance;
  bool neighbour;
  double near01;          ///< 1 next door, 0 on the far side of the world
  double player_gdp;      ///< in the AI's units
  double ai_gdp;
};

[[nodiscard]] std::optional<Candidate> alliance_offer(const WorldState& world, const Pair& p) {
  if (world.allied(p.player.id, p.ai.id) || p.relation < OP::k_alliance_min_relation ||
      in_crisis(world, p.player.id, p.ai.id) || wrong_side(world, p.player.id, p.ai.id)) {
    return std::nullopt;
  }
  Candidate c;
  c.offer.kind = OfferKind::Alliance;
  const double warmth = p.relation + p.stance - regime_gap(p.player, p.ai);
  c.score = warmth;
  // A country that is fighting the player and hates this one too.
  for (const auto& other : world.countries()) {
    if (other.id != p.ai.id && world.at_war(p.player.id, other.id) &&
        world.relation_between(p.ai.id, other.id) <= EP::k_relation_hostile_threshold) {
      c.score = warmth + OP::k_alliance_enemy;
      c.offer.reason = OfferReason::CommonEnemy;
      c.offer.third = other.id;
      break;
    }
  }
  if (c.offer.third.empty()) {
    const Threat threat = threat_to(world, p.ai.id);
    const auto* bully = threat.from.empty() || threat.from == p.player.id ||
                                world.allied(p.player.id, threat.from)
                            ? nullptr
                            : world.find_country(threat.from);
    if (bully && p.player.army_strength > 0.0 &&
        p.player.army_strength >= OP::k_alliance_worth * bully->army_strength) {
      c.score = warmth + threat.weight + (p.neighbour ? OP::k_alliance_neighbour : 0.0);
      c.offer.reason = OfferReason::Threatened;
      c.offer.third = threat.from;
    }
  }
  if (c.score < OP::k_alliance_score) return std::nullopt;
  c.score += OP::k_alliance_priority;
  // Its own reading of the player (this walks the map, so it comes last). One
  // that distrusts the player would leave at its next review.
  const PairAssessment view = assess_pair(world, p.ai.id, p.player.id);
  if (view.stance < 0.0) return std::nullopt;
  if (c.offer.third.empty() && p.stance > 0.0) {
    c.offer.reason = reason_of(view.reason, world.trade_pact(p.player.id, p.ai.id));
  }
  return c;
}

[[nodiscard]] std::optional<Candidate> trade_offer(const WorldState& world, const Pair& p) {
  if (world.trade_pact(p.player.id, p.ai.id) || !(p.ai_gdp > 0.0) || !(p.player_gdp > 0.0) ||
      in_crisis(world, p.player.id, p.ai.id)) {
    return std::nullopt;
  }
  const double market = OP::k_trade_market * std::min(1.0, p.player_gdp / p.ai_gdp) *
                        (p.neighbour ? 1.0 : OP::k_trade_market_far);
  const double liking = OP::k_trade_stance * p.stance;
  Candidate c;
  c.score = p.relation + liking + market - regime_gap(p.player, p.ai);
  if (c.score < OP::k_trade_score || p.relation + liking <= EP::k_pact_accept_relation) {
    return std::nullopt;
  }
  c.offer.kind = OfferKind::TradeAgreement;
  if (market >= std::max(p.relation, liking)) {
    c.offer.reason = OfferReason::Market;
  } else if (p.stance > 0.0) {
    c.offer.reason = reason_of(assess_pair(world, p.ai.id, p.player.id).reason, false);
  }
  // Between equals, the bigger partner first: the agreement is worth more.
  c.score += 0.1 * std::min(1.0, p.ai_gdp / p.player_gdp);
  return c;
}

[[nodiscard]] std::optional<Candidate> goods_offer(const WorldState& world, const Pair& p,
                                                   const std::array<double, k_goods>& player_days,
                                                   const std::array<double, k_goods>& ai_days) {
  std::optional<Candidate> best;
  for (std::size_t g = 0; g < k_goods; ++g) {
    const bool ai_short = ai_days[g] >= 0.0 && ai_days[g] < OP::k_short_days;
    const bool player_short = player_days[g] >= 0.0 && player_days[g] < OP::k_short_days;
    if (ai_short == player_short) continue;
    const double days = ai_short ? ai_days[g] : player_days[g];
    const double score =
        OP::k_goods_score + OP::k_goods_urgency * (1.0 - days / OP::k_short_days);
    const auto good = static_cast<DealGood>(g);
    const auto& seller = ai_short ? p.player.id : p.ai.id;
    const auto& buyer = ai_short ? p.ai.id : p.player.id;
    if (!resource_deal_open(world, seller, buyer, good)) continue;
    // Against a month of the player's own use, so no exchange rate comes in.
    const double month = daily_use_of(world, p.player.id, good) * DiplomacyParams::k_deal_max_days;
    const double size =
        month > 0.0 ? plan_resource_deal(world, seller, buyer, good).quantity / month : 0.0;
    if (size < OP::k_goods_min_size) continue;
    Candidate c;
    c.score = score + p.relation + OP::k_goods_size * std::min(1.0, size) +
              (p.neighbour ? OP::k_goods_neighbour : 0.0) + OP::k_goods_near * p.near01;
    c.offer.kind = ai_short ? OfferKind::BuyGoods : OfferKind::SellGoods;
    c.offer.reason = ai_short ? OfferReason::Shortage : OfferReason::PlayerShortage;
    c.offer.good = good;
    if (!best || c.score > best->score) best = std::move(c);
  }
  return best;
}

[[nodiscard]] bool on_cooldown(const OffersState& state, const std::string& country,
                               std::uint64_t day) {
  return std::any_of(state.sent.begin(), state.sent.end(), [&](const OfferRecord& r) {
    return r.kind != OfferKind::Peace && r.country == country && day < r.day + OP::k_cooldown_days;
  });
}

/// How close two capitals are: 1 at the same place, 0 half the world away.
/// 0 without a map.
[[nodiscard]] double near01(const WorldState& world, const CountryState& a,
                            const CountryState& b) {
  const auto& map = world.forces().map();
  const auto* from = map ? map->find(a.capital_region) : nullptr;
  const auto* to = map ? map->find(b.capital_region) : nullptr;
  constexpr double k_half_world_km = 20015.0;
  return from && to ? std::max(0.0, 1.0 - region_distance_km(*from, *to) / k_half_world_km) : 0.0;
}

/// Alliances, agreements and goods take turns (best_offer).
constexpr std::size_t k_sorts = 3;
[[nodiscard]] constexpr std::size_t sort_of(OfferKind kind) noexcept {
  switch (kind) {
    case OfferKind::Alliance: return 0;
    case OfferKind::TradeAgreement: return 1;
    default: return 2;
  }
}

[[nodiscard]] OfferReason reason_of(PeaceAnswer answer) noexcept {
  switch (answer) {
    case PeaceAnswer::AcceptBeaten: return OfferReason::Beaten;
    case PeaceAnswer::AcceptCapitalLost: return OfferReason::CapitalLost;
    case PeaceAnswer::AcceptExhausted: return OfferReason::Exhausted;
    case PeaceAnswer::AcceptGoalHeld:
    case PeaceAnswer::AcceptGains: return OfferReason::GoalHeld;
    case PeaceAnswer::AcceptLongWar: return OfferReason::LongWar;
    default: return OfferReason::NeverWanted;
  }
}

/// Files an offer: remembers who sent it, and puts peace ahead of the rest.
void send(OffersState& state, DiploOffer offer) {
  const bool peace = offer.kind == OfferKind::Peace;
  offer.id = state.next_id++;
  std::erase_if(state.sent, [&](const OfferRecord& r) {
    return (r.country == offer.from && (r.kind == OfferKind::Peace) == peace) ||
           offer.day >= r.day + OP::k_cooldown_days;
  });
  state.sent.push_back({offer.from, offer.day, offer.kind});
  const auto at = peace ? std::find_if(state.open.begin(), state.open.end(),
                                       [](const DiploOffer& o) {
                                         return o.kind != OfferKind::Peace;
                                       })
                        : state.open.end();
  state.open.insert(at, std::move(offer));
}

/// Every country at war with the player that is ready to end it says so.
void offer_peace_day(WorldState& world, std::uint64_t day) {
  auto& state = world.offers();
  for (const auto& c : world.countries()) {
    if (!world.at_war(world.player_country(), c.id) ||
        std::any_of(state.sent.begin(), state.sent.end(), [&](const OfferRecord& r) {
          return r.kind == OfferKind::Peace && r.country == c.id && day < r.day + OP::k_peace_cooldown_days;
        })) {
      continue;
    }
    DiploOffer offer;
    if (peace_offer(world, c.id, offer)) {
      send(state, std::move(offer));
    }
  }
}

[[nodiscard]] std::vector<DiploOffer>::iterator find_open(OffersState& state, std::uint32_t id) {
  return std::find_if(state.open.begin(), state.open.end(),
                      [&](const DiploOffer& o) { return o.id == id; });
}

} // namespace

bool best_offer(const WorldState& world, DiploOffer& out) {
  const auto* player = world.find_country(world.player_country());
  if (!player) return false;
  const auto& countries = world.countries();
  const auto me = static_cast<std::size_t>(player - countries.data());
  const std::uint64_t day = world.forces().day();
  const auto neighbours = land_neighbours(world);
  const auto days = stock_days(world);
  if (days[me][0] < 0.0) return false;  // the player holds no ground

  std::unordered_map<std::string_view, double> gdp;
  for (const auto& r : world.regions()) gdp[r.country] += r.gdp;

  std::array<std::optional<Candidate>, k_sorts> best;
  for (std::size_t i = 0; i < countries.size(); ++i) {
    const CountryState& ai = countries[i];
    if (i == me || days[i][0] < 0.0 || on_cooldown(world.offers(), ai.id, day) ||
        !world.can_trade(ai.id, player->id) || world.stance_toward(player->id, ai.id) < 0.0) {
      continue;
    }
    const Pair pair{*player,
                    ai,
                    world.relation_between(player->id, ai.id),
                    world.stance_toward(ai.id, player->id),
                    std::binary_search(neighbours[me].begin(), neighbours[me].end(), i),
                    near01(world, *player, ai),
                    world.convert_treasury(player->id, ai.id, gdp[player->id]),
                    gdp[ai.id]};
    for (auto& c : {alliance_offer(world, pair), trade_offer(world, pair),
                    goods_offer(world, pair, days[me], days[i])}) {
      if (!c) continue;
      auto& leader = best[sort_of(c->offer.kind)];
      if (!leader || c->score > leader->score) {
        leader = c;
        leader->offer.from = ai.id;
      }
    }
  }
  // Day after the last offer of each sort, 0 when there was none this year.
  std::array<std::uint64_t, k_sorts> heard{};
  for (const auto& r : world.offers().sent) {
    if (r.kind == OfferKind::Peace) continue;
    auto& last = heard[sort_of(r.kind)];
    last = std::max(last, r.day + 1);
  }
  auto& goods = heard[sort_of(OfferKind::BuyGoods)];
  if (goods > 0 && day + 1 < goods + OP::k_goods_gap_days) {
    best[sort_of(OfferKind::BuyGoods)].reset();
  }
  std::optional<std::size_t> pick;
  for (std::size_t s = 0; s < k_sorts; ++s) {
    if (best[s] && (!pick || heard[s] < heard[*pick] ||
                    (heard[s] == heard[*pick] && best[s]->score > best[*pick]->score))) {
      pick = s;
    }
  }
  if (!pick) return false;
  out = std::move(best[*pick]->offer);
  out.day = day;
  out.day_ends = day + OP::k_open_days;
  return true;
}

double days_of_good(const WorldState& world, std::string_view country, DealGood good) {
  const auto* c = world.find_country(country);
  if (!c || good >= DealGood::Count) return -1.0;
  return stock_days(world)[static_cast<std::size_t>(c - world.countries().data())]
                          [static_cast<std::size_t>(good)];
}

bool peace_offer(const WorldState& world, std::string_view from, DiploOffer& out) {
  const auto& me = world.player_country();
  if (!world.at_war(me, from)) return false;
  DiploOffer offer;
  offer.kind = OfferKind::Peace;
  offer.from = std::string(from);
  offer.terms = settlement_terms(world, from, me);
  const PeaceAnswer answer = peace_answer(world, me, from, offer.terms);
  if (!accepts(answer)) return false;
  offer.reason = reason_of(answer);
  offer.day = world.forces().day();
  offer.day_ends = offer.day + OP::k_open_days;
  out = std::move(offer);
  return true;
}

bool offer_stands(const WorldState& world, const DiploOffer& offer) {
  const auto& me = world.player_country();
  if (offer.kind == OfferKind::Peace) {
    // Not when the front has moved over land it would settle.
    const auto occupied = occupied_between(world, me, offer.from);
    return world.at_war(me, offer.from) &&
           std::all_of(offer.terms.ceded.begin(), offer.terms.ceded.end(), [&](const auto& id) {
             return std::any_of(occupied.begin(), occupied.end(),
                                [&](const OccupiedRegion& o) { return o.region == id; });
           });
  }
  if (!world.find_country(me) || !world.find_country(offer.from) ||
      !world.can_trade(me, offer.from)) {
    return false;
  }
  switch (offer.kind) {
    case OfferKind::Alliance:
      return !world.allied(me, offer.from) && !wrong_side(world, me, offer.from) &&
             !in_crisis(world, me, offer.from);
    case OfferKind::TradeAgreement: return !world.trade_pact(me, offer.from);
    case OfferKind::BuyGoods:
      return resource_deal_open(world, me, offer.from, offer.good);
    case OfferKind::SellGoods:
      return resource_deal_open(world, offer.from, me, offer.good);
    case OfferKind::Peace:
    case OfferKind::Count: break;
  }
  return false;
}

void apply_offers_day(WorldState& world) noexcept {
  auto& state = world.offers();
  if (world.player_country().empty()) {
    return;
  }
  try {
    const std::uint64_t day = world.forces().day();
    // The front moves under a peace offer: put today's terms in its place.
    for (auto& o : state.open) {
      DiploOffer fresh;
      if (o.kind == OfferKind::Peace && !offer_stands(world, o) &&
          peace_offer(world, o.from, fresh)) {
        o.terms = std::move(fresh.terms);
        o.reason = fresh.reason;
      }
    }
    std::erase_if(state.open, [&](const DiploOffer& o) {
      return day >= o.day_ends || !offer_stands(world, o);
    });
    if (day % OP::k_peace_weigh_days == 0) {
      offer_peace_day(world, day);
    }
    if (day < OP::k_first_day || day % OP::k_weigh_days != 0 ||
        state.open.size() >= OP::k_max_open ||
        std::any_of(state.sent.begin(), state.sent.end(), [&](const OfferRecord& r) {
          return r.kind != OfferKind::Peace && day < r.day + OP::k_gap_days;
        })) {
      return;
    }
    DiploOffer offer;
    if (best_offer(world, offer)) {
      send(state, std::move(offer));
    }
  } catch (...) {
    // Out of memory: no offer today.
  }
}

bool accept_offer(WorldState& world, std::uint32_t id) {
  auto& state = world.offers();
  const auto it = find_open(state, id);
  if (it == state.open.end()) {
    return false;
  }
  const DiploOffer offer = *it;
  state.open.erase(it);
  if (!offer_stands(world, offer)) {
    return false;
  }
  const std::string me = world.player_country();
  switch (offer.kind) {
    case OfferKind::Alliance: return form_alliance(world, me, offer.from);
    case OfferKind::TradeAgreement: return world.set_trade_pact(me, offer.from, true);
    case OfferKind::BuyGoods:
      return carry_out_deal(world, me, offer.from, offer.good);
    case OfferKind::SellGoods:
      return carry_out_deal(world, offer.from, me, offer.good);
    case OfferKind::Peace: return apply_settlement(world, offer.from, me, offer.terms);
    case OfferKind::Count: break;
  }
  return false;
}

bool decline_offer(WorldState& world, std::uint32_t id) {
  auto& state = world.offers();
  const auto it = find_open(state, id);
  if (it == state.open.end()) {
    return false;
  }
  if (it->kind == OfferKind::Alliance || it->kind == OfferKind::TradeAgreement) {
    const auto& me = world.player_country();
    (void)world.set_relation(me, it->from,
                             world.relation_between(me, it->from) - OP::k_decline_relation);
  }
  state.open.erase(it);
  return true;
}

} // namespace gsg
