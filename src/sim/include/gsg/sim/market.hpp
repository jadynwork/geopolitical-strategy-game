#pragma once
// The market: what one country will sell another, for how much, and why not.
// The Market page and AI countries both buy through these calls, so everyone
// trades on the same rules. The market owns the terms, the prices and the
// record of who sold what to whom; goods are moved by diplomacy.hpp and
// companies belong to forces.hpp.
//
// How a seller sees a buyer decides the terms (market_terms):
//   Closed   at war, under sanctions, hostile, distrusted, or cut off
//   Basic    everyone else: goods, and equipment at a markup
//   Partner  a trade agreement or warm relations: equipment at the list
//            price, troops for hire and trainers
//   Ally     an alliance: all of that for less, and licences
//
// Equipment is sold in sets (equipment.hpp). Countries with the industry for
// it build modern sets for others, a few at a time, and the buyer depends on
// them for spare parts: a seller that no longer deals with a buyer also stops
// the parts, and those sets fight worse and worse. A licence ends that, since
// its holder builds the design and its parts at home.
//
// Troops for hire are a seller's own company, lent for a while. It changes
// owner, fights and is paid like any other company of the buyer's, and goes
// home with whatever it lost and learned when the contract ends. It is called
// home at once when the buyer goes to war with its country or that country's
// friends (the unused part of the fee goes back), and a company that is wiped out abroad costs the buyer goodwill.

#include "gsg/sim/forces.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace gsg {

struct EquipmentSpec;
class WorldState;

enum class MarketTerms : std::uint8_t { Closed = 0, Basic, Partner, Ally };

/// Why a listing is locked.
enum class MarketBlock : std::uint8_t {
  None = 0,
  War,
  BuyerSanctions,   ///< the buyer has sanctions on the seller
  SellerSanctions,  ///< the seller has sanctions on the buyer
  Hostile,
  Distrust,      ///< relations are cold, or the seller denounces the buyer
  FoughtFriend,  ///< the buyer is at war with a friend of the seller
  NeedsPartner,
  NeedsAlliance,
  SellerBusy,  ///< it needs its own army: it is at war or has too few companies
  NothingToSell,
  BuyerFull,
  BuyerBroke,
  FactoriesBusy,  ///< the seller already builds all it can for others
  Unwanted,       ///< the buyer has no use for it
  TooMany,  ///< the buyer already has all the hired companies it may have
};

struct MarketParams {
  /// A seller under this relation to the buyer sells it goods only.
  static inline double k_distrust_relation = -0.15;
  /// Without a trade agreement, relations this warm make a partner.
  static inline double k_partner_relation = 0.35;
  /// Price against the list price for each of the terms.
  static inline double k_basic_price = 1.25;
  static inline double k_ally_price = 0.9;

  /// Hiring a company for k_hire_days costs this share of what its units
  /// cost new, up to twice as much for a fully experienced one.
  static constexpr std::uint64_t k_hire_days = 180;
  static inline double k_hire_fee_share = 0.35;
  /// Days a hired company needs to arrive, and to get home.
  static constexpr std::uint32_t k_hire_travel_days = 14;
  /// A company under this share of its men is not for hire.
  static inline double k_hire_min_strength = 0.8;
  /// Hired companies one country may have at a time.
  static constexpr int k_hire_max = 3;
  /// Relation with its country lost when a hired company is wiped out.
  static inline double k_hire_loss_relation = 0.15;
  /// An AI country pays for troops, equipment, licences and trainers only what
  /// its treasury holds this many times over, whoever sells.
  static inline double k_ai_hire_reserve = 6.0;

  /// Equipment sells for this times what a set costs to build.
  static inline double k_gear_markup = 1.15;
  /// Sets out of the seller's depots are used: this times what one costs to
  /// build, the same for everyone, so nobody earns by passing them on.
  static inline double k_used_price = 0.7;
  /// Sets in an order, and the days it travels once built.
  static constexpr int k_gear_lot = 3;
  static constexpr std::uint64_t k_gear_travel_days = 14;
  /// A country whose industry keeps this many modern sets sells them abroad,
  /// building this share of that number at a time for others.
  static constexpr int k_export_capacity = 8;
  static inline double k_export_share = 0.34;
  /// A licence to build a design costs this many sets of it.
  static inline double k_licence_price_sets = 4.0;
  /// Relation lost with a country whose enemy you arm.
  static inline double k_arming_enemy_relation = 0.05;
  /// A cut-off seller's sets lose up to k_parts_loss of their strength over
  /// k_parts_days without spare parts.
  static inline double k_parts_loss = 0.5;
  static inline double k_parts_days = 120.0;
  /// Foreign trainers: a team's fee for each man, $M, the days it takes, the
  /// experience it adds, and what the company they come from must have. That
  /// company is out of action for as long.
  static inline double k_trainer_musd = 0.15;
  static constexpr std::uint32_t k_trainer_days = 30;
  static inline double k_trainer_gain = 0.10;
  static inline double k_trainer_experience = 0.25;
  /// An AI country buys a good when it has less than this many days of it left
  /// and the treasury holds this many times the price. Private trade
  /// (world_resources) already covers the day to day; this is a reserve for
  /// those who can afford one.
  static inline double k_ai_goods_days = 5.0;
  static inline double k_ai_goods_reserve = 20.0;
  /// Days between AI visits to the market.
  static constexpr std::uint64_t k_ai_days = 30;
};

