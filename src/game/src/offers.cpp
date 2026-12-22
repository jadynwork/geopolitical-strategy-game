#include "gsg/game/offers.hpp"

#include "gsg/game/hud.hpp"
#include "gsg/sim/diplomacy.hpp"
#include "gsg/sim/forces.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

namespace gsg::game {
namespace {

using gsg::DiploOffer;
using gsg::OfferKind;
using gsg::OfferReason;
using gsg::text::Icon;
using gsg::ui::TextStyle;

[[nodiscard]] std::string name_of(const gsg::WorldState& world, const std::string& id) {
  const auto* c = world.find_country(id);
  return c ? display_or_id(c->name, c->id) : id;
}

[[nodiscard]] std::string counted(long n, const char* one, const char* many) {
  return std::to_string(n) + " " + (n == 1 ? one : many);
}

[[nodiscard]] const char* good_name(gsg::DealGood good) noexcept {
  switch (good) {
    case gsg::DealGood::Energy: return "energy";
    case gsg::DealGood::Materials: return "materials";
    default: return "food";
  }
}

/// "12 days of food".
[[nodiscard]] std::string supply_text(double days, gsg::DealGood good) {
  return counted(std::lround(std::max(0.0, days)), "day", "days") + " of " + good_name(good);
}

[[nodiscard]] std::string reason_text(const gsg::WorldState& world, const DiploOffer& o) {
  switch (o.reason) {
    case OfferReason::Friendship: return "They count you as a friend";
    case OfferReason::Market: return "They want to sell more in your market";
    case OfferReason::Industry: return "Their economy depends on your industry";
    case OfferReason::Partner: return "Your trade agreement has brought you closer";
    case OfferReason::Trust: return "They trust the way you govern";
    case OfferReason::Security: return "They want an army like yours on their side";
    case OfferReason::Threatened:
      return name_of(world, o.third) +
             (world.at_war(o.from, o.third) ? " has attacked them" : " is threatening them");
    case OfferReason::CommonEnemy: return name_of(world, o.third) + " is their enemy too";
    case OfferReason::Shortage:
      return "They have only " + supply_text(gsg::days_of_good(world, o.from, o.good), o.good) +
             " left";
    case OfferReason::PlayerShortage:
      return "You have only " +
             supply_text(gsg::days_of_good(world, world.player_country(), o.good), o.good) +
             " left";
    case OfferReason::Count: break;
  }
  return {};
}

/// "alliance", "trade agreement", "wants to buy food": after the name.
[[nodiscard]] std::string short_text(const DiploOffer& o) {
  switch (o.kind) {
    case OfferKind::Alliance: return "alliance";
    case OfferKind::TradeAgreement: return "trade agreement";
    case OfferKind::BuyGoods: return std::string("buys your ") + good_name(o.good);
    case OfferKind::SellGoods: return std::string("sells you ") + good_name(o.good);
    case OfferKind::Count: break;
  }
  return {};
}

[[nodiscard]] long days_left(const gsg::WorldState& world, const DiploOffer& o) {
  const auto today = world.forces().day();
  return o.day_ends > today ? static_cast<long>(o.day_ends - today) : 0;
}

[[nodiscard]] const DiploOffer* find_offer(const gsg::WorldState& world, std::uint32_t id) {
  const auto& open = world.offers().open;
  const auto it =
      std::find_if(open.begin(), open.end(), [&](const DiploOffer& o) { return o.id == id; });
  return it == open.end() ? nullptr : &*it;
}

}  // namespace

gsg::ui::DecisionView offer_view(const gsg::WorldState& world, const DiploOffer& o) {
  gsg::ui::DecisionView v;
  const auto* me = world.find_country(world.player_country());
  if (!me) {
    return v;
  }
  const auto money = [&](double units) { return format_money(treasury_musd(world, *me, units)); };
  v.who = name_of(world, o.from);
  v.when = counted(days_left(world, o), "day", "days") + " to answer";
  v.reason = reason_text(world, o);
  switch (o.kind) {
    case OfferKind::Alliance:
      v.icon = Icon::Shield;
      v.title = "Proposes an alliance";
      v.lines = {{Icon::Shield, "Their army makes others think twice about attacking you",
                  TextStyle::Good},
                 {Icon::Target, "Your companies may cross their land", TextStyle::Good},
                 {Icon::TrendingUp, "They stay friendly to you", TextStyle::Good},
                 {Icon::Flag, "You are not forced into their wars", TextStyle::Muted}};
      v.note = "Saying no cools relations a little";
      break;
    case OfferKind::TradeAgreement:
      v.icon = Icon::ArrowsExchange;
      v.title = "Offers a trade agreement";
      v.lines = {{Icon::Coins,
                  "You earn " + money(world.trade_pact_yearly_income(me->id, o.from)) + " a year",
                  TextStyle::Good},
                 {Icon::TrendingUp, "Relations grow warmer over time", TextStyle::Good},
                 {Icon::Package, "Better prices on food, energy and materials", TextStyle::Good}};
      v.note = "Saying no cools relations a little";
      break;
    case OfferKind::BuyGoods:
    case OfferKind::SellGoods: {
      const bool sell = o.kind == OfferKind::BuyGoods;
      const auto deal = sell ? gsg::plan_resource_deal(world, me->id, o.from, o.good)
                             : gsg::plan_resource_deal(world, o.from, me->id, o.good);
      const double have = gsg::days_of_good(world, me->id, o.good);
      const double use = gsg::daily_use_of(world, me->id, o.good);
      const double moved = use > 0.0 ? deal.quantity / use : 0.0;
      v.icon = Icon::Package;
      v.title = std::string(sell ? "Wants to buy " : "Offers to sell you ") + good_name(o.good);
      if (sell) {
        v.lines = {{Icon::Coins, "You earn " + money(deal.proceeds) + " now", TextStyle::Good},
                   {Icon::Package,
                    "You keep " + supply_text(have - moved, o.good), TextStyle::Body}};
      } else {
        v.lines = {{Icon::Coins, "You pay " + money(deal.price) + " now", TextStyle::Warning},
                   {Icon::Package,
                    "You will have " + supply_text(have + moved, o.good),
                    TextStyle::Good}};
      }
      v.lines.push_back({Icon::TrendingUp, "Relations grow a little warmer", TextStyle::Good});
      break;
    }
    case OfferKind::Count: break;
  }
  return v;
}

void refresh_offers(gsg::ui::PlayHud& hud, const gsg::WorldState& world) {
  constexpr long k_soon_days = 14;
  std::vector<gsg::ui::OfferRowView> rows;
  for (const auto& o : world.offers().open) {
    if (rows.size() >= gsg::ui::k_offer_rows) {
      break;
    }
    const long left = days_left(world, o);
    set_country_swatch(hud, hud.offers.rows[rows.size()].swatch, world, o.from);
    rows.push_back({name_of(world, o.from) + ": " + short_text(o), counted(left, "day", "days"),
                    left <= k_soon_days ? TextStyle::Warning : TextStyle::Muted});
  }
  gsg::ui::set_offers(hud, rows);
  if (hud.decision.open) {
    if (const auto* o = find_offer(world, hud.decision.subject)) {
      gsg::ui::open_decision(hud, o->id, offer_view(world, *o));
    } else {
      gsg::ui::close_decision(hud);
    }
  }
}

bool show_offer(gsg::ui::PlayHud& hud, gsg::WorldState& world, std::uint32_t id) {
  auto& open = world.offers().open;
  const auto it =
      std::find_if(open.begin(), open.end(), [&](const DiploOffer& o) { return o.id == id; });
  if (it == open.end()) {
    return false;
  }
  it->seen = true;
  set_country_swatch(hud, hud.decision.swatch, world, it->from);
  gsg::ui::open_decision(hud, id, offer_view(world, *it));
  return true;
}

std::optional<std::uint32_t> unseen_offer(const gsg::WorldState& world) {
  const auto& me = world.player_country();
  for (const auto& c : world.forces().crises()) {
    if (c.target == me) {
      return std::nullopt;
    }
  }
  for (const auto& o : world.offers().open) {
    if (!o.seen) {
      return o.id;
    }
  }
  return std::nullopt;
}

std::string answer_offer(gsg::ui::PlayHud& hud, gsg::WorldState& world, bool accept) {
  const auto* found = find_offer(world, hud.decision.subject);
  gsg::ui::close_decision(hud);
  if (!found) {
    return "That offer is no longer open";
  }
  const DiploOffer o = *found;
  const std::string them = name_of(world, o.from);
  if (!accept) {
    (void)gsg::decline_offer(world, o.id);
    return "You turned " + them + " down";
  }
  if (!gsg::accept_offer(world, o.id)) {
    return them + " can no longer keep that offer";
  }
  switch (o.kind) {
    case OfferKind::Alliance: return "You and " + them + " are allies";
    case OfferKind::TradeAgreement: return "Trade agreement signed with " + them;
    case OfferKind::BuyGoods: return std::string("Sold ") + good_name(o.good) + " to " + them;
    case OfferKind::SellGoods: return std::string("Bought ") + good_name(o.good) + " from " + them;
    case OfferKind::Count: break;
  }
  return {};
}

}  // namespace gsg::game
