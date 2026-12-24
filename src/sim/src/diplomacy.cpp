#include "gsg/sim/diplomacy.hpp"

#include "gsg/sim/assessment.hpp"
#include "gsg/sim/forces.hpp"
#include "gsg/sim/reputation.hpp"
#include "gsg/sim/settlement.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <unordered_map>
#include <utility>

namespace gsg {
namespace {

using DP = DiplomacyParams;
using EP = EconomyParams;

[[nodiscard]] std::string fmt(const char* format, double a) {
  char buf[96];
  std::snprintf(buf, sizeof(buf), format, a);
  return buf;
}

/// Compact amount: 950, 12.3k, 4.56M.
[[nodiscard]] std::string amount(double v) {
  const double a = std::fabs(v);
  char buf[32];
  if (a >= 1e9) {
    std::snprintf(buf, sizeof(buf), "%.2fB", v / 1e9);
  } else if (a >= 1e6) {
    std::snprintf(buf, sizeof(buf), "%.2fM", v / 1e6);
  } else if (a >= 1e4) {
    std::snprintf(buf, sizeof(buf), "%.1fk", v / 1e3);
  } else if (a >= 100.0) {
    std::snprintf(buf, sizeof(buf), "%.0f", v);
  } else {
    std::snprintf(buf, sizeof(buf), "%.1f", v);
  }
  return buf;
}

[[nodiscard]] std::string signed2(double v) { return fmt("%+.2f", v); }

[[nodiscard]] const char* relation_word(double r) noexcept {
  if (r <= EP::k_relation_hostile_threshold) return "hostile";
  if (r >= EP::k_relation_friendly_threshold) return "friendly";
  if (r < -0.15) return "cold";
  if (r > 0.15) return "warm";
  return "neutral";
}

[[nodiscard]] std::string country_name(const WorldState& world, std::string_view id) {
  if (const auto* c = world.find_country(id)) {
    return c->name.empty() ? c->id : c->name;
  }
  return std::string(id);
}

/// Why the pair cannot trade, or empty when it can.
[[nodiscard]] std::string trade_block_reason(const WorldState& world, std::string_view actor,
                                             std::string_view target) {
  if (world.at_war(actor, target)) return "At war";
  if (world.sanctioning(actor, target)) return "Your sanctions block trade";
  if (world.sanctioning(target, actor)) return "They sanction you";
  if (world.relation_between(actor, target) <= EP::k_relation_hostile_threshold) {
    return "Relations are hostile";
  }
  return {};
}

struct GoodInfo {
  double RegionState::*stock;
  double use_per_population;
  double gdp_share;
  const char* name;
};

[[nodiscard]] GoodInfo good_info(DealGood good) noexcept {
  switch (good) {
    case DealGood::Energy:
      return {&RegionState::energy, EP::k_energy_consumption_per_population,
              DP::k_energy_gdp_share, "energy"};
    case DealGood::Materials:
      return {&RegionState::materials, EP::k_materials_consumption_per_population,
              DP::k_materials_gdp_share, "materials"};
    case DealGood::Food:
    default:
      return {&RegionState::food, EP::k_food_consumption_per_population,
              DP::k_food_gdp_share, "food"};
  }
}

[[nodiscard]] bool owned_active(const RegionState& r, std::string_view country) noexcept {
  return r.country == country && !r.rebelling;
}

/// Stock the seller can spare above k_deal_seller_keep_days of its own use.
[[nodiscard]] double spare_of(const WorldState& world, std::string_view country,
                              const GoodInfo& g) noexcept {
  double spare = 0.0;
  for (const auto& r : world.regions()) {
    if (!owned_active(r, country)) continue;
    const double keep = std::max(0.0, r.population) * g.use_per_population *
                        DP::k_deal_seller_keep_days;
    spare += std::max(0.0, r.*g.stock - keep);
  }
  return spare;
}

/// Room the buyer has below k_deal_buyer_target_days of its own use.
[[nodiscard]] double room_of(const WorldState& world, std::string_view country,
                             const GoodInfo& g) noexcept {
  double room = 0.0;
  for (const auto& r : world.regions()) {
    if (!owned_active(r, country)) continue;
    const double target = std::max(0.0, r.population) * g.use_per_population *
                          DP::k_deal_buyer_target_days;
    room += std::max(0.0, target - r.*g.stock);
  }
  return room;
}

[[nodiscard]] double daily_use_of(const WorldState& world, std::string_view country,
                                  const GoodInfo& g) noexcept {
  double use = 0.0;
  for (const auto& r : world.regions()) {
    if (owned_active(r, country)) use += std::max(0.0, r.population) * g.use_per_population;
  }
  return use;
}

struct DealCheck {
  ResourceDeal deal;
  std::string reason;  ///< empty when the deal can go ahead
};

/// `actor_sells` says which side is the player for the wording.
[[nodiscard]] DealCheck check_deal(const WorldState& world, std::string_view seller,
                                   std::string_view buyer, DealGood good, bool actor_sells) {
  DealCheck out;
  out.deal = plan_resource_deal(world, seller, buyer, good);
  const GoodInfo g = good_info(good);
  if (auto block = trade_block_reason(world, seller, buyer); !block.empty()) {
    out.reason = std::move(block);
    return out;
  }
  const double buyer_use = daily_use_of(world, buyer, g);
  const double min_qty = buyer_use * DP::k_deal_min_days;
  if (!(buyer_use > 0.0)) {
    out.reason = actor_sells ? "They use no " + std::string(g.name)
                             : "You use no " + std::string(g.name);
    return out;
  }
  if (spare_of(world, seller, g) < min_qty) {
    out.reason = actor_sells ? "No spare " + std::string(g.name) + " (you keep 60 days)"
                             : "They have no spare " + std::string(g.name);
    return out;
  }
  if (room_of(world, buyer, g) < min_qty) {
    out.reason = actor_sells ? "Their " + std::string(g.name) + " stores are full"
                             : "Your " + std::string(g.name) + " stores are full";
    return out;
  }
  const auto* b = world.find_country(buyer);
  if (!b || b->treasury < out.deal.price) {
    out.reason = actor_sells ? "They cannot pay " + amount(out.deal.price)
                             : "Treasury short: costs " + amount(out.deal.price);
    return out;
  }
  return out;
}

/// Move `qty` of a good: from the seller's regions in proportion to what each
/// can spare, into the buyer's regions in proportion to each one's room.
void ship(WorldState& world, std::string_view seller, std::string_view buyer,
          const GoodInfo& g, double qty) {
  const double spare = spare_of(world, seller, g);
  const double room = room_of(world, buyer, g);
  if (!(spare > 0.0) || !(room > 0.0) || !(qty > 0.0)) return;
  for (auto& r : world.regions()) {
    if (owned_active(r, seller)) {
      const double keep = std::max(0.0, r.population) * g.use_per_population *
                          DP::k_deal_seller_keep_days;
      const double can = std::max(0.0, r.*g.stock - keep);
      r.*g.stock = std::max(0.0, r.*g.stock - qty * can / spare);
    } else if (owned_active(r, buyer)) {
      const double target = std::max(0.0, r.population) * g.use_per_population *
                            DP::k_deal_buyer_target_days;
      const double gap = std::max(0.0, target - r.*g.stock);
      r.*g.stock += qty * gap / room;
    }
  }
}

void bump_relation(WorldState& world, std::string_view a, std::string_view b, double delta) {
  (void)world.set_relation(a, b, world.relation_between(a, b) + delta);
}

/// Relation an aid package buys: its size against the recipient's economy,
/// capped per gift and smaller as relations warm.
[[nodiscard]] double aid_goodwill(const WorldState& world, std::string_view actor,
                                  std::string_view target, double aid) {
  const double received = world.convert_treasury(actor, target, aid);
  const double gdp = world.national_gdp(target);
  const double share = gdp > 0.0 ? received / gdp : 0.0;
  const double rel = world.relation_between(actor, target);
  return std::min(DP::k_aid_relation_cap, DP::k_aid_relation_per_gdp_share * share) *
         (1.0 - std::max(0.0, rel));
}

[[nodiscard]] DealGood good_of(DiploAction a) noexcept {
  switch (a) {
    case DiploAction::SellEnergy:
    case DiploAction::BuyEnergy:
      return DealGood::Energy;
    case DiploAction::SellMaterials:
    case DiploAction::BuyMaterials:
      return DealGood::Materials;
    default:
      return DealGood::Food;
  }
}

[[nodiscard]] bool is_sell(DiploAction a) noexcept {
  return a == DiploAction::SellFood || a == DiploAction::SellEnergy ||
         a == DiploAction::SellMaterials;
}

[[nodiscard]] bool is_buy(DiploAction a) noexcept {
  return a == DiploAction::BuyFood || a == DiploAction::BuyEnergy ||
         a == DiploAction::BuyMaterials;
}

}  // namespace

std::string_view diplo_group_name(DiploGroup group) noexcept {
  switch (group) {
    case DiploGroup::Relations: return "Relations";
    case DiploGroup::Trade: return "Trade";
    case DiploGroup::Alliance: return "Aid and alliance";
    case DiploGroup::Hostile: return "Pressure";
  }
  return "";
}

namespace {

/// One side of a deal: what the price and size of a shipment depend on.
struct Trader {
  std::string_view id;
  double gdp;
  double use;    ///< of the good, a day
  double spare;  ///< what it can sell
  double room;   ///< what it can store
};

[[nodiscard]] ResourceDeal price_deal(const WorldState& world, const Trader& seller,
                                      const Trader& buyer, const GoodInfo& g) {
  ResourceDeal deal;
  if (!(buyer.use > 0.0)) return deal;
  const double qty = std::min({seller.spare, buyer.room, buyer.use * DP::k_deal_max_days});
  if (!(qty > 0.0)) return deal;
  deal.quantity = qty;
  // A year of a country's use is worth gdp_share of its GDP. The two sides
  // meet halfway between what the good is worth to each (in buyer units).
  double per_unit = g.gdp_share * buyer.gdp / (buyer.use * MacroParams::k_days_per_year);
  if (seller.use > 0.0) {
    const double seller_value = world.convert_treasury(
        seller.id, buyer.id, g.gdp_share * seller.gdp / (seller.use * MacroParams::k_days_per_year));
    // But a poor country is not paid at a rich one's level.
    per_unit = std::min(0.5 * (per_unit + seller_value), DP::k_deal_seller_max_markup * seller_value);
  }
  double factor = 1.0 - EP::k_trade_relation_discount * world.relation_between(seller.id, buyer.id);
  if (world.trade_pact(seller.id, buyer.id)) factor -= DP::k_deal_pact_discount;
  factor = std::clamp(factor, EP::k_trade_price_min_factor, EP::k_trade_price_max_factor);
  deal.price = qty * per_unit * factor;
  deal.proceeds = world.convert_treasury(buyer.id, seller.id, deal.price);
  return deal;
}

}  // namespace

ResourceDeal plan_resource_deal(const WorldState& world, std::string_view seller,
                                std::string_view buyer, DealGood good) {
  const GoodInfo g = good_info(good);
  const auto trader = [&](std::string_view id) {
    return Trader{id, world.national_gdp(id), daily_use_of(world, id, g), spare_of(world, id, g),
                  room_of(world, id, g)};
  };
  return price_deal(world, trader(seller), trader(buyer), g);
}

GoodsBook goods_book(const WorldState& world) {
  const auto& countries = world.countries();
  std::unordered_map<std::string_view, std::size_t> index;
  for (std::size_t i = 0; i < countries.size(); ++i) index.emplace(countries[i].id, i);
  GoodsBook book;
  book.rows.resize(countries.size());
  std::array<GoodInfo, GoodsBook::k_goods> goods{};
  for (std::size_t i = 0; i < goods.size(); ++i) goods[i] = good_info(static_cast<DealGood>(i));
  for (const auto& r : world.regions()) {
    const auto it = index.find(r.country);
    if (it == index.end()) continue;
    if (r.rebelling) continue;
    auto& row = book.rows[it->second];
    row.gdp += std::max(0.0, r.gdp);
    for (std::size_t i = 0; i < goods.size(); ++i) {
      const GoodInfo& g = goods[i];
      const double use = std::max(0.0, r.population) * g.use_per_population;
      const double stock = r.*g.stock;
      row.stock[i] += stock;
      row.use[i] += use;
      row.spare[i] += std::max(0.0, stock - use * DP::k_deal_seller_keep_days);
      row.room[i] += std::max(0.0, use * DP::k_deal_buyer_target_days - stock);
    }
  }
  return book;
}

ResourceDeal plan_resource_deal(const WorldState& world, const GoodsBook& book,
                                std::size_t seller, std::size_t buyer, DealGood good) {
  const auto at = static_cast<std::size_t>(good);
  if (seller >= book.rows.size() || buyer >= book.rows.size() || at >= GoodsBook::k_goods) {
    return {};
  }
  const auto trader = [&](std::size_t i) {
    const auto& row = book.rows[i];
    return Trader{world.countries()[i].id, row.gdp, row.use[at], row.spare[at], row.room[at]};
  };
  return price_deal(world, trader(seller), trader(buyer), good_info(good));
}

double smallest_deal(const GoodsBook& book, std::size_t buyer, DealGood good) noexcept {
  return book.rows[buyer].use[static_cast<std::size_t>(good)] * DP::k_deal_min_days;
}

double daily_use_of(const WorldState& world, std::string_view country, DealGood good) noexcept {
  return daily_use_of(world, country, good_info(good));
}

bool resource_deal_open(const WorldState& world, std::string_view seller, std::string_view buyer,
                        DealGood good) {
  return check_deal(world, seller, buyer, good, true).reason.empty();
}

bool carry_out_deal(WorldState& world, std::string_view seller, std::string_view buyer,
                    DealGood good) {
  const ResourceDeal deal = plan_resource_deal(world, seller, buyer, good);
  auto* s = world.find_country(seller);
  auto* b = world.find_country(buyer);
  if (!s || !b || !(deal.quantity > 0.0) || b->treasury < deal.price) {
    return false;
  }
  const double goodwill = deal_goodwill(world, seller, buyer, good);
  ship(world, seller, buyer, good_info(good), deal.quantity);
  b->treasury -= deal.price;
  b->period.trade -= deal.price;
  b->period.deals -= deal.price;
  s->treasury += deal.proceeds;
  s->period.trade += deal.proceeds;
  s->period.deals += deal.proceeds;
  bump_relation(world, seller, buyer, goodwill);
  return true;
}

double deal_goodwill(const WorldState& world, std::string_view seller, std::string_view buyer,
                     DealGood good) {
  const GoodInfo g = good_info(good);
  const double qty = plan_resource_deal(world, seller, buyer, good).quantity;
  const double room = room_of(world, buyer, g);
  if (!(qty > 0.0) || !(room > 0.0)) return 0.0;
  // The goods are spread by room, as ship() does.
  double filled = 0.0;
  for (const auto& r : world.regions()) {
    if (!owned_active(r, buyer)) continue;
    const double use = std::max(0.0, r.population) * g.use_per_population;
    const double gap = std::max(0.0, use * DP::k_deal_buyer_target_days - r.*g.stock);
    const double shortage = std::max(0.0, use * DP::k_deal_seller_keep_days - r.*g.stock);
    filled += std::min(shortage, qty * gap / room);
  }
  return DP::k_deal_relation_bonus * std::clamp(filled / qty, 0.0, 1.0);
}

int max_outreach(const WorldState& world, std::string_view country) noexcept {
  const auto* c = world.find_country(country);
  return c ? static_cast<int>(std::lround(DP::k_outreach_base +
                                          DP::k_outreach_mass *
                                              std::clamp(c->inertia.mass, 0.0, 1.0)))
           : 0;
}

int running_outreach(const WorldState& world, std::string_view country) noexcept {
  int count = 0;
  for (const auto& c : world.countries()) {
    if (world.stance_toward(country, c.id) > 0.0 && !world.allied(country, c.id)) ++count;
  }
  return count;
}

bool form_alliance(WorldState& world, std::string_view a, std::string_view b) {
  for (const auto& [from, toward] : {std::pair{a, b}, std::pair{b, a}}) {
    (void)world.set_stance(from, toward, std::max(world.stance_toward(from, toward),
                                                  EP::k_relation_friendly_threshold));
  }
  return world.set_alliance(a, b, true);
}

std::string relation_summary(const WorldState& world, std::string_view actor,
                             std::string_view target) {
  const double r = world.relation_between(actor, target);
  std::string s = "Relations " + signed2(r) + " (" + relation_word(r) + ")";
  if (world.at_war(actor, target)) s += "  |  At war";
  if (world.allied(actor, target)) s += "  |  Allied";
  if (world.trade_pact(actor, target)) s += "  |  Trade agreement";
  if (world.sanctioning(actor, target)) s += "  |  You sanction them";
  if (world.sanctioning(target, actor)) s += "  |  They sanction you";
  // Why the other side leans the way it does (its monthly assessment).
  if (target != world.player_country()) {
    const double view = world.stance_toward(target, actor);
    if (view != 0.0) {
      const PairAssessment a = assess_pair(world, target, actor);
      s += "  |  Their stance " + signed2(view);
      if (a.reason != StanceReason::None) {
        s += " (" + std::string(stance_reason_name(a.reason)) + ")";
      }
    }
  }
  return s;
}

double aid_amount(const WorldState& world, std::string_view actor) {
  const auto* c = world.find_country(actor);
  if (!c) return 0.0;
  double want = DP::k_aid_gdp_share * world.national_gdp(actor);
  if (!(world.usd_per_gdp_unit(actor) > 0.0)) want = std::max(DP::k_aid_min, want);
  return std::min(want, std::max(0.0, c->treasury));
}

double aid_on_request(const WorldState& world, std::string_view actor, std::string_view target) {
  const double mine = world.national_gdp(actor);
  const double theirs = world.convert_treasury(target, actor, world.national_gdp(target));
  if (!(mine > 0.0) || theirs < DP::k_ask_size * mine) return 0.0;
  return std::min({DP::k_ask_gdp_share * mine, DP::k_aid_gdp_share * theirs,
                   DP::k_ask_max_musd * money_per_musd(world, actor)});
}

std::vector<DiploOption> diplomacy_options(const WorldState& world, std::string_view actor,
                                           std::string_view target) {
  std::vector<DiploOption> out;
  if (actor == target || !world.find_country(actor) || !world.find_country(target)) {
    return out;
  }
  const double rel = world.relation_between(actor, target);
  const double my_stance = world.stance_toward(actor, target);
  const double their_stance = world.stance_toward(target, actor);
  const bool war = world.at_war(actor, target);
  const bool allied = world.allied(actor, target);
  const bool pact = world.trade_pact(actor, target);
  const std::string block = trade_block_reason(world, actor, target);
  const double stance_rate = EP::k_relation_stance_step * MacroParams::k_days_per_year;

  auto add = [&](DiploAction a, DiploGroup g, std::string label, bool ok, std::string detail) {
    out.push_back(DiploOption{a, g, std::move(label), ok, std::move(detail)});
  };

  // Relations.
  if (my_stance <= 0.0) {
    const double goal = 0.5 * (1.0 + their_stance);
    const int most = max_outreach(world, actor);
    const bool busy = running_outreach(world, actor) >= most;
    add(DiploAction::ImproveRelations, DiploGroup::Relations, "Improve relations", !war && !busy,
        war    ? std::string("At war: make peace first")
        : busy ? "Your diplomats can only work on " + std::to_string(most) + " countries at once"
               : "Drifts toward " + signed2(goal) + " at " + fmt("%.2f", stance_rate) + "/yr");
  }
  if (my_stance != 0.0) {
    add(DiploAction::StopImproving, DiploGroup::Relations,
        my_stance > 0.0 ? "Stop improving relations" : "Stop denouncing", true,
        allied ? "Your stance back to neutral; ends the alliance"
               : "Your stance back to neutral");
  }
  if (my_stance >= 0.0) {
    add(DiploAction::Denounce, DiploGroup::Relations, "Denounce", true,
        "Relations drift down " + fmt("%.2f", stance_rate) + "/yr; breaks alliance");
  }

  // Trade. With an agreement the relation heads for the lifted mean of both
  // stances; an AI partner also warms its own stance for the agreement.
  const double their_pact_stance =
      target == world.player_country()
          ? their_stance
          : std::clamp(their_stance + AssessmentParams::k_trade_pact,
                       -AssessmentParams::k_stance_max, AssessmentParams::k_stance_max);
  const double pact_goal = pact_relation_target(0.5 * (my_stance + their_pact_stance));
  if (pact) {
    add(DiploAction::CancelTradePact, DiploGroup::Trade, "Cancel trade agreement", true,
        "Relations " + signed2(-EP::k_pact_cancel_penalty) + "; lose " +
            amount(world.trade_pact_yearly_income(actor, target)) + "/yr income");
  } else {
    std::string why = block;
    // The other side weighs the relation and its own stance toward the actor
    // (an AI that depends on or trusts the actor courts the deal).
    const double willing = rel + 0.5 * their_stance;
    if (why.empty() && willing <= EP::k_pact_accept_relation) {
      why = "They refuse: relations " + signed2(rel) + ", their stance " +
            signed2(their_stance);
    }
    add(DiploAction::ProposeTradePact, DiploGroup::Trade, "Propose trade agreement",
        why.empty(),
        why.empty() ? "+" + amount(world.trade_pact_yearly_income(actor, target)) +
                          "/yr to you; relations toward " + signed2(pact_goal)
                    : why);
  }
  static constexpr struct {
    DiploAction action;
    DealGood good;
    bool sell;
    const char* label;
  } k_deals[] = {
      {DiploAction::SellFood, DealGood::Food, true, "Sell food"},
      {DiploAction::SellEnergy, DealGood::Energy, true, "Sell energy"},
      {DiploAction::SellMaterials, DealGood::Materials, true, "Sell materials"},
      {DiploAction::BuyFood, DealGood::Food, false, "Buy food"},
      {DiploAction::BuyEnergy, DealGood::Energy, false, "Buy energy"},
      {DiploAction::BuyMaterials, DealGood::Materials, false, "Buy materials"},
  };
  for (const auto& d : k_deals) {
    const auto check = d.sell ? check_deal(world, actor, target, d.good, true)
                              : check_deal(world, target, actor, d.good, false);
    const bool ok = check.reason.empty();
    std::string detail;
    if (ok) {
      detail = std::string(d.sell ? "Ship " : "Get ") + amount(check.deal.quantity) + " " +
               good_info(d.good).name +
               (d.sell ? " for +" + amount(check.deal.proceeds)
                       : " for -" + amount(check.deal.price));
      const double goodwill = d.sell ? deal_goodwill(world, actor, target, d.good)
                                     : deal_goodwill(world, target, actor, d.good);
      if (goodwill >= 0.005) detail += ", relations " + signed2(goodwill);
    } else {
      detail = check.reason;
    }
    add(d.action, DiploGroup::Trade, d.label, ok, std::move(detail));
  }

  // Aid and alliance.
  {
    const double aid = aid_amount(world, actor);
    const bool ok = aid > 0.0;
    add(DiploAction::SendAid, DiploGroup::Alliance, "Send aid", ok,
        ok ? "Give " + amount(aid) + " from treasury, relations " +
                 signed2(aid_goodwill(world, actor, target, aid))
           : std::string("Treasury is empty"));
  }
  if (const double aid = aid_on_request(world, actor, target); aid > 0.0) {
    std::string why = block;
    if (why.empty() && rel < DP::k_ask_relation) {
      why = "They refuse: relations " + signed2(rel) + ", need " + signed2(DP::k_ask_relation);
    } else if (why.empty() && world.find_country(target)->treasury <
                                  world.convert_treasury(actor, target, aid)) {
      why = "They cannot spare the money";
    } else if (why.empty() &&
               world.find_country(actor)->government.political_capital < DP::k_ask_capital) {
      why = "Not enough political capital";
    }
    add(DiploAction::AskForAid, DiploGroup::Alliance, "Ask for aid", why.empty(),
        why.empty() ? "Get " + amount(aid) + ", relations " + signed2(-DP::k_ask_relation_cost)
                    : why);
  }
  if (allied) {
    add(DiploAction::LeaveAlliance, DiploGroup::Alliance, "Leave alliance", true,
        "Ends the alliance; your stance back to neutral");
  } else {
    std::string why;
    if (war) {
      why = "At war";
    } else if (!block.empty()) {
      why = block;
    } else if (rel < EP::k_relation_friendly_threshold) {
      why = "They refuse: relations " + signed2(rel) + ", need " +
            signed2(EP::k_relation_friendly_threshold);
    } else if (target != world.player_country()) {
      // An AI country also weighs its own reading of the actor; one that sees
      // it as a threat would drop the alliance at its next monthly review.
      const PairAssessment view = assess_pair(world, target, actor);
      if (view.stance < 0.0) {
        why = "They distrust you (" + std::string(stance_reason_name(view.reason)) + ")";
      }
    }
    add(DiploAction::ProposeAlliance, DiploGroup::Alliance, "Propose alliance", why.empty(),
        why.empty() ? std::string("They accept: mutual alliance, relations held friendly")
                    : why);
  }

  // Pressure.
  if (world.sanctioning(actor, target)) {
    add(DiploAction::LiftSanctions, DiploGroup::Hostile, "Lift sanctions", true,
        "Trade can resume");
  } else {
    add(DiploAction::ImposeSanctions, DiploGroup::Hostile, "Impose sanctions", true,
        "Blocks trade, ends alliance and agreement; relations " +
            fmt("-%.2f", EP::k_sanction_relation_step * MacroParams::k_days_per_year) + "/yr");
  }
  if (war) {
    // On the best terms they would take, unless those sign the actor's own
    // land away: that is for the Diplomacy page, region by region.
    const PeaceTerms terms = best_terms(world, actor, target);
    const PeaceAnswer answer = peace_answer(world, actor, target, terms);
    const int price = accepts(answer) ? regions_lost(world, actor, target, terms) : 0;
    add(DiploAction::MakePeace, DiploGroup::Hostile, "Make peace", accepts(answer) && price == 0,
        price > 0         ? "They refuse: it wants to keep " + std::to_string(price) + " of your regions"
        : accepts(answer) ? peace_terms_text(world, actor, target, terms)
                          : "They refuse: " + std::string(peace_answer_text(answer)));
  } else {
    add(DiploAction::DeclareWar, DiploGroup::Hostile, "Declare war", true,
        "Ends alliance and trade; relations to hostile");
  }
  return out;
}

DiploResult perform_diplomacy(WorldState& world, std::string_view actor,
                              std::string_view target, DiploAction action) {
  DiploResult res;
  const auto options = diplomacy_options(world, actor, target);
  const auto it = std::find_if(options.begin(), options.end(),
                               [&](const DiploOption& o) { return o.action == action; });
  if (it == options.end()) {
    res.message = "Not possible right now";
    return res;
  }
  if (!it->available) {
    res.message = it->detail;
    return res;
  }
  const std::string them = country_name(world, target);
  switch (action) {
    case DiploAction::ImproveRelations:
      res.done = world.set_stance(actor, target, 1.0);
      res.message = "Working to improve relations with " + them;
      break;
    case DiploAction::StopImproving:
      res.done = world.set_stance(actor, target, 0.0);
      res.message = "Neutral stance toward " + them;
      break;
    case DiploAction::Denounce:
      res.done = world.set_stance(actor, target, -1.0);
      res.message = "Denounced " + them;
      break;
    case DiploAction::ProposeTradePact:
      res.done = world.set_trade_pact(actor, target, true);
      res.message = res.done ? them + " signed a trade agreement" : "Trade agreement failed";
      break;
    case DiploAction::CancelTradePact:
      res.done = world.set_trade_pact(actor, target, false);
      bump_relation(world, actor, target, -EP::k_pact_cancel_penalty);
      if (res.done) record_deed(world, actor, Deed::BrokeTradeDeal, target);
      res.message = "Trade agreement with " + them + " cancelled";
      break;
    case DiploAction::SendAid: {
      const double aid = aid_amount(world, actor);
      const double goodwill = aid_goodwill(world, actor, target, aid);
      auto* donor = world.find_country(actor);
      auto* recipient = world.find_country(target);
      if (!donor || !recipient || !(aid > 0.0)) {
        res.message = "Aid failed";
        break;
      }
      // Same transfer as send_aid, but the goodwill follows the gift's real
      // size for the recipient, not the donor's treasury units.
      const double received = world.convert_treasury(actor, target, aid);
      donor->treasury = std::max(0.0, donor->treasury - aid);
      recipient->treasury += received;
      donor->last_aid_sent += aid;
      recipient->last_aid_received += received;
      bump_relation(world, actor, target, goodwill);
      res.done = true;
      res.message = "Sent " + amount(aid) + " in aid to " + them + ", relations " +
                    signed2(goodwill);
      break;
    }
    case DiploAction::AskForAid: {
      const double aid = aid_on_request(world, actor, target);
      auto* asker = world.find_country(actor);
      auto* donor = world.find_country(target);
      const double given = world.convert_treasury(actor, target, aid);
      asker->government.political_capital -= DP::k_ask_capital;
      asker->treasury += aid;
      asker->last_aid_received += aid;
      donor->treasury -= given;
      donor->last_aid_sent += given;
      bump_relation(world, actor, target, -DP::k_ask_relation_cost);
      res.done = true;
      res.message = them + " sent " + amount(aid) + " in aid";
      break;
    }
    case DiploAction::ProposeAlliance:
      res.done = form_alliance(world, actor, target);
      res.message = them + " accepted an alliance";
      break;
    case DiploAction::LeaveAlliance:
      (void)world.set_stance(actor, target, 0.0);
      res.done = world.set_alliance(actor, target, false);
      if (res.done) record_deed(world, actor, Deed::BrokeAlliance, target);
      res.message = "Left the alliance with " + them;
      break;
    case DiploAction::ImposeSanctions:
      res.done = world.set_sanction(actor, target, true);
      res.message = "Sanctions imposed on " + them;
      break;
    case DiploAction::LiftSanctions:
      res.done = world.set_sanction(actor, target, false);
      res.message = "Sanctions on " + them + " lifted";
      break;
    case DiploAction::DeclareWar: {
      // Judged before the war cuts the ties that make it a betrayal.
      const Deed deed = judge_war(world, actor, target);
      res.done = declare_war(world, actor, target);
      if (res.done && deed != Deed::Count) record_deed(world, actor, deed, target);
      res.message = "War declared on " + them;
      break;
    }
    case DiploAction::MakePeace:
      res.done = accepts(offer_peace(world, actor, target, best_terms(world, actor, target)));
      res.message = "Peace made with " + them;
      break;
    default: {
      if (!is_sell(action) && !is_buy(action)) break;
      const bool sell = is_sell(action);
      const std::string_view seller = sell ? actor : target;
      const std::string_view buyer = sell ? target : actor;
      const DealGood good = good_of(action);
      const GoodInfo g = good_info(good);
      const ResourceDeal deal = plan_resource_deal(world, seller, buyer, good);
      if (!carry_out_deal(world, seller, buyer, good)) {
        res.message = "Deal failed";
        break;
      }
      res.done = true;
      res.message = std::string(sell ? "Sold " : "Bought ") + amount(deal.quantity) + " " +
                    g.name + (sell ? " to " : " from ") + them + " for " +
                    amount(sell ? deal.proceeds : deal.price);
      break;
    }
  }
  return res;
}

}  // namespace gsg