/// A company fighting for another country under contract.
struct HiredCompany {
  std::uint32_t company{0};
  std::string name;         ///< its name, for the news once it is gone
  std::string hirer;        ///< who pays for it
  std::string home;         ///< the country it belongs to
  std::string home_region;  ///< where it goes back to
  std::uint64_t day_ends{0};
  double fee_musd{0.0};  ///< paid; its country returns the unused part when it calls it home

  [[nodiscard]] friend bool operator==(const HiredCompany&, const HiredCompany&) = default;
};

/// Equipment on its way to a buyer, paid for.
struct GearOrder {
  std::string seller;
  std::string buyer;
  std::string item;  ///< EquipmentSpec id
  int sets{0};
  double price_musd{0.0};
  std::uint64_t day_arrives{0};

  [[nodiscard]] friend bool operator==(const GearOrder&, const GearOrder&) = default;
};

/// Sets a country bought from one seller, which it needs for spare parts.
struct GearSource {
  std::string seller;
  std::string item;
  int sets{0};
  bool cut{false};  ///< the seller stopped sending parts on day_cut
  std::uint64_t day_cut{0};

  [[nodiscard]] friend bool operator==(const GearSource&, const GearSource&) = default;
};

/// News of the player's deals (not saved). `what` is a company's name or an
/// EquipmentSpec id; `seller` is whose it was, `buyer` who paid.
struct MarketNews {
  enum class How : std::uint8_t {
    Ended,       ///< a hired company went home
    CalledHome,  ///< its country took it back
    Lost,        ///< it was wiped out
    Delivered,
    Cancelled,  ///< the seller changed its mind; the money went back
    PartsCut,   ///< no more spare parts
  };
  std::uint64_t day{0};
  std::string what;
  std::string seller;
  std::string buyer;
  How how{How::Ended};
};

struct MarketState {
  std::vector<HiredCompany> hired;  ///< by company id
  std::vector<GearOrder> orders;    ///< oldest first
  /// By buyer: where its foreign equipment came from.
  std::map<std::string, std::vector<GearSource>, std::less<>> sources;
  std::vector<MarketNews> news;  ///< newest last, kept to k_news_keep
  static constexpr std::size_t k_news_keep = 16;

  [[nodiscard]] const HiredCompany* find(std::uint32_t company) const noexcept;

  [[nodiscard]] friend bool operator==(const MarketState& a, const MarketState& b) noexcept {
    return a.hired == b.hired && a.orders == b.orders && a.sources == b.sources;
  }
};

/// The terms `seller` gives `buyer` on anything but goods, and what stands in
/// the way when they are Closed.
[[nodiscard]] MarketTerms market_terms(const WorldState& world, std::string_view seller,
                                       std::string_view buyer, MarketBlock* block = nullptr);
/// Why the pair cannot trade goods. None when it can.
[[nodiscard]] MarketBlock goods_block(const WorldState& world, std::string_view seller,
                                      std::string_view buyer) noexcept;
/// Price against the list price.
[[nodiscard]] double market_price_factor(MarketTerms terms) noexcept;

/// One seller's offer to one buyer.
struct HireQuote {
  std::string seller;
  std::uint32_t company{0};
  MarketTerms terms{MarketTerms::Closed};
  MarketBlock block{MarketBlock::None};
  double fee_musd{0.0};
};
/// Every company `buyer` could hire that is of this role, one for each
/// seller (its strongest): open ones first, best value for money within each
/// of the terms, then the locked ones, warmest relations first.
[[nodiscard]] std::vector<HireQuote> hire_quotes(const WorldState& world, std::string_view buyer,
                                                 CompanyRole role);
/// What hiring this one company would take.
[[nodiscard]] HireQuote hire_quote(const WorldState& world, std::string_view buyer,
                                   std::uint32_t company);
