#pragma once

/// Player diplomacy: every action one country can take toward another, with
/// whether it is open right now, what it will do, and the other side's answer.
///
/// The right-click country menu and the Diplomacy page both read
/// `diplomacy_options` and act through `perform_diplomacy`, so the menu can
/// never offer an action the rules would refuse without saying why.
///
/// Actions and their rules (PLACEHOLDER values in DiplomacyParams and
/// EconomyParams):
///   Improve relations / Stop improving / Denounce: the actor's directed
///     stance toward the target (+1, 0, -1). Relation drifts toward the mean
///     of both stances (world_state.hpp, bilateral relations). A government
///     can work on max_outreach countries at once; allies don't count.
///   Propose trade agreement: the target accepts when the pair can trade and
///     relation + 0.5 * its stance toward the actor > k_pact_accept_relation. While it holds the relation target
///     is lifted (pact_relation_target, up to k_pact_relation_target), an AI
///     partner adds AssessmentParams::k_trade_pact to its stance, and both
///     treasuries earn
///     k_pact_income_rate of the smaller GDP a year (compared in dollars), each
///     further agreement less than the one before (k_pact_next_share). Cancel costs
///     k_pact_cancel_penalty of relation.
///   Sell / buy food, energy or materials: a one-off government deal. The
///     seller ships stock above k_deal_seller_keep_days of its own use, up to
///     k_deal_max_days of the buyer's use and only as much as the buyer has
///     room for below k_deal_buyer_target_days of its use. Price per unit is
///     halfway between what the good is worth to each side
///     (k_*_gdp_share of its GDP per year of its use, in buyer units), at most
///     k_deal_seller_max_markup of what it is worth to the seller, times
///     (1 - k_trade_relation_discount * relation), less
///     k_deal_pact_discount with a trade agreement. The buyer pays from its
///     treasury (an AI buyer refuses a deal it cannot pay; the player's
///     purchase fails the same way); the seller receives the same value in
///     its own units. A deal that fills a shortage adds up to
///     k_deal_relation_bonus (deal_goodwill), so passing goods back and
///     forth wins nobody over. These are
///     government-to-government deals, so they touch the treasury even for
///     fiscal-calibrated countries (whose private resource trade does not).
///   Send aid: k_aid_gdp_share of the donor's GDP (at least k_aid_min
///     in placeholder worlds),
///     capped by its treasury, converted to the recipient's units. Goodwill
///     follows the gift's share of the recipient's GDP (k_aid_relation_*).
///     One-off relation changes (aid, deals) fade like any relation unless
///     stances or an agreement hold them up.
///   Ask for aid (D-071): only toward an economy k_ask_size times the actor's
///     or more. The target gives k_ask_gdp_share of the actor's GDP, at most
///     k_ask_max_musd and never more than its own aid package, when relations are at least
///     k_ask_relation. It takes k_ask_capital of political capital and
///     k_ask_relation_cost of relation, which is what limits it.
///   Propose alliance: the target accepts when relation >=
///     k_relation_friendly_threshold, the pair can trade, is not at war, and
///     (for an AI target) its own assessment of the actor is not negative.
///     While allied, the AI's monthly reassessment keeps its stance friendly
///     unless that reading turns negative (world_assessment.cpp).
///     Both stances are raised to at least the friendly threshold so the
///     daily alliance rule keeps it. Leave alliance sets the actor's stance
///     to 0 and ends it.
///   Impose / lift sanctions, declare war / make peace: world_state rules.

#include "gsg/sim/world_state.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace gsg {

struct DiplomacyParams {
  /// Share of the donor's GDP sent by one "Send aid".
  static inline double k_aid_gdp_share = 0.005;
  /// Smallest aid package, in treasury units. Only for placeholder worlds
  /// without real money: in the real one it took all a poor country had.
  static inline double k_aid_min = 10.0;
  /// Relation per unit of aid as a share of the recipient's GDP (a gift of
  /// 0.25% of its GDP buys +0.05), capped per gift and scaled by
  /// (1 - relation) so goodwill gets harder to buy as relations warm.
  static inline double k_aid_relation_per_gdp_share = 20.0;
  static inline double k_aid_relation_cap = 0.05;
  /// Asking for aid: how many times bigger the giver's economy must be, what
  /// it gives as a share of the asker's GDP and at most ($M), the relation it takes, and what
  /// asking costs in political capital and in relation.
  static inline double k_ask_size = 100.0;
  static inline double k_ask_gdp_share = 0.02;
  static inline double k_ask_max_musd = 50.0;
  static inline double k_ask_relation = 0.2;
  static inline double k_ask_capital = 1.0;
  static inline double k_ask_relation_cost = 0.1;
  /// Largest shipment, in days of the buyer's use.
  static inline double k_deal_max_days = 30.0;
  /// The seller keeps at least this many days of its own use.
  static inline double k_deal_seller_keep_days = 60.0;
  /// The buyer stocks up to this many days of its own use. Not more than a
  /// seller keeps, or a country could buy cheap and sell the same goods on.
  static inline double k_deal_buyer_target_days = 60.0;
  /// The most a seller is paid, in times what the good is worth at home.
  static inline double k_deal_seller_max_markup = 2.0;
  /// A deal smaller than this many days of the buyer's use is not offered.
  static inline double k_deal_min_days = 1.0;
  /// Yearly cost of a good as a share of the buyer's GDP: the price anchor
  /// for government deals (treasury units are GDP units).
  static inline double k_food_gdp_share = 0.04;
  static inline double k_energy_gdp_share = 0.04;
  static inline double k_materials_gdp_share = 0.03;
  /// Price cut between trade agreement partners.
  static inline double k_deal_pact_discount = 0.1;
  /// Relation gained by both sides from a deal whose goods the buyer was short
  /// of: under k_deal_seller_keep_days of its own use.
  static inline double k_deal_relation_bonus = 0.02;
  /// Countries a government can improve relations with at once:
  /// k_outreach_base + k_outreach_mass times its mass, rounded.
  static inline double k_outreach_base = 3.0;
  static inline double k_outreach_mass = 5.0;
};

