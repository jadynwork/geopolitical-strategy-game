#pragma once
// Offers AI countries make to the player: an alliance, a trade agreement, a
// shipment of goods one side is short of, peace. Each carries the reason it was made,
// so the screen can say why. The player accepts, declines, or lets it lapse.
//
// Only a country with something to gain asks. The score behind each offer adds
// up what the AI already feels (relation, and the stance its monthly
// assessment gives it, assessment.hpp) and what it needs (a bigger market, a
// protector, food), so a player who builds strength, trust or industry is
// courted by more countries, for better reasons. Nothing here is random.
//
// Peacetime offers are weighed once a month. The best one goes out, at most
// one every k_gap_days, one a year per country and k_max_open at a time.
//
// A country at war with the player offers peace as soon as it would take its
// own terms (settlement.hpp), on top of those limits.

#include "gsg/sim/settlement.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace gsg {

class WorldState;

enum class OfferKind : std::uint8_t {
  Alliance = 0,
  TradeAgreement,
  BuyGoods,   ///< it is short and wants to buy from the player
  SellGoods,  ///< the player is short and it has goods to spare
  Peace,
  Count,
};

/// Why it asks. `DiploOffer::third` names the country in Threatened and
/// CommonEnemy.
enum class OfferReason : std::uint8_t {
  Friendship = 0,  ///< relations are warm
  Market,          ///< the player's market is as big as its own, or bigger
  Industry,        ///< it depends on the player's industry
  Partner,         ///< the trade agreement between them has paid off
  Trust,           ///< the player's institutions earned it
  Security,        ///< the player's army is one to stand behind
  Threatened,      ///< `third` threatens or attacks it
  CommonEnemy,     ///< `third` is at war with the player and hostile to it
  Shortage,        ///< it is running low on the good
  PlayerShortage,  ///< the player is running low on the good
  // Peace, after the PeaceAnswer behind it.
  Beaten,       ///< all its land is occupied
  CapitalLost,  ///< its capital has fallen
  Exhausted,    ///< its people have had enough of the war
  GoalHeld,     ///< it has what it went to war for
  LongWar,      ///< the war has dragged on for years
  NeverWanted,  ///< it was attacked and wants to go home
  Count,
};

/// A good governments trade in (diplomacy.hpp, plan_resource_deal).
enum class DealGood : std::uint8_t { Food = 0, Energy, Materials, Count };

struct DiploOffer {
  std::uint32_t id{0};
  std::string from;
  OfferKind kind{OfferKind::Alliance};
  OfferReason reason{OfferReason::Friendship};
  std::string third;
  DealGood good{DealGood::Food};
  PeaceTerms terms;  ///< Peace only
  std::uint64_t day{0};
  std::uint64_t day_ends{0};
  /// The player has been shown it (the screen sets this).
  bool seen{false};

  [[nodiscard]] friend bool operator==(const DiploOffer&, const DiploOffer&) = default;
};

/// When a country last made an offer, for its cooldown.
struct OfferRecord {
  std::string country;
  std::uint64_t day{0};
  OfferKind kind{OfferKind::Alliance};

  [[nodiscard]] friend bool operator==(const OfferRecord&, const OfferRecord&) = default;
};

struct OffersState {
  std::vector<DiploOffer> open;  ///< peace first, then oldest first
  std::vector<OfferRecord> sent;
  std::uint32_t next_id{1};

  [[nodiscard]] friend bool operator==(const OffersState&, const OffersState&) = default;
};

struct OfferParams {
  /// No peacetime offer before this day, so a new player can look around.
  static constexpr std::uint64_t k_first_day = 30;
  /// Days between two weighings, and between two peacetime offers at least.
  static constexpr std::uint64_t k_weigh_days = 30;
  static constexpr std::uint64_t k_gap_days = 60;
  /// Goods deals are the smallest news, so they come half as often.
  static constexpr std::uint64_t k_goods_gap_days = 120;
  static constexpr std::uint64_t k_open_days = 60;
  static constexpr std::uint64_t k_cooldown_days = 365;
  static constexpr std::size_t k_max_open = 3;
  /// Days between two looks at a war, and between two peace offers from one
  /// country.
  static constexpr std::uint64_t k_peace_weigh_days = 10;
  static constexpr std::uint64_t k_peace_cooldown_days = 90;

