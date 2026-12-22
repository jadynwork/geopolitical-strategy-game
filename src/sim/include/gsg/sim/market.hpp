#pragma once
// The market: what one country will sell another, for how much, and why not.
// The Market page and AI countries both buy through these calls, so everyone
// trades on the same rules. The market owns the terms, the prices and the
// record of who sold what to whom; goods are moved by diplomacy.hpp and
// companies belong to forces.hpp.
//
// How a seller sees a buyer decides the terms (market_terms):
//   Closed   at war, under sanctions, hostile, distrusted, or cut off
//   Basic    everyone else: goods, and older gear at a markup
//   Partner  a trade agreement or warm relations: more, at the list price
//   Ally     an alliance: everything, for less
//
// Troops for hire are a seller's own company, lent for a while. It changes
// owner, fights and is paid like any other company of the buyer's, and goes
// home with whatever it lost and learned when the contract ends. It is called
// home at once when the buyer goes to war with its country or that country's
// friends, and a company that is wiped out abroad costs the buyer goodwill.

#include "gsg/sim/forces.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace gsg {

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
  /// An AI country at war hires when it can pay the fee this many times over.
  static inline double k_ai_hire_reserve = 6.0;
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

  [[nodiscard]] friend bool operator==(const HiredCompany&, const HiredCompany&) = default;
};

/// What happened to a contract that is over, for the news (not saved).
struct HireOutcome {
  enum class How : std::uint8_t { Ended, CalledHome, Lost };
  std::uint64_t day{0};
  std::string company;
  std::string home;
  std::string hirer;
  How how{How::Ended};
};

struct MarketState {
  std::vector<HiredCompany> hired;  ///< by company id
  std::vector<HireOutcome> news;    ///< newest last, kept to k_news_keep
  static constexpr std::size_t k_news_keep = 16;

  [[nodiscard]] const HiredCompany* find(std::uint32_t company) const noexcept;

  [[nodiscard]] friend bool operator==(const MarketState& a, const MarketState& b) noexcept {
    return a.hired == b.hired;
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

/// Whether an AI country is looking for troops to hire.
[[nodiscard]] bool wants_troops(const WorldState& world, std::string_view country);

/// Attack and defence of a company's units at full strength, for comparing.
[[nodiscard]] double company_power(const Company& company) noexcept;

/// One day: contracts end, and once a month AI countries go shopping. Called
/// from WorldState::advance_day.
void apply_market_day(WorldState& world) noexcept;

} // namespace gsg