/// Pays the fee and moves the company to the buyer's capital. Checks the rules
/// again; the reason it failed goes to `block`.
bool hire_company(WorldState& world, std::string_view buyer, std::uint32_t company,
                  MarketBlock* block = nullptr);
/// Sends a hired company home before its time. No refund.
bool dismiss_hired(WorldState& world, std::uint32_t company);

/// One country's offer of equipment, a licence or trainers to another.
struct GearQuote {
  std::string seller;
  std::string buyer;
  std::string item;  ///< EquipmentSpec id; empty for trainers
  int sets{0};
  std::uint32_t company{0};  ///< who the trainers would teach
  double price_musd{0.0};
  std::uint64_t days{0};
  MarketTerms terms{MarketTerms::Closed};
  MarketBlock block{MarketBlock::None};
};
/// Modern sets a country's own industry can build for others at a time. 0 for
/// one that does not export.
[[nodiscard]] int export_capacity(const WorldState& world, std::string_view country) noexcept;
/// Whether the seller builds this for others: the ordinary modern sets, and the
/// vehicles it designed itself (D-062) while they are in production.
[[nodiscard]] bool exports_gear(const WorldState& world, std::string_view seller,
                                const EquipmentSpec& spec);
/// Everything modern that is traded for a unit type, the ordinary sets and every
/// country's finished designs, strongest first.
[[nodiscard]] std::vector<const EquipmentSpec*> gear_on_market(const WorldState& world, UnitKind unit);
/// Sets it could sell now: spare ones, and for modern designs what its
/// factories still have room for.
[[nodiscard]] int sets_for_sale(const WorldState& world, std::string_view seller,
                                std::string_view item) noexcept;
/// Sets an AI country needs to re-equip one more company with this, the most
/// experienced that has something weaker and none on the way.
/// The player buys k_gear_lot at a time.
[[nodiscard]] int sets_wanted(const WorldState& world, std::string_view buyer,
                              std::string_view item);

/// Everyone who sells the item to `buyer`: open offers first, friends before
/// others and then the cheapest, then the locked ones.
[[nodiscard]] std::vector<GearQuote> gear_sellers(const WorldState& world, std::string_view buyer,
                                                  std::string_view item);
/// Everyone who would buy it from `seller`, the best price first.
[[nodiscard]] std::vector<GearQuote> gear_buyers(const WorldState& world, std::string_view seller,
                                                 std::string_view item);
/// Pays and sends the sets on their way (or to the factory first).
bool order_gear(WorldState& world, std::string_view seller, std::string_view buyer,
                std::string_view item, MarketBlock* block = nullptr);

/// The same for the right to build a design at home. Allies only.
[[nodiscard]] std::vector<GearQuote> licence_sellers(const WorldState& world,
                                                     std::string_view buyer, std::string_view item);
[[nodiscard]] std::vector<GearQuote> licence_buyers(const WorldState& world,
                                                    std::string_view seller, std::string_view item);
bool buy_licence(WorldState& world, std::string_view seller, std::string_view buyer,
                 std::string_view item, MarketBlock* block = nullptr);

/// And for trainers, who teach the buyer's greenest company up to Regular.
[[nodiscard]] std::vector<GearQuote> trainer_sellers(const WorldState& world,
                                                     std::string_view buyer);
[[nodiscard]] std::vector<GearQuote> trainer_buyers(const WorldState& world,
                                                    std::string_view seller);
bool hire_trainers(WorldState& world, std::string_view seller, std::string_view buyer,
                   MarketBlock* block = nullptr);
/// The company its trainers would come from, the least experienced that will
/// do; 0 when none is free.
[[nodiscard]] std::uint32_t trainer_company(const WorldState& world, std::string_view country) noexcept;
/// Companies of the country below Regular that are its own and can train.
[[nodiscard]] int green_companies(const WorldState& world, std::string_view country) noexcept;

/// Strength [0, 1] the owner's sets of an item fight at: 1 unless a seller
/// cut it off, then less as the parts run out. equipment_parts01 reads it.
[[nodiscard]] double parts_supply(const WorldState& world, std::string_view owner,
                                  std::string_view item) noexcept;

/// Whether an AI country is looking for troops to hire.
[[nodiscard]] bool wants_troops(const WorldState& world, std::string_view country);

/// Attack and defence of a company's units at full strength, for comparing.
[[nodiscard]] double company_power(const Company& company) noexcept;

/// One day: contracts end, and once a month AI countries go shopping. Called
/// from WorldState::advance_day.
void apply_market_day(WorldState& world) noexcept;

} // namespace gsg
