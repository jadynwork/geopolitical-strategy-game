// Equipment, licences and trainers on the market (market.hpp).
#include "gsg/sim/company_quality.hpp"
#include "gsg/sim/diplomacy.hpp"
#include "gsg/sim/equipment.hpp"
#include "gsg/sim/market.hpp"
#include "gsg/sim/vehicle_design.hpp"
#include "gsg/sim/world_state.hpp"
#include "market_detail.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <string_view>
#include <utility>

namespace gsg {
namespace {

using MP = MarketParams;
using detail::bump_relation;
using detail::can_pay;
using detail::pay;
using detail::tell;

constexpr std::uint64_t k_ai_gear_months = 6;  ///< between an AI country's orders
constexpr std::uint64_t k_check_days = 7;  ///< between looks at who fell out with whom

[[nodiscard]] bool modern(const EquipmentSpec& s) noexcept {
  return s.generation >= k_generation_modern;
}

/// Whether this is a type the seller builds for others: the ordinary modern
/// sets, and its own designs while they are in production.
[[nodiscard]] bool builds_for_others(const WorldState& w, std::string_view seller,
                                     const EquipmentSpec& s) {
  if (!modern(s) || !(s.maker.empty() || s.maker == seller)) return false;
  return s.maker.empty() || !find_design_spec(s.id) || design_ready(w, s.id);
}

/// Sets the seller is still building for others.
[[nodiscard]] int in_production(const WorldState& w, std::string_view seller) noexcept {
  int n = 0;
  for (const auto& o : w.market().orders) {
    if (o.seller == seller && o.day_arrives > w.forces().day() + MP::k_gear_travel_days) n += o.sets;
  }
  return n;
}

/// Sets that serve the buyer as well as `s` which it has spare or on order, by
/// type: a company uses one type for all its platoons of a kind.
[[nodiscard]] std::map<std::string_view, int> coming(const WorldState& w, std::string_view buyer,
                                                     const EquipmentSpec& s) {
  const auto serves = [&](std::string_view id) {
    const auto* e = find_equipment(id);
    return e && e->unit == s.unit && !is_upgrade(*e, s);
  };
  std::map<std::string_view, int> n;
  for (const auto& o : w.market().orders) {
    if (o.buyer == buyer && serves(o.item)) n[o.item] += o.sets;
  }
  const auto& depots = w.forces().arsenals();
  if (const auto it = depots.find(buyer); it != depots.end()) {
    for (const auto& [id, entry] : it->second) {
      if (entry.sets > 0 && serves(id)) n[id] += entry.sets;
    }
  }
  return n;
}

/// Whether its own industry can build `need` sets that serve as well as `s`.
[[nodiscard]] bool builds_as_good(const WorldState& w, std::string_view country, const EquipmentSpec& s,
                                  int need) {
  const auto choices = equipment_choices(w, country, s.unit);
  return std::any_of(choices.begin(), choices.end(), [&](const EquipmentSpec* e) {
    return !is_upgrade(*e, s) && sets_buildable(w, country, *e) >= need;
  });
}

/// The country's own companies with units of a type, in the order an AI
/// country equips them: the most experienced first.
[[nodiscard]] std::vector<const Company*> companies_with(const WorldState& w, std::string_view country,
                                                         UnitKind unit) {
  std::vector<const Company*> out;
  for (const auto& c : w.forces().companies()) {
    if (c.owner == country && c.units[static_cast<std::size_t>(unit)] > 0 && !w.market().find(c.id)) {
      out.push_back(&c);
    }
  }
  std::stable_sort(out.begin(), out.end(),
                   [](const Company* a, const Company* b) { return a->experience > b->experience; });
  return out;
}

/// The company trainers would take on: the least experienced.
[[nodiscard]] const Company* greenest_company(const WorldState& w, std::string_view country) {
  const Company* green = nullptr;
  for (const auto& c : w.forces().companies()) {
    if (c.owner != country || c.experience >= CompanyParams::k_regular || c.engagement != 0 ||
        c.training_days > 0 || !c.path.empty() || w.market().find(c.id)) {
      continue;
    }
    if (!green || c.experience < green->experience) green = &c;
  }
  return green;
}

/// Terms and anything between the two countries; `needs` is the least that
/// will do.
[[nodiscard]] GearQuote open_quote(const WorldState& w, std::string_view seller,
                                   std::string_view buyer, MarketTerms needs) {
  GearQuote q;
  q.seller = seller;
  q.buyer = buyer;
  q.terms = market_terms(w, seller, buyer, &q.block);
  if (q.block == MarketBlock::None && q.terms < needs) {
    q.block = needs == MarketTerms::Ally ? MarketBlock::NeedsAlliance : MarketBlock::NeedsPartner;
  }
  return q;
}

/// Nothing when the seller never has the item or the buyer has no use for it.
[[nodiscard]] std::optional<GearQuote> gear_quote(const WorldState& w, std::string_view seller,
                                                  std::string_view buyer, const EquipmentSpec& s,
                                                  int wanted) {
  const int free = seller == buyer || wanted <= 0 ? 0 : sets_for_sale(w, seller, s.id);
  if (wanted <= 0 || seller == buyer || (free == 0 && !exports_gear(w, seller, s))) return std::nullopt;
  const int stock = arsenal_sets(w, seller, s.id);
  GearQuote q = open_quote(w, seller, buyer, MarketTerms::Basic);
  q.item = s.id;
  q.sets = free > 0 ? std::min(wanted, free) : wanted;
  // Its depots go first (order_gear).
  const int used = std::min(q.sets, stock);
  q.price_musd = equipment_set_cost_musd(s) *
                 (used * MP::k_used_price +
                  (q.sets - used) * MP::k_gear_markup * market_price_factor(q.terms));
  q.days = MP::k_gear_travel_days + (stock < q.sets ? static_cast<std::uint64_t>(s.build_days) : 0);
  if (q.block == MarketBlock::None && free <= 0) q.block = MarketBlock::FactoriesBusy;
  if (q.block == MarketBlock::None) q.block = can_pay(w, buyer, q.price_musd);
  return q;
}

/// An AI country with little industry of its own buys one licence.
[[nodiscard]] bool wants_licence(const WorldState& w, std::string_view buyer, const EquipmentSpec& s) {
  if (has_licence(w, buyer, s.id)) return false;
  if (buyer == w.player_country()) return true;
  if (w.forces().licences().contains(buyer) || modern_capacity(w, buyer) >= MP::k_gear_lot) {
    return false;
  }
  return !companies_with(w, buyer, s.unit).empty();
}

[[nodiscard]] std::optional<GearQuote> licence_quote(const WorldState& w, std::string_view seller,
                                                     std::string_view buyer, const EquipmentSpec& s) {
  if (seller == buyer || !exports_gear(w, seller, s) || !wants_licence(w, buyer, s)) return std::nullopt;
  GearQuote q = open_quote(w, seller, buyer, MarketTerms::Ally);
  q.item = s.id;
  q.price_musd = MP::k_licence_price_sets * equipment_set_cost_musd(s);
  if (q.block == MarketBlock::None) q.block = can_pay(w, buyer, q.price_musd);
  return q;
}

[[nodiscard]] std::optional<GearQuote> trainer_quote(const WorldState& w, std::string_view seller,
                                                     std::string_view buyer, const Company* green) {
  if (seller == buyer || !green) return std::nullopt;
  GearQuote q = open_quote(w, seller, buyer, MarketTerms::Partner);
  q.company = green->id;
  q.days = MP::k_trainer_days;
  q.price_musd = green->full_troops() * MP::k_trainer_musd * market_price_factor(q.terms);
  if (q.block == MarketBlock::None && detail::at_war_with_anyone(w, seller)) q.block = MarketBlock::SellerBusy;
  if (q.block == MarketBlock::None) q.block = can_pay(w, buyer, q.price_musd);
  return q;
}

/// Open offers first: for a buyer friends and then the cheapest, for a seller
/// the most money. A tie goes to the bigger country. Locked ones follow,
/// warmest relations first.
void rank(const WorldState& w, std::vector<GearQuote>& quotes, bool selling) {
  struct Ranked {
    GearQuote quote;
    double relation;
    double mass;
  };
  std::vector<Ranked> ranked;
  ranked.reserve(quotes.size());
  for (auto& q : quotes) {
    const auto* c = w.find_country(selling ? q.buyer : q.seller);
    const double relation = w.relation_between(q.seller, q.buyer);
    ranked.push_back({std::move(q), relation, c ? c->inertia.mass : 0.0});
  }
  std::stable_sort(ranked.begin(), ranked.end(), [&](const Ranked& a, const Ranked& b) {
    const bool open = a.quote.block == MarketBlock::None;
    if (open != (b.quote.block == MarketBlock::None)) return open;
    if (!open) return a.relation != b.relation ? a.relation > b.relation : a.mass > b.mass;
    if (!selling && a.quote.terms != b.quote.terms) return a.quote.terms > b.quote.terms;
    if (a.quote.price_musd != b.quote.price_musd) {
      return (a.quote.price_musd > b.quote.price_musd) == selling;
    }
    return a.mass > b.mass;
  });
  quotes.clear();
  for (auto& r : ranked) quotes.push_back(std::move(r.quote));
}

/// Every other country's quote that there is, ranked.
template <typename Quote>
[[nodiscard]] std::vector<GearQuote> ask_everyone(const WorldState& w, bool selling, Quote&& quote) {
  std::vector<GearQuote> out;
  for (const auto& c : w.countries()) {
    if (auto q = quote(std::string_view(c.id))) out.push_back(std::move(*q));
  }
  rank(w, out, selling);
  return out;
}

/// The other side of a deal went through: a little goodwill.
void warm(WorldState& w, std::string_view a, std::string_view b) {
  bump_relation(w, a, b, DiplomacyParams::k_deal_relation_bonus);
}

/// Checks a quote again just before the money moves.
[[nodiscard]] bool settle(WorldState& w, const std::optional<GearQuote>& q, MarketBlock* block) {
  const MarketBlock why = q ? q->block : MarketBlock::NothingToSell;
  if (block) *block = why;
  if (why != MarketBlock::None) return false;
  auto* buyer = w.find_country(q->buyer);
  auto* seller = w.find_country(q->seller);
  if (!buyer || !seller) return false;
  pay(w, *buyer, *seller, q->price_musd);
  warm(w, q->seller, q->buyer);
  return true;
}

void receive(WorldState& w, const GearOrder& o) {
  (void)add_to_arsenal(w, o.buyer, o.item, o.sets, /*bought=*/true);
  auto& sources = w.market().sources[o.buyer];
  const auto it = std::find_if(sources.begin(), sources.end(), [&](const GearSource& g) {
    return g.seller == o.seller && g.item == o.item;
  });
  if (it == sources.end()) {
    sources.push_back({o.seller, o.item, o.sets, false, 0});
  } else {
    it->sets += o.sets;
  }
}

/// Orders that are due arrive, unless the two fell out on the way.
void deliver_orders(WorldState& w) {
  const auto day = w.forces().day();
  auto& orders = w.market().orders;
  for (std::size_t i = 0; i < orders.size();) {
    if (orders[i].day_arrives > day) {
      ++i;
      continue;
    }
    const GearOrder o = orders[i];
    orders.erase(orders.begin() + static_cast<std::ptrdiff_t>(i));
    auto* buyer = w.find_country(o.buyer);
    auto* seller = w.find_country(o.seller);
    if (!buyer || !seller) continue;
    const bool closed = market_terms(w, o.seller, o.buyer) == MarketTerms::Closed;
    if (closed) {
      pay(w, *seller, *buyer, o.price_musd);
      (void)add_to_arsenal(w, o.seller, o.item, o.sets);
    } else {
      receive(w, o);
    }
    tell(w, {day, o.item, o.seller, o.buyer,
             closed ? MarketNews::How::Cancelled : MarketNews::How::Delivered});
  }
}

/// Sellers that would not deal with a buyer any more send it no parts either.
void check_sources(WorldState& w) {
  const auto day = w.forces().day();
  auto& all = w.market().sources;
  for (auto it = all.begin(); it != all.end();) {
    const std::string& buyer = it->first;
    const bool gone = !w.find_country(buyer);
    std::erase_if(it->second, [&](const GearSource& g) {
      return gone || equipment_held(w, buyer, g.item) == 0;
    });
    for (auto& g : it->second) {
      const bool closed = w.find_country(g.seller) &&
                          market_terms(w, g.seller, buyer) == MarketTerms::Closed;
      if (closed && !g.cut) {
        g.day_cut = day;
        tell(w, {day, g.item, g.seller, buyer, MarketNews::How::PartsCut});
      }
      g.cut = closed;
    }
    it = it->second.empty() ? all.erase(it) : std::next(it);
  }
}

} // namespace

int export_capacity(const WorldState& w, std::string_view country) noexcept {
  const auto* c = w.find_country(country);
  if (!c || !c->inertia.seeded) return 0;
  // Its own industry only: a licence is to build for oneself.
  const auto& n = c->inertia;
  const int sets = static_cast<int>(CompanyParams::k_modern_sets * n.industrial_depth * n.mass * n.mass);
  if (sets < MP::k_export_capacity) return 0;
  return std::max(MP::k_gear_lot, static_cast<int>(sets * MP::k_export_share));
}

bool exports_gear(const WorldState& w, std::string_view seller, const EquipmentSpec& s) {
  return builds_for_others(w, seller, s) && export_capacity(w, seller) > 0;
}

std::vector<const EquipmentSpec*> gear_on_market(const WorldState& w, UnitKind unit) {
  std::vector<const EquipmentSpec*> out;
  for (const auto& s : equipment_catalogue()) {
    if (modern(s) && s.unit == unit) out.push_back(&s);
  }
  for (const auto& d : w.forces().designs()) {
    const auto* s = find_design_spec(d.id);
    if (s && modern(*s) && s->unit == unit && design_ready(w, d.id)) out.push_back(s);
  }
  std::stable_sort(out.begin(), out.end(), [](const auto* a, const auto* b) {
    return a->attack + a->defense > b->attack + b->defense;
  });
  return out;
}

int sets_for_sale(const WorldState& w, std::string_view seller, std::string_view item) noexcept {
  const auto* s = find_equipment(item);
  if (!s) return 0;
  // An AI country that does not export keeps what is in its depots.
  int n = seller == w.player_country() || export_capacity(w, seller) > 0
              ? arsenal_sets(w, seller, item)
              : 0;
  if (builds_for_others(w, seller, *s)) {
    n += std::max(0, export_capacity(w, seller) - in_production(w, seller));
  }
  return n;
}

int sets_wanted(const WorldState& w, std::string_view buyer, std::string_view item) {
  const auto* s = find_equipment(item);
  if (!s) return 0;
  if (buyer == w.player_country()) return MP::k_gear_lot;
  // What it has coming goes to its best companies. The first one left without
  // is who it shops for, so an order is never for more than one company.
  auto spare = coming(w, buyer, *s);
  for (const auto* c : companies_with(w, buyer, s->unit)) {
    if (!is_upgrade(company_equipment(*c, s->unit), *s)) continue;
    const int units = c->units[static_cast<std::size_t>(s->unit)];
    const auto ready = std::find_if(spare.begin(), spare.end(), [&](const auto& t) { return t.second >= units; });
    if (ready != spare.end()) {
      ready->second -= units;
      continue;
    }
    const int need = units - spare[s->id];
    // What its own industry can build it does not buy.
    return modern(*s) && builds_as_good(w, buyer, *s, need) ? 0 : need;
  }
  return 0;
}

std::vector<GearQuote> gear_sellers(const WorldState& w, std::string_view buyer, std::string_view item) {
  const auto* s = find_equipment(item);
  const int wanted = s ? sets_wanted(w, buyer, item) : 0;
  if (wanted == 0) return {};
  return ask_everyone(w, false, [&](std::string_view seller) {
    return gear_quote(w, seller, buyer, *s, wanted);
  });
}

std::vector<GearQuote> gear_buyers(const WorldState& w, std::string_view seller, std::string_view item) {
  const auto* s = find_equipment(item);
  if (!s || (arsenal_sets(w, seller, item) == 0 && !exports_gear(w, seller, *s))) return {};
  return ask_everyone(w, true, [&](std::string_view buyer) {
    return gear_quote(w, seller, buyer, *s, sets_wanted(w, buyer, item));
  });
}

bool order_gear(WorldState& w, std::string_view seller, std::string_view buyer, std::string_view item,
                MarketBlock* block) {
  const auto* s = find_equipment(item);
  const auto q = s ? gear_quote(w, seller, buyer, *s, sets_wanted(w, buyer, item)) : std::nullopt;
  if (!settle(w, q, block)) return false;
  // Spare sets go first; the rest are built, at the seller's cost.
  const int stock = std::min(q->sets, arsenal_sets(w, q->seller, q->item));
  if (stock > 0) (void)take_from_arsenal(w, q->seller, q->item, stock);
  const double cost = (q->sets - stock) * equipment_set_cost_musd(*s) * money_per_musd(w, q->seller);
  auto* maker = w.find_country(q->seller);
  maker->treasury -= cost;
  maker->period.trade -= cost;
  maker->period.deals -= cost;
  w.market().orders.push_back(
      {q->seller, q->buyer, q->item, q->sets, q->price_musd, w.forces().day() + q->days});
  // Arming a country at war makes its enemies angry.
  std::vector<std::string> enemies;
  for (const auto& c : w.countries()) {
    if (c.id != q->seller && w.at_war(q->buyer, c.id)) enemies.push_back(c.id);
  }
  for (const auto& e : enemies) bump_relation(w, q->seller, e, -MP::k_arming_enemy_relation);
  return true;
}

std::vector<GearQuote> licence_sellers(const WorldState& w, std::string_view buyer, std::string_view item) {
  const auto* s = find_equipment(item);
  if (!s) return {};
  return ask_everyone(w, false,
                      [&](std::string_view seller) { return licence_quote(w, seller, buyer, *s); });
}

std::vector<GearQuote> licence_buyers(const WorldState& w, std::string_view seller, std::string_view item) {
  const auto* s = find_equipment(item);
  if (!s) return {};
  return ask_everyone(w, true,
                      [&](std::string_view buyer) { return licence_quote(w, seller, buyer, *s); });
}

bool buy_licence(WorldState& w, std::string_view seller, std::string_view buyer, std::string_view item,
                 MarketBlock* block) {
  const auto* s = find_equipment(item);
  const auto q = s ? licence_quote(w, seller, buyer, *s) : std::nullopt;
  return settle(w, q, block) && grant_licence(w, q->buyer, q->item);
}

std::vector<GearQuote> trainer_sellers(const WorldState& w, std::string_view buyer) {
  const auto* green = greenest_company(w, buyer);
  if (!green) return {};
  return ask_everyone(w, false, [&](std::string_view seller) {
    return trainer_company(w, seller) ? trainer_quote(w, seller, buyer, green) : std::nullopt;
  });
}

std::vector<GearQuote> trainer_buyers(const WorldState& w, std::string_view seller) {
  if (!trainer_company(w, seller)) return {};
  return ask_everyone(w, true, [&](std::string_view buyer) {
    return trainer_quote(w, seller, buyer, greenest_company(w, buyer));
  });
}

bool hire_trainers(WorldState& w, std::string_view seller, std::string_view buyer, MarketBlock* block) {
  const auto from = trainer_company(w, seller);
  const auto q = from ? trainer_quote(w, seller, buyer, greenest_company(w, buyer)) : std::nullopt;
  if (!settle(w, q, block)) return false;
  w.forces().find_company(from)->training_days = MP::k_trainer_days;
  (void)train_to_regular(w, q->company, MP::k_trainer_gain);
  if (auto* c = w.forces().find_company(q->company)) c->training_days = MP::k_trainer_days;
  return true;
}

std::uint32_t trainer_company(const WorldState& w, std::string_view country) noexcept {
  const Company* pick = nullptr;
  for (const auto& c : w.forces().companies()) {
    if (c.owner != country || c.experience < MP::k_trainer_experience || c.engagement != 0 ||
        c.training_days > 0 || !c.path.empty() || w.market().find(c.id)) {
      continue;
    }
    if (!pick || c.experience < pick->experience) pick = &c;
  }
  return pick ? pick->id : 0;
}

int green_companies(const WorldState& w, std::string_view country) noexcept {
  int n = 0;
  for (const auto& c : w.forces().companies()) {
    if (c.owner == country && c.experience < CompanyParams::k_regular && !w.market().find(c.id)) ++n;
  }
  return n;
}

double parts_supply(const WorldState& w, std::string_view owner, std::string_view item) noexcept {
  const auto& all = w.market().sources;
  const auto it = all.find(owner);
  if (it == all.end()) return 1.0;
  const auto day = w.forces().day();
  double starved = 0.0;
  for (const auto& g : it->second) {
    if (!g.cut || g.item != item) continue;
    const double since = day > g.day_cut ? static_cast<double>(day - g.day_cut) : 0.0;
    starved += g.sets * std::min(1.0, since / std::max(1.0, MP::k_parts_days));
  }
  // Whoever holds a licence makes the parts itself.
  if (!(starved > 0.0) || has_licence(w, owner, item)) return 1.0;
  const int held = equipment_held(w, owner, item);
  return held > 0 ? 1.0 - MP::k_parts_loss * std::min(1.0, starved / held) : 1.0;
}

namespace detail {

void deliver_gear(WorldState& w) {
  deliver_orders(w);
  if (w.forces().day() % k_check_days == 0) check_sources(w);
}

void ai_buy_gear(WorldState& w) {
  const std::string player = w.player_country();
  // The dearest unit type first, and in each the best there is.
  std::vector<UnitKind> units;
  for (std::size_t k = 0; k < k_unit_kind_count; ++k) units.push_back(static_cast<UnitKind>(k));
  std::stable_sort(units.begin(), units.end(), [](UnitKind a, UnitKind b) {
    return equipment_of(a, k_generation_modern).cost_musd > equipment_of(b, k_generation_modern).cost_musd;
  });
  std::vector<const EquipmentSpec*> designs;
  for (const auto unit : units) {
    const auto on_sale = gear_on_market(w, unit);
    designs.insert(designs.end(), on_sale.begin(), on_sale.end());
  }
  std::vector<std::string> buyers;
  // Each country shops for equipment twice a year, not all in one month.
  const auto month = w.forces().day() / MP::k_ai_days;
  for (std::size_t i = 0; i < w.countries().size(); ++i) {
    const auto& c = w.countries()[i];
    if (c.id != player && (month + i) % k_ai_gear_months == 0) buyers.push_back(c.id);
  }
  for (const auto& buyer : buyers) {
    // The first offer it can afford. The player's own sales are the player's
    // to make.
    const auto pick = [&](const std::vector<GearQuote>& quotes, int sets = 0) -> const GearQuote* {
      for (const auto& q : quotes) {
        if (q.block != MarketBlock::None) return nullptr;
        if (q.seller != player && q.sets >= sets) return &q;
      }
      return nullptr;
    };
    for (const auto* s : designs) {
      const auto quotes = gear_sellers(w, buyer, s->id);
      // Fewer than the company needs would lie in a depot.
      if (const auto* q = pick(quotes, sets_wanted(w, buyer, s->id))) {
        (void)order_gear(w, q->seller, buyer, s->id);
        break;  // one order a visit
      }
    }
    for (const auto* s : designs) {
      if (!wants_licence(w, buyer, *s)) continue;
      const auto quotes = licence_sellers(w, buyer, s->id);
      if (const auto* q = pick(quotes)) {
        (void)buy_licence(w, q->seller, buyer, s->id);
        break;
      }
    }
    const auto teams = trainer_sellers(w, buyer);
    if (const auto* q = pick(teams)) (void)hire_trainers(w, q->seller, buyer);
  }
}

} // namespace detail
} // namespace gsg
