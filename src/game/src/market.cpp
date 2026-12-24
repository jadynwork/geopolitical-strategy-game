#include "gsg/game/market.hpp"

#include "gsg/game/hud.hpp"
#include "gsg/sim/company_quality.hpp"
#include "gsg/sim/diplomacy.hpp"
#include "gsg/sim/equipment.hpp"
#include "gsg/sim/forces.hpp"
#include "gsg/sim/goods.hpp"
#include "gsg/sim/missiles.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <utility>
#include <vector>

namespace gsg::game {
namespace {

using gsg::CompanyRole;
using gsg::DealGood;
using gsg::MarketBlock;
using gsg::MarketTerms;
using gsg::text::Icon;
using gsg::ui::TextStyle;

/// A row on the counter with the deal behind its button.
struct Offer {
  gsg::ui::MarketRowView row;
  std::string country;
  bool open = false;
  std::function<std::string(gsg::WorldState&)> deal;  ///< returns what happened
};

/// A card on the shelf and everyone who would deal in it, best first.
struct Listing {
  gsg::ui::MarketItemView item;
  std::string note;
  std::vector<Offer> offers;
};

[[nodiscard]] std::string name_of(const gsg::WorldState& world, std::string_view id) {
  const auto* c = world.find_country(id);
  return c ? display_or_id(c->name, c->id) : std::string(id);
}

[[nodiscard]] std::string counted(long n, const char* one, const char* many) {
  return std::to_string(n) + " " + (n == 1 ? one : many);
}

/// "Modern tanks" in the middle of a sentence.
[[nodiscard]] std::string lower_first(std::string text) {
  if (text.size() > 1 && text[0] >= 'A' && text[0] <= 'Z' && text[1] >= 'a' && text[1] <= 'z') {
    text[0] = static_cast<char>(text[0] - 'A' + 'a');
  }
  return text;
}

/// The same for equipment. A design's name is a proper one.
[[nodiscard]] std::string in_sentence(const gsg::EquipmentSpec& s) {
  return s.maker.empty() ? lower_first(s.name) : s.name;
}

[[nodiscard]] std::string gear_name(std::string_view id) {
  const auto* s = gsg::find_equipment(id);
  return s ? s->name : std::string(id);
}

[[nodiscard]] std::string gear_in_sentence(std::string_view id) {
  const auto* s = gsg::find_equipment(id);
  return s ? in_sentence(*s) : std::string(id);
}

[[nodiscard]] std::string days_text(double days) {
  return counted(std::lround(std::max(0.0, days)), "day", "days");
}

[[nodiscard]] const char* terms_text(MarketTerms terms) noexcept {
  switch (terms) {
    case MarketTerms::Ally: return "Ally";
    case MarketTerms::Partner: return "Partner";
    default: return "";
  }
}

[[nodiscard]] std::string with_terms(MarketTerms terms, std::string text) {
  const std::string word = terms_text(terms);
  if (word.empty()) return text;
  return text.empty() ? word : word + ", " + text;
}

/// Fills in the country, its colour, and either the button or the reason.
[[nodiscard]] Offer make_offer(const gsg::WorldState& world, std::string country,
                               MarketBlock block, bool selling, std::string what, double musd) {
  Offer o;
  o.open = block == MarketBlock::None;
  o.row.color = country_swatch_rgb(country);
  o.row.who = name_of(world, country);
  o.row.what = std::move(what);
  if (o.open) {
    o.row.price = format_money(musd);
    o.row.action = selling ? "Sell" : "Buy";
  } else {
    o.row.reason = market_block_text(block, selling);
  }
  o.country = std::move(country);
  return o;
}

/// The card's price and who it is from come from the best open offer.
void finish_item(Listing& l, bool selling) {
  const auto open = std::count_if(l.offers.begin(), l.offers.end(),
                                  [](const Offer& o) { return o.open; });
  if (open > 0) {
    const auto& best = *std::find_if(l.offers.begin(), l.offers.end(),
                                     [](const Offer& o) { return o.open; });
    l.item.price = best.row.price;
    l.item.from = (selling ? "to " : "from ") + best.row.who;
  } else if (l.item.from.empty()) {
    // Nobody yet: say what would change that, if one thing would.
    l.item.from = l.offers.empty() ? (selling ? "Nobody is buying" : "Nobody is selling")
                                   : l.offers.front().row.reason;
  }
}

// ---------------------------------------------------------------- goods

struct GoodText {
  Icon icon;
  const char* name;
  const char* lower;
  const char* note;
};
constexpr GoodText k_goods[] = {
    {Icon::Bread, "Food", "food", "Feeds your people and your army"},
    {Icon::Flame, "Energy", "energy", "Runs industry and vehicles"},
    {Icon::Package, "Materials", "materials", "Repairs vehicles and war damage"},
};

[[nodiscard]] Listing goods_listing(const gsg::WorldState& world, const gsg::GoodsBook& book,
                                    std::size_t me, DealGood good, bool selling) {
  const auto g = static_cast<std::size_t>(good);
  const auto& text = k_goods[g];
  const auto& mine = book.rows[me];
  const auto& player = world.countries()[me];
  Listing l;
  const double made = gsg::goods_position(world, player.id, g).self_sufficiency();
  l.note = std::string(text.note) + ". You make " + std::to_string(std::lround(100.0 * made)) +
           "% of what you use.";
  l.item.icon = text.icon;
  l.item.name = text.name;
  const double stored = mine.use[g] > 0.0 ? mine.stock[g] / mine.use[g] : 0.0;
  l.item.have = "You have " + days_text(stored);
  l.item.have_tone = stored < gsg::OfferParams::k_short_days ? TextStyle::Warning
                                                             : TextStyle::Muted;
  struct Ranked {
    Offer offer;
    int group;     ///< full orders, then part orders, then the closed ones
    double value;  ///< lower is better within the group
    double size;   ///< the bigger country settles a tie
    bool friendly;
  };
  std::vector<Ranked> ranked;
  // What the player has room for, so a seller that covers it goes first.
  const double most = std::min(mine.room[g], mine.use[g] * gsg::DiplomacyParams::k_deal_max_days);
  for (std::size_t i = 0; i < world.countries().size(); ++i) {
    if (i == me || !(book.rows[i].use[g] > 0.0)) continue;
    const std::size_t seller = selling ? me : i;
    const std::size_t buyer = selling ? i : me;
    const auto& other = world.countries()[i];
    MarketBlock block = gsg::goods_block(world, world.countries()[seller].id,
                                         world.countries()[buyer].id);
    const double smallest = gsg::smallest_deal(book, buyer, good);
    const auto plan = gsg::plan_resource_deal(world, book, seller, buyer, good);
    if (block == MarketBlock::None) {
      if (book.rows[seller].spare[g] < smallest) {
        block = MarketBlock::NothingToSell;
      } else if (book.rows[buyer].room[g] < smallest) {
        block = MarketBlock::BuyerFull;
      } else if (world.countries()[buyer].treasury < plan.price) {
        block = MarketBlock::BuyerBroke;
      }
    }
    // A country that has none to spare or no room for more is no use here.
    if (block == MarketBlock::NothingToSell || block == MarketBlock::BuyerFull ||
        (selling && block == MarketBlock::BuyerBroke)) {
      continue;
    }
    const double days = book.rows[buyer].use[g] > 0.0 ? plan.quantity / book.rows[buyer].use[g] : 0.0;
    const double money = treasury_musd(world, player, selling ? plan.proceeds : plan.price);
    const MarketTerms terms = world.allied(player.id, other.id)       ? MarketTerms::Ally
                              : world.trade_pact(player.id, other.id) ? MarketTerms::Partner
                                                                      : MarketTerms::Basic;
    Ranked r{make_offer(world, other.id, block, selling,
                        block == MarketBlock::None ? with_terms(terms, days_text(days)) : "",
                        money),
             block != MarketBlock::None ? 2 : (!selling && plan.quantity < 0.5 * most ? 1 : 0),
             block != MarketBlock::None ? -world.relation_between(player.id, other.id)
             : selling                  ? -std::round(money)
                                        : plan.price / std::max(1e-9, plan.quantity),
             book.rows[i].gdp, terms != MarketTerms::Basic};
    r.offer.deal = [id = other.id, good, selling, name = std::string(text.lower)](
                       gsg::WorldState& w) -> std::string {
      const std::string self = w.player_country();
      const auto& s = selling ? self : id;
      const auto& b = selling ? id : self;
      if (!gsg::resource_deal_open(w, s, b, good) || !gsg::carry_out_deal(w, s, b, good)) {
        return "The deal fell through";
      }
      return (selling ? "Sold " : "Bought ") + name + (selling ? " to " : " from ") +
             name_of(w, id);
    };
    ranked.push_back(std::move(r));
  }
  std::stable_sort(ranked.begin(), ranked.end(),
                   [](const Ranked& a, const Ranked& b) {
                     if (a.group != b.group) return a.group < b.group;
                     if (std::abs(a.value - b.value) > 1e-6 * std::abs(b.value)) {
                       return a.value < b.value;
                     }
                     return a.size > b.size;
                   });
  // The best price is what the card shows, so it stays on top. Friends come
  // right after it, whatever they charge.
  if (ranked.size() > 1) {
    std::stable_partition(ranked.begin() + 1, ranked.end(),
                          [](const Ranked& r) { return r.friendly && r.offer.open; });
  }
  // The player's own limits hold for every country, so say it once.
  if (!selling && mine.room[g] < gsg::smallest_deal(book, me, good)) {
    ranked.clear();
    l.item.from = "You have enough for now";
  } else if (selling && ranked.empty()) {
    l.item.from = mine.spare[g] > 0.0 ? "Every country has enough" : "You have none to spare";
  }
  for (auto& r : ranked) l.offers.push_back(std::move(r.offer));
  return l;
}

// ---------------------------------------------------------------- troops

struct RoleText {
  CompanyRole role;
  Icon icon;
  const char* name;
  const char* note;
};
constexpr RoleText k_roles[] = {
    {CompanyRole::Infantry, Icon::Squad, "Infantry", "Holds ground and towns"},
    {CompanyRole::Mechanized, Icon::Truck, "Mechanized", "Infantry that keeps up with tanks"},
    {CompanyRole::Armored, Icon::Tank, "Armored", "Breaks through in the open"},
    {CompanyRole::Recon, Icon::Binoculars, "Recon", "Fast, and first to see the enemy"},
    {CompanyRole::Artillery, Icon::Crosshair, "Artillery", "Hits hard from far away"},
    {CompanyRole::AntiTank, Icon::Rocket, "Anti-tank", "Stops tanks for less than one costs"},
};

[[nodiscard]] Listing troops_listing(const gsg::WorldState& world, const std::string& me,
                                     const RoleText& text, bool selling) {
  Listing l;
  l.note = text.note;
  l.item.icon = text.icon;
  l.item.name = text.name;
  int own = 0;
  for (const auto& c : world.forces().companies()) {
    own += c.owner == me && gsg::company_role(c.units) == text.role ? 1 : 0;
  }
  l.item.have = "You have " + std::to_string(own);
  const auto men = [&](std::uint32_t id) {
    const auto* c = world.forces().find_company(id);
    return c ? std::to_string(c->troops) + " men, " + days_text(gsg::MarketParams::k_hire_days)
             : std::string();
  };
  if (!selling) {
    for (const auto& q : gsg::hire_quotes(world, me, text.role)) {
      Offer o = make_offer(world, q.seller, q.block, false, with_terms(q.terms, men(q.company)),
                           q.fee_musd);
      o.row.action = o.open ? "Hire" : "";
      o.deal = [id = q.company, seller = q.seller](gsg::WorldState& w) -> std::string {
        const auto* c = w.forces().find_company(id);
        const std::string name = c ? c->name : std::string();
        MarketBlock block = MarketBlock::None;
        if (!gsg::hire_company(w, w.player_country(), id, &block)) {
          return market_block_text(block, false);
        }
        return name + " from " + name_of(w, seller) + " is on its way to your capital";
      };
      l.offers.push_back(std::move(o));
    }
    return l;
  }
  // Lending out: every country at war that would take the player's best one.
  for (const auto& other : world.countries()) {
    if (other.id == me || !gsg::wants_troops(world, other.id)) continue;
    for (const auto& q : gsg::hire_quotes(world, other.id, text.role)) {
      if (q.seller != me) continue;
      Offer o = make_offer(world, other.id, q.block, true, with_terms(q.terms, men(q.company)),
                           q.fee_musd);
      o.row.action = o.open ? "Lend" : "";
      o.deal = [id = q.company, buyer = other.id](gsg::WorldState& w) -> std::string {
        const auto* c = w.forces().find_company(id);
        const std::string name = c ? c->name : std::string();
        MarketBlock block = MarketBlock::None;
        if (!gsg::hire_company(w, buyer, id, &block)) return market_block_text(block, true);
        return name + " leaves for " + name_of(w, buyer);
      };
      l.offers.push_back(std::move(o));
    }
  }
  std::stable_partition(l.offers.begin(), l.offers.end(), [](const Offer& o) { return o.open; });
  if (l.offers.empty()) {
    l.item.from = own == 0 ? "You have none to lend" : "Nobody is at war and asking";
  }
  return l;
}

/// Foreign trainers, or the player's own for hire.
[[nodiscard]] Listing trainer_listing(const gsg::WorldState& world, const std::string& me,
                                      bool selling) {
  Listing l;
  l.note = "Bring green troops up to Regular";
  l.item.icon = Icon::School;
  l.item.name = "Trainers";
  const int green = gsg::green_companies(world, me);
  l.item.have = green == 0 ? "All your troops are trained"
                           : counted(green, "green company", "green companies");
  for (const auto& q : selling ? gsg::trainer_buyers(world, me) : gsg::trainer_sellers(world, me)) {
    const std::string& other = selling ? q.buyer : q.seller;
    Offer o = make_offer(world, other, q.block, selling,
                         with_terms(q.terms, days_text(static_cast<double>(q.days))), q.price_musd);
    o.row.action = !o.open ? "" : selling ? "Send" : "Hire";
    o.deal = [q, selling](gsg::WorldState& w) -> std::string {
      const auto* c = w.forces().find_company(q.company);
      const std::string name = c ? c->name : std::string();
      const auto* from = w.forces().find_company(gsg::trainer_company(w, q.seller));
      const std::string teacher = from ? from->name : std::string();
      MarketBlock block = MarketBlock::None;
      if (!gsg::hire_trainers(w, q.seller, q.buyer, &block)) return market_block_text(block, selling);
      return selling ? teacher + " trains troops of " + name_of(w, q.buyer) + " for " +
                           days_text(static_cast<double>(q.days))
                     : "Trainers from " + name_of(w, q.seller) + " take on " + name;
    };
    l.offers.push_back(std::move(o));
  }
  if (l.offers.empty()) {
    l.item.from = selling ? gsg::trainer_company(world, me) == 0 ? "None of your troops can teach now"
                                                                  : "Nobody needs them" : green == 0 ? "No need for trainers"
                                                             : "Nobody can teach yours";
  }
  return l;
}

// ------------------------------------------------------- weapons and tech

[[nodiscard]] Icon unit_icon(gsg::UnitKind kind) noexcept {
  switch (kind) {
    case gsg::UnitKind::Rifle: return Icon::Squad;
    case gsg::UnitKind::Mechanized: return Icon::Truck;
    case gsg::UnitKind::Tank: return Icon::Tank;
    case gsg::UnitKind::Recon: return Icon::Binoculars;
    case gsg::UnitKind::Artillery: return Icon::Crosshair;
    case gsg::UnitKind::AntiTank: return Icon::Rocket;
    default: return Icon::Package;
  }
}

[[nodiscard]] std::string percent_text(double now, double before) {
  const long p = before > 0.0 ? std::lround(100.0 * (now / before - 1.0)) : 0;
  return (p < 0 ? "-" : "+") + std::to_string(std::labs(p)) + "%";
}

/// How much harder it hits and holds than the standard set.
[[nodiscard]] std::string strength_text(const gsg::EquipmentSpec& s) {
  const auto& standard = gsg::standard_equipment(s.unit);
  return percent_text(s.attack, standard.attack) + " attack, " +
         percent_text(s.defense, standard.defense) + " defense per platoon";
}

/// "Hammer 1, +57% strength": what a row says about a vehicle somebody
/// designed. The ordinary set needs none, the card itself describes it.
[[nodiscard]] std::string design_text(const gsg::EquipmentSpec& s) {
  const auto& standard = gsg::standard_equipment(s.unit);
  return s.name + ", " +
         percent_text(s.attack + s.defense, standard.attack + standard.defense) + " strength";
}

/// A card on the shelf: a unit type's modern sets with every design that
/// competes with them, or something that lies spare in the player's depots.
struct Shelf {
  const gsg::EquipmentSpec* face = nullptr;  ///< names the card
  std::vector<const gsg::EquipmentSpec*> gear;
};

/// One card for each unit type, however many countries design for it. When
/// selling, what the player can only sell from its depots gets its own card.
[[nodiscard]] std::vector<Shelf> gear_shelves(const gsg::WorldState& world, const std::string& me,
                                              bool selling, bool spares) {
  std::vector<Shelf> out;
  for (const auto& s : gsg::equipment_catalogue()) {
    if (s.generation != gsg::k_generation_modern) continue;
    Shelf shelf{&s, gsg::gear_on_market(world, s.unit)};
    std::erase_if(shelf.gear, [&](const gsg::EquipmentSpec* g) {
      return g != &s && (selling ? g->maker != me : g->maker == me);
    });
    out.push_back(std::move(shelf));
  }
  if (spares) {
    if (const auto it = world.forces().arsenals().find(me); it != world.forces().arsenals().end()) {
      for (const auto& [id, entry] : it->second) {
        const auto* s = gsg::find_equipment(id);
        const bool listed = std::any_of(out.begin(), out.end(), [&](const Shelf& shelf) {
          return std::find(shelf.gear.begin(), shelf.gear.end(), s) != shelf.gear.end();
        });
        if (s && entry.sets > 0 && !listed) out.push_back({s, {s}});
      }
    }
  }
  if (out.size() > gsg::ui::k_market_items) out.resize(gsg::ui::k_market_items);
  return out;
}

/// Open offers before closed ones, otherwise in the order they were added. A
/// closed country says so once, and so does a buyer when `once`.
void tidy(Listing& l, bool once) {
  std::stable_partition(l.offers.begin(), l.offers.end(), [](const Offer& o) { return o.open; });
  std::vector<std::string> seen;
  std::erase_if(l.offers, [&](const Offer& o) {
    const bool again = std::find(seen.begin(), seen.end(), o.country) != seen.end();
    if (!again) seen.push_back(o.country);
    return again && (once || !o.open);
  });
}

[[nodiscard]] Listing gear_listing(const gsg::WorldState& world, const std::string& me,
                                   const Shelf& shelf, bool selling) {
  Listing l;
  const auto& face = *shelf.face;
  l.note = strength_text(face);
  l.item.icon = unit_icon(face.unit);
  l.item.name = face.name;
  if (selling) {
    // The factories are shared, so the most of any one, not the sum.
    int most = 0;
    for (const auto* s : shelf.gear) most = std::max(most, gsg::sets_for_sale(world, me, s->id));
    l.item.have = "You can sell " + counted(most, "set", "sets");
    if (most == 0) l.item.from = "You have none to sell";
  } else {
    int held = 0;
    double parts = 1.0;
    for (const auto* s : shelf.gear) {
      held += gsg::equipment_held(world, me, s->id);
      parts = std::min(parts, gsg::parts_supply(world, me, s->id));
    }
    // Its own designs are not for sale to it, but it has them.
    for (const auto& d : world.forces().designs()) {
      const auto* s = d.owner == me ? gsg::find_equipment(d.id) : nullptr;
      if (s && s->unit == face.unit && s->generation >= gsg::k_generation_modern) {
        held += gsg::equipment_held(world, me, d.id);
      }
    }
    l.item.have = "You have " + counted(held, "set", "sets");
    if (parts < 0.995) {
      l.item.have += ", at " + std::to_string(std::lround(100.0 * parts)) + "%";
      l.item.have_tone = TextStyle::Warning;
      l.note = "A seller stopped sending spare parts";
    } else if (gsg::is_missile(face.id)) {
      l.note = "In a war, right-click an enemy state on the map to launch them";
    }
  }
  for (const auto* s : shelf.gear) {
    for (const auto& q : selling ? gsg::gear_buyers(world, me, s->id)
                                 : gsg::gear_sellers(world, me, s->id)) {
      const std::string& other = selling ? q.buyer : q.seller;
      const std::string days = ", " + days_text(static_cast<double>(q.days));
      std::string what = s->maker.empty()
                             ? with_terms(q.terms, counted(q.sets, "set", "sets") + days)
                             : std::to_string(q.sets) + " x " + design_text(*s) + days;
      Offer o = make_offer(world, other, q.block, selling,
                           q.block == MarketBlock::None ? std::move(what) : "", q.price_musd);
      o.deal = [q, selling, name = in_sentence(*s)](gsg::WorldState& w) -> std::string {
        MarketBlock block = MarketBlock::None;
        if (!gsg::order_gear(w, q.seller, q.buyer, q.item, &block)) {
          return market_block_text(block, selling);
        }
        const std::string sets = counted(q.sets, "set", "sets") + " of " + name;
        return selling ? "Sold " + sets + " to " + name_of(w, q.buyer)
                       : "Ordered " + sets + " from " + name_of(w, q.seller);
      };
      l.offers.push_back(std::move(o));
    }
  }
  tidy(l, selling);
  if (l.offers.empty() && selling && l.item.from.empty()) l.item.from = "Nobody needs them now";
  return l;
}

[[nodiscard]] Listing licence_listing(const gsg::WorldState& world, const std::string& me,
                                      const Shelf& shelf, bool selling) {
  Listing l;
  const auto& face = *shelf.face;
  l.note = "Build them, and their parts, at home";
  l.item.icon = unit_icon(face.unit);
  l.item.name = face.name;
  const bool licensed =
      std::any_of(shelf.gear.begin(), shelf.gear.end(),
                  [&](const gsg::EquipmentSpec* s) { return gsg::has_licence(world, me, s->id); });
  l.item.have = licensed                                ? "You have a licence"
                : gsg::can_make(world, me, face) ? "You build a few of these"
                                                        : "You cannot build these";
  for (const auto* s : shelf.gear) {
    for (const auto& q : selling ? gsg::licence_buyers(world, me, s->id)
                                 : gsg::licence_sellers(world, me, s->id)) {
      const std::string& other = selling ? q.buyer : q.seller;
      Offer o = make_offer(world, other, q.block, selling,
                           q.block == MarketBlock::None
                               ? s->maker.empty() ? with_terms(q.terms, "licence") : design_text(*s)
                               : "",
                           q.price_musd);
      o.deal = [q, selling, name = in_sentence(*s)](gsg::WorldState& w) -> std::string {
        MarketBlock block = MarketBlock::None;
        if (!gsg::buy_licence(w, q.seller, q.buyer, q.item, &block)) {
          return market_block_text(block, selling);
        }
        return selling ? name_of(w, q.buyer) + " can now build " + name
                       : "You can now build " + name;
      };
      l.offers.push_back(std::move(o));
    }
  }
  tidy(l, false);
  if (l.offers.empty()) {
    l.item.from = selling    ? gsg::export_capacity(world, me) > 0 ? "Nobody is asking"
                                                                   : "Your industry is too small"
                  : licensed ? "Yours to build"
                             : "Nobody is selling";
  }
  return l;
}

// ---------------------------------------------------------------- page

/// Nobody reads 194 rows: the best offers, then a few of the closest locked
/// ones, to show what a better relationship would bring.
void shorten(Listing& l, const std::string& keep) {
  constexpr std::size_t k_open = 3 * gsg::ui::k_market_rows;
  constexpr std::size_t k_locked = 3;
  std::size_t open = 0;
  std::size_t locked = 0;
  std::erase_if(l.offers, [&](const Offer& o) {
    if (o.country == keep) return false;
    if (o.open) return ++open > k_open;
    return ++locked > (open + k_locked < gsg::ui::k_market_rows ? gsg::ui::k_market_rows - open
                                                                : k_locked);
  });
}

[[nodiscard]] std::vector<Listing> listings(const gsg::WorldState& world,
                                            const MarketFocus& focus) {
  std::vector<Listing> out;
  const auto* player = world.find_country(world.player_country());
  if (!player) return out;
  if (focus.aisle == MarketAisle::Goods) {
    const auto book = gsg::goods_book(world);
    const auto me = static_cast<std::size_t>(player - world.countries().data());
    for (std::size_t g = 0; g < std::size(k_goods); ++g) {
      out.push_back(goods_listing(world, book, me, static_cast<DealGood>(g), focus.selling));
    }
  } else if (focus.aisle == MarketAisle::Troops) {
    for (const auto& role : k_roles) {
      out.push_back(troops_listing(world, player->id, role, focus.selling));
    }
    out.push_back(trainer_listing(world, player->id, focus.selling));
  } else {
    const bool gear = focus.aisle == MarketAisle::Gear;
    for (const auto& shelf : gear_shelves(world, player->id, focus.selling, gear && focus.selling)) {
      out.push_back(gear ? gear_listing(world, player->id, shelf, focus.selling)
                         : licence_listing(world, player->id, shelf, focus.selling));
    }
  }
  for (auto& l : out) {
    finish_item(l, focus.selling);
    shorten(l, focus.partner);
    if (!focus.partner.empty()) {
      std::stable_partition(l.offers.begin(), l.offers.end(),
                            [&](const Offer& o) { return o.country == focus.partner; });
    }
  }
  return out;
}

/// What the player has agreed, soonest first, with what to click on.
struct Deal {
  gsg::ui::MarketDealView view;
  std::uint64_t day = 0;
  std::uint32_t send_home = 0;  ///< a hired company the button dismisses
};

[[nodiscard]] std::vector<Deal> deals_of(const gsg::WorldState& world) {
  std::vector<Deal> out;
  const auto& me = world.player_country();
  const auto today = world.forces().day();
  for (const auto& h : world.market().hired) {
    if (h.hirer != me && h.home != me) continue;
    Deal d;
    d.day = h.day_ends;
    d.view.icon = Icon::Squad;
    d.view.tone = TextStyle::Accent;
    d.view.when = days_text(h.day_ends > today ? static_cast<double>(h.day_ends - today) : 0.0);
    if (h.hirer == me) {
      d.view.text = h.name + ", from " + name_of(world, h.home);
      const auto* c = world.forces().find_company(h.company);
      if (c && c->engagement == 0) {
        d.view.action = "Send home";
        d.send_home = h.company;
      }
    } else {
      d.view.text = "Your " + h.name + ", in " + name_of(world, h.hirer);
    }
    out.push_back(std::move(d));
  }
  for (const auto& o : world.market().orders) {
    if (o.seller != me && o.buyer != me) continue;
    Deal d;
    d.day = o.day_arrives;
    const auto* spec = gsg::find_equipment(o.item);
    d.view.icon = spec ? unit_icon(spec->unit) : Icon::Package;
    d.view.tone = TextStyle::Accent;
    d.view.when = days_text(o.day_arrives > today ? static_cast<double>(o.day_arrives - today) : 0.0);
    d.view.text = std::to_string(o.sets) + " x " + gear_name(o.item) +
                  (o.buyer == me ? ", from " + name_of(world, o.seller)
                                 : ", to " + name_of(world, o.buyer));
    out.push_back(std::move(d));
  }
  std::stable_sort(out.begin(), out.end(), [](const Deal& a, const Deal& b) { return a.day < b.day; });
  return out;
}

}  // namespace

std::string market_block_text(MarketBlock block, bool selling) {
  // The player is the buyer unless `selling`.
  switch (block) {
    case MarketBlock::None: return {};
    case MarketBlock::War: return "At war with you";
    case MarketBlock::BuyerSanctions:
      return selling ? "They have sanctions on you" : "Lift your sanctions first";
    case MarketBlock::SellerSanctions:
      return selling ? "Lift your sanctions first" : "They have sanctions on you";
    case MarketBlock::Hostile: return "Relations are hostile";
    case MarketBlock::Distrust: return selling ? "Relations are too cold" : "They do not trust you";
    case MarketBlock::FoughtFriend:
      return selling ? "They are fighting your friend" : "You are fighting their friend";
    case MarketBlock::NeedsPartner: return "Needs a trade agreement";
    case MarketBlock::NeedsAlliance: return "Needs an alliance";
    case MarketBlock::SellerBusy: return selling ? "You need your army" : "They need their army";
    case MarketBlock::NothingToSell: return selling ? "You have none to spare" : "None to spare";
    case MarketBlock::BuyerFull: return selling ? "They have enough" : "You have no room";
    case MarketBlock::BuyerBroke: return selling ? "They cannot pay" : "Your treasury is short";
    case MarketBlock::FactoriesBusy:
      return selling ? "Your factories are busy" : "Their factories are busy";
    case MarketBlock::Unwanted: return selling ? "They have no use for it" : "You have no use for it";
    case MarketBlock::TooMany:
      return selling ? "They have hired enough"
                     : "You already have " + std::to_string(gsg::MarketParams::k_hire_max) + " hired";
  }
  return {};
}

void refresh_market(gsg::ui::PlayHud& hud, const gsg::WorldState& world,
                    const MarketFocus& focus) {
  if (hud.tab != gsg::ui::PlayTab::Trade) return;
  gsg::ui::MarketView view;
  view.aisle = static_cast<std::size_t>(focus.aisle);
  view.selling = focus.selling;
  view.selected = focus.item;
  const auto all = listings(world, focus);
  for (const auto& l : all) view.items.push_back(l.item);
  if (focus.item < all.size()) {
    const Listing& l = all[focus.item];
    view.icon = l.item.icon;
    view.title = l.item.name;
    view.note = l.note;
    view.none = l.item.from;
    const std::size_t first = focus.first < l.offers.size() ? focus.first : 0;
    const std::size_t last = std::min(l.offers.size(), first + gsg::ui::k_market_rows);
    for (std::size_t i = first; i < last; ++i) view.rows.push_back(l.offers[i].row);
    if (l.offers.size() > gsg::ui::k_market_rows) {
      view.more = std::to_string(first + 1) + " to " + std::to_string(last) + " of " +
                  std::to_string(l.offers.size());
    }
  }
  for (auto& d : deals_of(world)) view.deals.push_back(std::move(d.view));
  gsg::ui::set_market(hud, view);
}

std::string click_market(gsg::WorldState& world, MarketFocus& focus,
                         const gsg::ui::MarketClick& click) {
  using W = gsg::ui::MarketClick::What;
  switch (click.what) {
    case W::Aisle:
      focus.aisle = static_cast<MarketAisle>(click.index);
      focus.item = 0;
      focus.first = 0;
      break;
    case W::Buy:
    case W::Sell:
      focus.selling = click.what == W::Sell;
      focus.first = 0;
      break;
    case W::Item:
      focus.item = click.index;
      focus.first = 0;
      break;
    case W::More: {
      const auto all = listings(world, focus);
      const std::size_t n = focus.item < all.size() ? all[focus.item].offers.size() : 0;
      focus.first += gsg::ui::k_market_rows;
      if (focus.first >= n) focus.first = 0;
      break;
    }
    case W::Row: {
      const auto all = listings(world, focus);
      if (focus.item >= all.size()) break;
      const auto& offers = all[focus.item].offers;
      const std::size_t at = (focus.first < offers.size() ? focus.first : 0) + click.index;
      if (at < offers.size() && offers[at].open) return offers[at].deal(world);
      break;
    }
    case W::Deal: {
      const auto deals = deals_of(world);
      if (click.index < deals.size() && deals[click.index].send_home != 0 &&
          gsg::dismiss_hired(world, deals[click.index].send_home)) {
        return "The company is going home";
      }
      break;
    }
  }
  return {};
}

std::string market_news(const gsg::WorldState& world, std::uint64_t since_day) {
  const auto& me = world.player_country();
  const auto& news = world.market().news;
  for (auto it = news.rbegin(); it != news.rend(); ++it) {
    if (it->day < since_day || (it->seller != me && it->buyer != me)) continue;
    const bool sold = it->seller == me;
    const std::string other = name_of(world, sold ? it->buyer : it->seller);
    using How = gsg::MarketNews::How;
    switch (it->how) {
      case How::Lost:
        return sold ? "Your " + it->what + " was wiped out in " + other
                    : it->what + " was wiped out. " + other + " blames you";
      case How::CalledHome:
        return sold ? "Your " + it->what + " came home from " + other
                    : other + " called " + it->what + " home";
      case How::Ended:
        return sold ? "Your " + it->what + " is back from " + other
                    : it->what + " has gone home to " + other;
      case How::Delivered:
        return gear_name(it->what) + (sold ? " reached " : " arrived from ") + other;
      case How::Cancelled:
        return (sold ? "Your order for " : "Order cancelled by ") + other +
               (sold ? " was cancelled" : ", money returned");
      case How::PartsCut:
        return sold ? "You stopped sending parts to " + other
                    : other + " cut off parts for your " + gear_in_sentence(it->what);
    }
  }
  return {};
}

}  // namespace gsg::game
