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
///     of both stances (world_state.hpp, bilateral relations).
///   Propose trade agreement: the target accepts when the pair can trade and
///     relation > k_pact_accept_relation. While it holds the relation climbs
///     toward k_pact_relation_target and both treasuries earn
///     k_pact_income_rate of the smaller GDP a year (compared in dollars). Cancel costs
///     k_pact_cancel_penalty of relation.
///   Sell / buy food, energy or materials: a one-off government deal. The
///     seller ships stock above k_deal_seller_keep_days of its own use, up to
///     k_deal_max_days of the buyer's use and only as much as the buyer has
///     room for below k_deal_buyer_target_days of its use. Price per unit is
///     halfway between what the good is worth to each side
///     (k_*_gdp_share of its GDP per year of its use, in buyer units), times
///     (1 - k_trade_relation_discount * relation), less
///     k_deal_pact_discount with a trade agreement. The buyer pays from its
///     treasury (an AI buyer refuses a deal it cannot pay; the player's
///     purchase fails the same way); the seller receives the same value in
///     its own units. Each deal adds k_deal_relation_bonus. These are
///     government-to-government deals, so they touch the treasury even for
///     fiscal-calibrated countries (whose private resource trade does not).
///   Send aid: k_aid_gdp_share of the donor's GDP (at least k_aid_min),
///     capped by its treasury (send_aid).
///   Propose alliance: the target accepts when relation >=
///     k_relation_friendly_threshold, the pair can trade and is not at war.
///     Both stances are raised to at least the friendly threshold so the
///     daily alliance rule keeps it. Leave alliance sets the actor's stance
///     to 0 and ends it.
///   Impose / lift sanctions, declare war / make peace: world_state rules.

#include "gsg/sim/world_state.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace gsg {

struct DiplomacyParams {
  /// Share of the donor's GDP sent by one "Send aid".
  static constexpr double k_aid_gdp_share = 0.005;
  /// Smallest aid package (placeholder worlds with tiny GDP).
  static constexpr double k_aid_min = 10.0;
  /// Largest shipment, in days of the buyer's use.
  static constexpr double k_deal_max_days = 30.0;
  /// The seller keeps at least this many days of its own use.
  static constexpr double k_deal_seller_keep_days = 60.0;
  /// The buyer stocks up to this many days of its own use.
  static constexpr double k_deal_buyer_target_days = 120.0;
  /// A deal smaller than this many days of the buyer's use is not offered.
  static constexpr double k_deal_min_days = 1.0;
  /// Yearly cost of a good as a share of the buyer's GDP: the price anchor
  /// for government deals (treasury units are GDP units).
  static constexpr double k_food_gdp_share = 0.04;
  static constexpr double k_energy_gdp_share = 0.04;
  static constexpr double k_materials_gdp_share = 0.03;
  /// Price cut between trade agreement partners.
  static constexpr double k_deal_pact_discount = 0.1;
  /// Relation gained by both sides from each completed deal.
  static constexpr double k_deal_relation_bonus = 0.02;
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
enum class DealGood : std::uint8_t { Food, Energy, Materials };
[[nodiscard]] ResourceDeal plan_resource_deal(const WorldState& world, std::string_view seller,
                                              std::string_view buyer, DealGood good);

}  // namespace gsg
