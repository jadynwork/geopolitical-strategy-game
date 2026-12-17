#pragma once

/// Sectors and supply chains (economy stage 6a).
///
/// Every function here is pure and deterministic. The numbers in
/// IndustryParams are MODEL PARAMETERS: a stylized input-output structure
/// (how much of each sector's gross output is bought-in inputs, and from
/// which sectors), and adjustment speeds. They are not statistics for any one
/// country. The real figures come from the sourced statistics pack
/// (data/world/statistics/indicators.csv): agriculture, industry and
/// manufacturing value added, and natural-resource rents, as shares of GDP,
/// plus the trade shares that the external sector (stage 5) already reads.
///
/// Sectors: agriculture, extraction (mining, oil and gas), manufacturing,
/// other industry (construction and utilities), services.
///   agriculture   = agriculture_va
///   extraction    = min(natural_resource_rents, industry_va − manufacturing_va)
///                   (rents stand in for mining value added, which the pack lacks)
///   manufacturing = manufacturing_va (when missing: 0, and the rest of
///                   industry counts as other industry)
///   other industry = industry_va − manufacturing − extraction
///   services      = 100 − agriculture − industry (the residual, which also
///                   holds net product taxes)
///   shares are then normalised to sum to 1.
///
/// Supply chains (Leontief in the short run, substitution over time):
///   blocked  = share of the rest of the world (weighted by GDP in US dollars)
///              that the country cannot trade with: sanctions either way, war,
///              or a hostile relation
///   shock    = max(0, blocked − blocked at the start)
///   adapted' = adapted + k_adaptation · (shock − adapted) · dt
///              (firms find other suppliers and markets; when the block lifts,
///              adapted falls back with the shock)
///   missing  = (1 − diversion) · max(0, shock − adapted)
///              share of partners still lost (half is re-routed at once)
///   import penetration p = m0 / (1 − x0 + m0)       imported share of domestic use
///   direct loss_j = intermediate_j · p · missing    imported inputs that do not arrive
///   loss_j  += Σ_i mix_ij · intermediate_j · (1 − p) · loss_i
///              (a domestic supplier short of inputs ships less downstream;
///               four rounds, capped at 1)
///   supply factor F = 1 − Σ_j share_j · loss_j
///   Potential output is multiplied by F, and GDP moves by the day's change in
///   F (a level line), so the output gap does not mistake a supply loss for
///   weak demand. Lost export markets (exports · missing) are a demand line in
///   the external sector, and the current account loses both sides.
///   Inflation supply term = k_scarcity_inflation · (1 − F): prices stay
///   higher while inputs are scarce, and ease as firms adapt.

#include <array>
#include <cstddef>

namespace gsg {

enum class Sector : std::size_t {
  agriculture = 0,
  extraction = 1,
  manufacturing = 2,
  other_industry = 3,
  services = 4,
};

inline constexpr std::size_t k_sector_count = 5;

using SectorArray = std::array<double, k_sector_count>;

struct IndustryParams {
  /// Intermediate inputs as a share of each sector's gross output
  /// (agriculture, extraction, manufacturing, other industry, services).
  /// Stylized values in the range national input-output tables report:
  /// manufacturing buys the most of its output value, services the least.
  static constexpr SectorArray k_intermediate_share{0.45, 0.35, 0.70, 0.55, 0.35};
  /// Where each buying sector's inputs come from. Row = supplier, column =
  /// buyer; each column sums to 1. Stylized: manufacturing buys mostly
  /// manufactured parts and services; services buy mostly services.
  static constexpr std::array<SectorArray, k_sector_count> k_input_mix{{
      // buyer:  agri  extr  manu  other serv
      SectorArray{0.25, 0.00, 0.10, 0.00, 0.05}, // from agriculture
      SectorArray{0.10, 0.20, 0.15, 0.15, 0.05}, // from extraction
      SectorArray{0.35, 0.30, 0.45, 0.40, 0.20}, // from manufacturing
      SectorArray{0.05, 0.15, 0.05, 0.15, 0.05}, // from other industry
      SectorArray{0.25, 0.35, 0.25, 0.30, 0.65}, // from services
  }};
  /// Share of trade with newly blocked partners that is re-routed at once
  /// (through third countries, re-exports, other buyers and sellers of the
  /// same goods). The rest is lost until firms adapt.
  static constexpr double k_immediate_diversion = 0.5;
  /// Yearly share of a lost-supplier gap that firms replace (half-life about
  /// 1.4 years).
  static constexpr double k_adaptation_rate = 0.5;
  /// Rounds of downstream propagation through domestic suppliers.
  static constexpr int k_propagation_rounds = 4;
  /// Yearly inflation points per point of output lost to missing inputs.
  static constexpr double k_scarcity_inflation = 1.0;
  static constexpr double k_days_per_year = 365.0;
};

/// Saved per-country sector and supply-chain state.
struct IndustryState {
  /// Value-added shares at the start (sum to 1). All 0 when the pack lacks
  /// agriculture or industry value added: the sector accounts are then off.
  SectorArray shares{};
  /// Imported share of domestic use, from the stage 5 trade shares. Negative
  /// when unknown (no trade data): supply chains cannot be cut from abroad.
  double import_penetration{-1.0};
  /// Blocked share of world trade at calibration, and whether it is set.
  double blocked0{0.0};
  bool blocked_set{false};
  /// Share of the lost-partner shock that firms have replaced.
  double adapted{0.0};
  /// Supply factor F on potential output (1 = no missing inputs).
  double supply_factor{1.0};

  [[nodiscard]] bool active() const noexcept {
    double sum = 0.0;
    for (const double s : shares) {
      sum += s;
    }
    return sum > 0.0;
  }
  [[nodiscard]] bool trades() const noexcept { return import_penetration >= 0.0; }

  [[nodiscard]] friend bool operator==(const IndustryState&, const IndustryState&) = default;
};

/// Why the supply-chain numbers are what they are (ephemeral).
struct IndustryExplain {
  double blocked{0.0};   ///< share of world trade blocked today
  double shock{0.0};     ///< blocked above the start
  double missing{0.0};   ///< shock not yet replaced
  SectorArray loss{};    ///< share of each sector's output lost to missing inputs
  double supply_factor{1.0};
  double supply_change{0.0};    ///< F_today / F_yesterday − 1
  double scarcity_inflation{0.0}; ///< Phillips supply term, yearly
};

/// Value-added shares from percent-of-GDP figures. `manufacturing` < 0 means
/// missing. Returns all zeros when agriculture or industry is not usable.
[[nodiscard]] SectorArray sector_shares(double agriculture_pct, double industry_pct,
                                        double manufacturing_pct,
                                        double resource_rents_pct) noexcept;

/// m0 / (1 − x0 + m0), clamped to [0, 1]. Negative when either share is not
/// positive.
[[nodiscard]] double import_penetration(double export_share, double import_share) noexcept;

/// Share of each sector's output lost when `missing` of foreign suppliers are
/// gone, after domestic propagation.
[[nodiscard]] SectorArray supply_losses(double import_penetration, double missing) noexcept;

/// 1 − Σ share_j · loss_j, floored at 0.
[[nodiscard]] double supply_factor(const SectorArray& shares, const SectorArray& losses) noexcept;

/// adapted after dt years of moving toward `shock` at k_adaptation_rate.
[[nodiscard]] double adapt(double adapted, double shock, double dt_years) noexcept;

} // namespace gsg
