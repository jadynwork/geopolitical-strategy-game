// The market's rules, prices and contracts (market.hpp).
#include "gsg/sim/market.hpp"

#include "market_detail.hpp"
#include "gsg/sim/diplomacy.hpp"
#include "gsg/sim/equipment.hpp"
#include "gsg/sim/world_state.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <unordered_map>
#include <utility>

namespace gsg {

namespace detail {

using EP = EconomyParams;

bool at_war_with_anyone(const WorldState& world, std::string_view country) {
  return world.at_war_with_anyone(country);
}

bool fights_friend(const WorldState& world, std::string_view seller,
                                 std::string_view buyer) {
  if (!world.at_war_with_anyone(buyer)) return false;
  return std::any_of(world.countries().begin(), world.countries().end(), [&](const auto& o) {
    return o.id != seller && world.at_war(buyer, o.id) &&
           (world.allied(seller, o.id) ||
            world.relation_between(seller, o.id) >= EP::k_relation_friendly_threshold);
  });
}

void bump_relation(WorldState& world, std::string_view a, std::string_view b, double delta) {
  (void)world.set_relation(a, b, world.relation_between(a, b) + delta);
}

void pay(WorldState& world, CountryState& from, CountryState& to, double musd) {
  const double cost = musd * money_per_musd(world, from.id);
  const double income = musd * money_per_musd(world, to.id);
  from.treasury -= cost;
  from.period.trade -= cost;
  from.period.deals -= cost;
  to.treasury += income;
  to.period.trade += income;
  to.period.deals += income;
}

MarketBlock can_pay(const WorldState& world, std::string_view buyer, double musd) {
  const auto* b = world.find_country(buyer);
  const double times = buyer == world.player_country() ? 1.0 : MarketParams::k_ai_hire_reserve;
  return b && b->treasury >= musd * times * money_per_musd(world, buyer) ? MarketBlock::None
                                                                        : MarketBlock::BuyerBroke;
}

void tell(WorldState& world, MarketNews news) {
  const auto& me = world.player_country();
  if (news.seller != me && news.buyer != me) return;
  auto& state = world.market();
  state.news.push_back(std::move(news));
  if (state.news.size() > MarketState::k_news_keep) state.news.erase(state.news.begin());
}

} // namespace detail

namespace {

using MP = MarketParams;
using detail::at_war_with_anyone;
using detail::bump_relation;
using detail::pay;
using detail::tell;

[[nodiscard]] int companies_of(const WorldState& world, std::string_view country) {
  const auto& cs = world.forces().companies();
  return static_cast<int>(
      std::count_if(cs.begin(), cs.end(), [&](const Company& c) { return c.owner == country; }));
}

[[nodiscard]] int hired_by(const WorldState& world, std::string_view country) {
  const auto& hired = world.market().hired;
  return static_cast<int>(std::count_if(
      hired.begin(), hired.end(), [&](const HiredCompany& h) { return h.hirer == country; }));
}

/// In shape to go abroad.
[[nodiscard]] bool fit_to_hire(const Company& c) noexcept {
  return c.engagement == 0 && c.training_days == 0 && c.path.empty() && c.fleet == 0 &&
         c.strength01() >= MP::k_hire_min_strength;
}

[[nodiscard]] double hire_fee_musd(const Company& c, MarketTerms terms) noexcept {
  const double skill = 1.0 + std::clamp(c.experience, 0.0, 1.0);
  double cost = 0.0;
  for (std::size_t k = 0; k < k_unit_kind_count; ++k) {
    if (c.units[k] > 0) cost += c.units[k] * company_equipment(c, static_cast<UnitKind>(k)).cost_musd;
  }
  return cost * MP::k_hire_fee_share * skill * market_price_factor(terms);
}

/// What a seller has to say to a buyer, worked out once for all its companies.
struct SellerView {
  MarketTerms terms{MarketTerms::Closed};
  MarketBlock block{MarketBlock::None};
};

[[nodiscard]] SellerView troop_seller(const WorldState& world, std::string_view seller,
                                      std::string_view buyer) {
  SellerView v;
  v.terms = market_terms(world, seller, buyer, &v.block);
  if (v.terms == MarketTerms::Closed) return v;
  if (v.terms == MarketTerms::Basic) {
    v.block = MarketBlock::NeedsPartner;
  } else if (companies_of(world, seller) < 2 || at_war_with_anyone(world, seller)) {
    v.block = MarketBlock::SellerBusy;
  }
  return v;
}

/// What stops the buyer itself, whoever sells.
[[nodiscard]] MarketBlock buyer_limit(const WorldState& world, std::string_view buyer,
                                      double fee_musd) {
  if (hired_by(world, buyer) >= MP::k_hire_max) return MarketBlock::TooMany;
  return detail::can_pay(world, buyer, fee_musd);
}

/// Where a company can stand in a country: this region if the country holds
/// it, else its capital, else any region it holds. Empty when it has none.
[[nodiscard]] std::string region_in(const WorldState& world, const CountryState& country,
                                    std::string_view first) {
  const auto held = [&](std::string_view id) {
    return std::any_of(world.regions().begin(), world.regions().end(), [&](const RegionState& r) {
      return r.id == id && r.country == country.id && !r.rebelling;
    });
  };
  if (held(first)) return std::string(first);
  if (held(country.capital_region)) return country.capital_region;
  for (const auto& r : world.regions()) {
    if (r.country == country.id && !r.rebelling) return r.id;
  }
  return {};
}

/// Moves a company to another owner's ground, with its orders cleared.
void transfer(Company& c, std::string_view owner, std::string region) {
  c.owner = std::string(owner);
  c.favored = false;  // that was the other owner's choice
  c.region = std::move(region);
  c.path.clear();
  c.progress_km = 0.0;
  c.order = CompanyOrder::Hold;
  c.site_region.clear();
  c.site_moving = false;
  c.fleet = 0;
  c.sea_target.clear();
  c.training_days = MP::k_hire_travel_days;
}

/// Takes the company home. False while it is fighting, or when its country
/// holds no ground to go back to (it then stays with the hirer).
[[nodiscard]] bool go_home(WorldState& world, const HiredCompany& h, MarketNews::How how) {
  auto* c = world.forces().find_company(h.company);
  if (!c || c->engagement != 0) return false;
  if (const auto* home = world.find_country(h.home)) {
    if (auto region = region_in(world, *home, h.home_region); !region.empty()) {
      transfer(*c, h.home, std::move(region));
      tell(world, {world.forces().day(), c->name, h.home, h.hirer, how});
    }
  }
  return true;
}

void end_contracts(WorldState& world) {
  auto& hired = world.market().hired;
  const std::uint64_t day = world.forces().day();
  for (auto it = hired.begin(); it != hired.end();) {
    const auto* c = world.forces().find_company(it->company);
    if (!c) {  // wiped out
      bump_relation(world, it->home, it->hirer, -MP::k_hire_loss_relation);
      tell(world, {day, it->name, it->home, it->hirer, MarketNews::How::Lost});
      it = hired.erase(it);
      continue;
    }
    const bool closed = market_terms(world, it->home, it->hirer) == MarketTerms::Closed;
    if ((closed || day >= it->day_ends) &&
        go_home(world, *it, closed ? MarketNews::How::CalledHome : MarketNews::How::Ended)) {
      auto* home = world.find_country(it->home);
      auto* hirer = world.find_country(it->hirer);
      if (home && hirer && day < it->day_ends) {
        pay(world, *home, *hirer,
            it->fee_musd * static_cast<double>(it->day_ends - day) / static_cast<double>(MP::k_hire_days));
      }
      it = hired.erase(it);
      continue;
    }
    ++it;
  }
}

/// AI countries short of a good buy it from the cheapest seller. The player's
/// goods are not taken without asking: those deals come as offers.
void ai_buy_goods(WorldState& world) {
  const auto& player = world.player_country();
  GoodsBook book = goods_book(world);
  const auto& countries = world.countries();
  for (std::size_t b = 0; b < countries.size(); ++b) {
    if (countries[b].id == player) continue;
    for (std::size_t g = 0; g < GoodsBook::k_goods; ++g) {
      const auto& row = book.rows[b];
      if (!(row.use[g] > 0.0) || row.stock[g] >= row.use[g] * MP::k_ai_goods_days) continue;
      const auto good = static_cast<DealGood>(g);
      const double smallest = smallest_deal(book, b, good);
      std::size_t best = countries.size();
      double best_price = 0.0;
      for (std::size_t s = 0; s < countries.size(); ++s) {
        if (s == b || countries[s].id == player || book.rows[s].spare[g] < smallest) continue;
        if (goods_block(world, countries[s].id, countries[b].id) != MarketBlock::None) continue;
        const ResourceDeal deal = plan_resource_deal(world, book, s, b, good);
        if (deal.quantity < smallest ||
            deal.price * MP::k_ai_goods_reserve > countries[b].treasury) continue;
        const double price = deal.price / deal.quantity;
        if (best == countries.size() || price < best_price) {
          best = s;
          best_price = price;
        }
      }
      if (best < countries.size() &&
          carry_out_deal(world, countries[best].id, countries[b].id, good)) {
        book = goods_book(world);
      }
    }
  }
}

/// AI countries at war hire the best company a friend will lend them, one at
/// a time. The player's companies are only lent by the player.
void ai_hire(WorldState& world) {
  const std::string player = world.player_country();
  std::vector<std::string> buyers;
  for (const auto& c : world.countries()) {
    if (c.id != player && hired_by(world, c.id) == 0 && wants_troops(world, c.id)) {
      buyers.push_back(c.id);
    }
  }
  for (const auto& buyer : buyers) {
    std::uint32_t best = 0;
    double best_power = 0.0;
    for (int r = 0; r <= static_cast<int>(CompanyRole::AntiTank); ++r) {
      for (const auto& q : hire_quotes(world, buyer, static_cast<CompanyRole>(r))) {
        if (q.block != MarketBlock::None) break;  // open ones come first
        const auto* c = world.forces().find_company(q.company);
        if (q.seller == player || !c) continue;
        if (const double power = company_power(*c); power > best_power) {
          best = q.company;
          best_power = power;
        }
      }
    }
    if (best != 0) (void)hire_company(world, buyer, best);
  }
}

} // namespace

const HiredCompany* MarketState::find(std::uint32_t company) const noexcept {
  const auto it = std::find_if(hired.begin(), hired.end(),
                               [&](const HiredCompany& h) { return h.company == company; });
  return it == hired.end() ? nullptr : &*it;
}

MarketBlock goods_block(const WorldState& world, std::string_view seller,
                        std::string_view buyer) noexcept {
  if (world.can_trade(seller, buyer)) return MarketBlock::None;
  if (world.at_war(seller, buyer)) return MarketBlock::War;
  if (world.sanctioning(buyer, seller)) return MarketBlock::BuyerSanctions;
  if (world.sanctioning(seller, buyer)) return MarketBlock::SellerSanctions;
  return MarketBlock::Hostile;
}

MarketTerms market_terms(const WorldState& world, std::string_view seller, std::string_view buyer,
                         MarketBlock* block) {
  MarketBlock why = goods_block(world, seller, buyer);
  const bool allied = world.allied(seller, buyer);
  const double relation = world.relation_between(seller, buyer);
  if (why == MarketBlock::None && !allied &&
      (relation < MP::k_distrust_relation || world.stance_toward(seller, buyer) <= -1.0)) {
    why = MarketBlock::Distrust;
  }
  if (why == MarketBlock::None && detail::fights_friend(world, seller, buyer)) {
    why = MarketBlock::FoughtFriend;
  }
  if (block) *block = why;
  if (why != MarketBlock::None) return MarketTerms::Closed;
  if (allied) return MarketTerms::Ally;
  return world.trade_pact(seller, buyer) || relation >= MP::k_partner_relation
             ? MarketTerms::Partner
             : MarketTerms::Basic;
}

double market_price_factor(MarketTerms terms) noexcept {
  switch (terms) {
    case MarketTerms::Ally: return MP::k_ally_price;
    case MarketTerms::Partner: return 1.0;
    default: return MP::k_basic_price;
  }
}

double company_power(const Company& c) noexcept {
  double power = 0.0;
  for (std::size_t k = 0; k < k_unit_kind_count; ++k) {
    if (c.units[k] == 0) continue;
    const auto& s = company_equipment(c, static_cast<UnitKind>(k));
    power += c.units[k] * (s.attack + s.defense);
  }
  return power * c.strength01() * (0.75 + 0.5 * std::clamp(c.experience, 0.0, 1.0));
}

HireQuote hire_quote(const WorldState& world, std::string_view buyer, std::uint32_t company) {
  HireQuote q;
  q.company = company;
  const auto* c = world.forces().find_company(company);
  if (!c || c->owner == buyer || world.market().find(company)) {
    q.block = MarketBlock::NothingToSell;
    return q;
  }
  q.seller = c->owner;
  const SellerView v = troop_seller(world, q.seller, buyer);
  q.terms = v.terms;
  q.block = v.block;
  q.fee_musd = hire_fee_musd(*c, v.terms);
  if (q.block == MarketBlock::None && !fit_to_hire(*c)) q.block = MarketBlock::SellerBusy;
  if (q.block == MarketBlock::None) q.block = buyer_limit(world, buyer, q.fee_musd);
  return q;
}

std::vector<HireQuote> hire_quotes(const WorldState& world, std::string_view buyer,
                                   CompanyRole role) {
  // Each country's strongest company of this role that could go.
  std::unordered_map<std::string_view, const Company*> best;
  for (const auto& c : world.forces().companies()) {
    if (c.owner == buyer || company_role(c.units) != role || !fit_to_hire(c) ||
        world.market().find(c.id)) {
      continue;
    }
    const Company*& at = best[c.owner];
    if (!at || company_power(c) > company_power(*at)) at = &c;
  }
  struct Ranked {
    HireQuote quote;
    double value;
    double mass;  ///< the bigger country settles a tie
  };
  std::vector<Ranked> ranked;
  for (const auto& country : world.countries()) {  // the map's order is not stable
    const auto it = best.find(country.id);
    if (it == best.end()) continue;
    HireQuote q = hire_quote(world, buyer, it->second->id);
    // Open ones by price for their power, locked ones by who is closest to
    // opening up.
    const double value = q.block == MarketBlock::None
                             ? q.fee_musd / std::max(1e-9, company_power(*it->second))
                             : -world.relation_between(buyer, q.seller);
    ranked.push_back({std::move(q), value, country.inertia.mass});
  }
  std::stable_sort(ranked.begin(), ranked.end(), [](const Ranked& a, const Ranked& b) {
    const bool open_a = a.quote.block == MarketBlock::None;
    const bool open_b = b.quote.block == MarketBlock::None;
    if (open_a != open_b) return open_a;
    if (a.quote.terms != b.quote.terms) return a.quote.terms > b.quote.terms;
    return a.value != b.value ? a.value < b.value : a.mass > b.mass;
  });
  std::vector<HireQuote> out;
  out.reserve(ranked.size());
  for (auto& r : ranked) out.push_back(std::move(r.quote));
  return out;
}

bool hire_company(WorldState& world, std::string_view buyer, std::uint32_t company,
                  MarketBlock* block) {
  const HireQuote q = hire_quote(world, buyer, company);
  if (block) *block = q.block;
  auto* b = world.find_country(buyer);
  auto* s = world.find_country(q.seller);
  auto* c = world.forces().find_company(company);
  if (q.block != MarketBlock::None || !b || !s || !c) return false;
  std::string region = region_in(world, *b, b->capital_region);
  if (region.empty()) {
    if (block) *block = MarketBlock::BuyerFull;
    return false;
  }
  pay(world, *b, *s, q.fee_musd);
  world.market().hired.push_back({company, c->name, std::string(buyer), q.seller, c->region,
                                  world.forces().day() + MP::k_hire_days, q.fee_musd});
  transfer(*c, buyer, std::move(region));
  return true;
}

bool dismiss_hired(WorldState& world, std::uint32_t company) {
  auto& hired = world.market().hired;
  const auto it = std::find_if(hired.begin(), hired.end(),
                               [&](const HiredCompany& h) { return h.company == company; });
  if (it == hired.end() || !go_home(world, *it, MarketNews::How::Ended)) return false;
  hired.erase(it);
  return true;
}

bool wants_troops(const WorldState& world, std::string_view country) {
  return at_war_with_anyone(world, country);
}

void apply_market_day(WorldState& world) noexcept {
  try {
    end_contracts(world);
    detail::deliver_gear(world);
    if (world.forces().day() % MP::k_ai_days == 0) {
      detail::ai_buy_gear(world);
      ai_buy_goods(world);
      ai_hire(world);
    }
  } catch (...) {
    // Out of memory: the market stays shut today.
  }
}

} // namespace gsg