enum class DiploAction : std::uint8_t {
  ImproveRelations,
  StopImproving,
  Denounce,
  ProposeTradePact,
  CancelTradePact,
  SellFood,
  SellEnergy,
  SellMaterials,
  BuyFood,
  BuyEnergy,
  BuyMaterials,
  SendAid,
  ProposeAlliance,
  LeaveAlliance,
  ImposeSanctions,
  LiftSanctions,
  DeclareWar,
  MakePeace,
  AskForAid,
  Count,
};

enum class DiploGroup : std::uint8_t { Relations, Trade, Alliance, Hostile };

[[nodiscard]] std::string_view diplo_group_name(DiploGroup group) noexcept;

struct DiploOption {
  DiploAction action = DiploAction::ImproveRelations;
  DiploGroup group = DiploGroup::Relations;
  std::string label;
  /// Open right now (the target would at least consider it).
  bool available = false;
  /// What it does when available; why not when it is not.
  std::string detail;
};

/// Every action `actor` has toward `target`, in menu order. Actions that do
/// not apply to the current state (lift sanctions while none are on) are
/// left out; actions that apply but are refused now are listed with
/// available == false and the reason in `detail`. Empty when either id is
/// unknown or they are the same country.
[[nodiscard]] std::vector<DiploOption> diplomacy_options(const WorldState& world,
                                                         std::string_view actor,
                                                         std::string_view target);

/// What one "Send aid" from `actor` costs it, in its treasury units.
[[nodiscard]] double aid_amount(const WorldState& world, std::string_view actor);
/// What `target` would give `actor` if asked for aid, in the actor's treasury
/// units. 0 when its economy is not big enough for that.
[[nodiscard]] double aid_on_request(const WorldState& world, std::string_view actor,
                                    std::string_view target);

struct DiploResult {
  bool done = false;
  std::string message;
};

/// Carry out one action. Re-checks the rules, so a stale menu cannot break
/// them. The message says what happened, or why the other side said no.
DiploResult perform_diplomacy(WorldState& world, std::string_view actor,
                              std::string_view target, DiploAction action);

/// One-line summary of the pair for the menu header, e.g.
/// "Relations +0.12 (neutral) · Trade agreement · Allied".
[[nodiscard]] std::string relation_summary(const WorldState& world, std::string_view actor,
                                           std::string_view target);

/// Planned government resource deal (exposed for tests and the menu).
struct ResourceDeal {
  double quantity = 0.0;
  /// What the buyer pays, in the buyer's treasury units.
  double price = 0.0;
  /// The same money in the seller's units (convert_treasury).
  double proceeds = 0.0;
};
[[nodiscard]] ResourceDeal plan_resource_deal(const WorldState& world, std::string_view seller,
                                              std::string_view buyer, DealGood good);
/// Every country's stores and economy, read in one pass over the regions, so
/// the market can price thousands of pairs without walking the map for each.
struct GoodsBook {
  static constexpr std::size_t k_goods = static_cast<std::size_t>(DealGood::Count);
  struct Row {
    double gdp = 0.0;
    std::array<double, k_goods> stock{};
    std::array<double, k_goods> use{};    ///< a day
    std::array<double, k_goods> spare{};  ///< above k_deal_seller_keep_days
    std::array<double, k_goods> room{};   ///< below k_deal_buyer_target_days
  };
  std::vector<Row> rows;  ///< in the order of WorldState::countries()
};
[[nodiscard]] GoodsBook goods_book(const WorldState& world);
/// The same deal as plan_resource_deal below, priced from the book. `seller`
/// and `buyer` are positions in WorldState::countries().
[[nodiscard]] ResourceDeal plan_resource_deal(const WorldState& world, const GoodsBook& book,
                                              std::size_t seller, std::size_t buyer,
                                              DealGood good);
/// The smallest deal worth making for this buyer, in units of the good.
[[nodiscard]] double smallest_deal(const GoodsBook& book, std::size_t buyer,
                                   DealGood good) noexcept;
/// What `country` uses of a good in a day.
[[nodiscard]] double daily_use_of(const WorldState& world, std::string_view country,
                                  DealGood good) noexcept;
/// Whether that deal can go ahead: the pair trades, the seller has goods to
/// spare, the buyer has room for them and can pay.
[[nodiscard]] bool resource_deal_open(const WorldState& world, std::string_view seller,
                                      std::string_view buyer, DealGood good);
/// Relation the deal would add: k_deal_relation_bonus times the share of the
/// shipment that fills stores holding under k_deal_seller_keep_days. A seller
/// never sells below that line, so goods sent back and forth earn nothing.
[[nodiscard]] double deal_goodwill(const WorldState& world, std::string_view seller,
                                   std::string_view buyer, DealGood good);
/// Countries `country` can improve relations with at once, and how many it
/// is working on now. Allies don't count.
[[nodiscard]] int max_outreach(const WorldState& world, std::string_view country) noexcept;
[[nodiscard]] int running_outreach(const WorldState& world, std::string_view country) noexcept;
/// Ships the planned deal and moves the money. False when it cannot be paid.
bool carry_out_deal(WorldState& world, std::string_view seller, std::string_view buyer,
                    DealGood good);
/// Allies the pair and raises both stances to friendly, so the daily alliance
/// rule keeps it.
bool form_alliance(WorldState& world, std::string_view a, std::string_view b);

}  // namespace gsg