  // Trade agreement: relation + k_trade_stance · stance + k_trade_market ·
  // min(1, the player's GDP / its own), less for a country across the sea,
  // must reach k_trade_score. Between a democracy and an autocracy both this
  // and the alliance score lose k_regime_gap.
  static inline double k_regime_gap = 0.1;
  static inline double k_trade_stance = 0.5;
  static inline double k_trade_market = 0.35;
  static inline double k_trade_market_far = 0.4;
  static inline double k_trade_score = 0.3;

  // Alliance: relation + stance must reach k_alliance_score. A country in
  // danger from one the player could face down needs less: k_alliance_threat
  // counts for a crisis (or a grievance on its way to one), k_alliance_invaded
  // for a war, and a neighbour turns to the player sooner. So does one that
  // shares an enemy with the player, by k_alliance_enemy.
  static inline double k_alliance_threat = 0.35;
  static inline double k_alliance_invaded = 0.45;
  static inline double k_alliance_neighbour = 0.1;
  static inline double k_alliance_enemy = 0.5;
  static inline double k_alliance_score = 0.45;
  /// A grievance this strong against it already counts as a threat.
  static inline double k_alliance_grievance = 0.5;
  /// The player is worth asking with this share of the threat's army.
  static inline double k_alliance_worth = 0.5;
  /// Below this relation it asks the player for nothing but goods.
  static inline double k_alliance_min_relation = -0.1;

  /// A country is short of a good below this many days of its own use.
  static inline double k_short_days = 60.0;
  /// Score of a goods offer with stores just under k_short_days, and what
  /// empty stores add.
  static inline double k_goods_score = 0.45;
  static inline double k_goods_urgency = 0.3;
  /// What a full-sized deal adds: one that moves as much as the player's
  /// country uses in k_deal_max_days. Deals under k_goods_min_size of that are
  /// not worth the player's time.
  static inline double k_goods_size = 0.3;
  static inline double k_goods_min_size = 0.01;
  static inline double k_goods_neighbour = 0.1;
  /// What the shortest way between the capitals adds; the far side of the
  /// world adds nothing. Without it, equal offers went out in alphabetical
  /// order.
  static inline double k_goods_near = 0.1;

  /// Alliances rank ahead of trade when both would do.
  static inline double k_alliance_priority = 0.5;
  /// Relation lost by saying no to an alliance or a trade agreement. Letting
  /// an offer lapse costs nothing.
  static inline double k_decline_relation = 0.03;
};

/// One day: drops offers that ran out or no longer make sense, and on
/// weighing days may add some. Called from WorldState::advance_day. Does
/// nothing without a player country.
void apply_offers_day(WorldState& world) noexcept;

/// The best peacetime offer any AI country would make the player today,
/// ignoring the gap between offers and the limit on open ones. Alliances,
/// trade agreements and goods take turns, so shortages, which last for years,
/// do not drown out the rest: of those with a case, the sort the player heard
/// of longest ago goes first. False when
/// none has reason enough. (For the weighing, tests and tools.)
[[nodiscard]] bool best_offer(const WorldState& world, DiploOffer& out);

/// Days of its own use `country` holds of a good; negative when it uses none.
[[nodiscard]] double days_of_good(const WorldState& world, std::string_view country,
                                  DealGood good);

/// The peace AI country `from` would offer the player today. False when they
/// are not at war or it would rather fight on.
[[nodiscard]] bool peace_offer(const WorldState& world, std::string_view from, DiploOffer& out);

/// Whether accepting it would still work.
[[nodiscard]] bool offer_stands(const WorldState& world, const DiploOffer& offer);

/// Accepts an open offer and carries it out. False when it is gone or no
/// longer stands (it is then dropped).
bool accept_offer(WorldState& world, std::uint32_t id);
/// Turns it down. False when it is gone.
bool decline_offer(WorldState& world, std::uint32_t id);

} // namespace gsg
