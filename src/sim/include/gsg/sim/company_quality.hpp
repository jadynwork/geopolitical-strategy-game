#pragma once

// How good a company is, and what it takes to keep it so (D-055).
//
// A company's tier is read from its experience. Schools and public trust set
// what recruits bring and how far peacetime training goes, which stops at
// Regular; Veteran and Elite are earned in battle. A country trains only so
// much a day, shared among its companies, and a favored company takes a
// bigger share out of the others'. Refilling a company waters its experience
// down, and one that is wiped out is gone with its name.

#include "gsg/sim/forces.hpp"

#include <cstdint>
#include <string>
#include <string_view>

namespace gsg {

class WorldState;
struct CountryState;

/// Tuning (data/world/rules/tuning.csv). PLACEHOLDERS.
struct CompanyParams {
  /// Experience where each tier starts.
  static inline double k_regular = 0.20;
  static inline double k_veteran = 0.50;
  static inline double k_elite = 0.80;
  /// Recruits bring k_recruit_schooling * education * (0.6 + 0.8 * trust).
  static inline double k_recruit_schooling = 0.30;
  /// Training alone reaches k_regular + k_ceiling_schooling * education, and
  /// always stays short of Veteran.
  static inline double k_ceiling_schooling = 0.25;
  /// Experience a day, times (0.5 + education) and the company's share.
  static inline double k_training_per_day = 0.0006;
  /// A favored company's weight in the country's training and pick of
  /// recruits, against 1 for the others; no share is under k_share_floor.
  static inline double k_favored_weight = 3.0;
  static inline double k_share_floor = 0.25;
  /// Price of one recruit, $M, and the days a full refill takes.
  static inline double k_recruit_musd = 0.10;
  static inline double k_refill_days = 30.0;
  /// Higher resting morale of a Veteran company; twice this for Elite.
  static inline double k_veteran_morale = 0.05;
  /// Losing a Veteran company for good: war exhaustion, and morale of the
  /// country's other companies. Twice and three times as much for Elite.
  static inline double k_loss_exhaustion = 0.01;
  static inline double k_loss_morale = 0.05;
  /// Modern sets a country's industry supports: this times industrial depth
  /// times size squared; each licence adds k_licence_sets.
  static inline double k_modern_sets = 60.0;
  static inline double k_licence_sets = 4.0;
  /// Learning new equipment takes this share of its build days.
  static inline double k_refit_days = 0.5;
  /// AI countries refill a company under this strength, and modernize while
  /// the treasury holds this many times the price.
  static inline double k_ai_refill_strength = 0.75;
  static inline double k_ai_gear_reserve = 20.0;
  /// They replace equipment only with something this much stronger.
  static inline double k_ai_upgrade = 0.1;
};

enum class CompanyTier : std::uint8_t { Militia = 0, Regular, Veteran, Elite };

/// "Militia", "Regular", "Veteran", "Elite".
[[nodiscard]] std::string_view company_tier_name(CompanyTier tier) noexcept;
[[nodiscard]] CompanyTier company_tier(double experience) noexcept;
[[nodiscard]] inline CompanyTier company_tier(const Company& c) noexcept {
  return company_tier(c.experience);
}
/// Experience where a tier starts.
[[nodiscard]] double tier_start(CompanyTier tier) noexcept;
/// Way from the company's tier to the next, [0, 1]; 1 for Elite.
[[nodiscard]] double tier_progress(double experience) noexcept;

struct TrainingOutlook {
  double schooling{0.0};  // population-weighted education, [0, 1]
  double trust{0.0};      // public trust, [0, 1]
  double recruit{0.0};    // experience of an ordinary recruit
  double ceiling{0.0};    // experience training alone can reach
  double per_day{0.0};    // gain of a company with an even share
};
[[nodiscard]] TrainingOutlook training_outlook(const WorldState& world, std::string_view country);
/// The same from a known population-weighted education.
[[nodiscard]] TrainingOutlook training_outlook(const CountryState& country, double schooling) noexcept;
/// A company's share when its owner has `companies` of them, `favored` favored.
[[nodiscard]] double training_share(bool is_favored, int companies, int favored) noexcept;

/// The company's share of the country's training and pick of recruits: 1 is
/// an even share. Favored companies get more and the rest less.
[[nodiscard]] double training_share(const WorldState& world, const Company& company);
/// Experience of the recruits this company would get.
[[nodiscard]] double recruit_experience(const WorldState& world, const Company& company);

/// Favors a company, or stops. False for an unknown company.
bool set_favored(WorldState& world, std::uint32_t company, bool favored);

/// Adds up to `amount` experience, toward Regular and no further (foreign
/// trainers). Returns what was gained.
double train_to_regular(WorldState& world, std::uint32_t company, double amount);

struct RefillQuote {
  ForcesError error{ForcesError::None};
  int men{0};                // recruits it takes (the dead, not the wounded)
  double cost_musd{0.0};
  double experience{0.0};    // the company's afterwards
  int days{0};
};
/// What refilling a company to full strength would take. NoUnits when it is full.
[[nodiscard]] RefillQuote refill_quote(const WorldState& world, std::uint32_t company);
PurchaseResult refill_company(WorldState& world, std::uint32_t company);

} // namespace gsg
