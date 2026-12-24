#pragma once

/// World standing: what every government remembers about how a country behaves
/// (design map, Diplomacy: "reputation (nukes, broken promises)"; D-051).
///
/// One number per country in [-1, 1], 0 for a country nobody holds anything
/// against. A broken promise or a caught spy takes some off at once; it comes
/// back slowly, k_recover_per_year a year, so a bad year costs a decade.
/// AI countries read it in their monthly assessment (assessment.hpp,
/// AssessmentParams::k_reputation), so a country with a bad name finds fewer
/// partners, dearer deals and shorter alliances. Relations with the country
/// that was wronged move separately, where the deed is done.
///
/// Only deeds move it. A world where nobody breaks a promise stays at 0.

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace gsg {

class WorldState;

/// What a country did. Saved by number: add new ones before Count.
enum class Deed : std::uint8_t {
  BrokeAlliance = 0,  ///< walked out on an ally
  BrokeTradeDeal,     ///< tore up a trade agreement
  AttackedPartner,    ///< went to war with an ally or a trade partner
  AttackedUnprovoked, ///< went to war with nothing against the target
  SpiesCaught,        ///< a spy network was found
  SabotageCaught,     ///< caught doing damage, not only listening
  SecretWeapons,      ///< a secret nuclear program was found out
  BuiltWeapons,       ///< built nuclear weapons
  NuclearThreat,      ///< threatened to use them
  NuclearUse,         ///< used them first
  CutArsenal,         ///< a month of cutting its arsenal: earns standing
  Condemned,          ///< condemned by the UN Security Council
  Vetoed,             ///< vetoed what nine members wanted
  DefiedCouncil,      ///< ignored UN sanctions it was asked to join
  BrokeLoanTerms,     ///< took an IMF loan and broke its terms
  KeptLoanTerms,      ///< kept them to the end: earns standing
  BrokePeace,         ///< attacked a country it had just made peace with
  Count,
};

/// "Broke an alliance", for the screen.
[[nodiscard]] std::string_view deed_text(Deed deed) noexcept;

struct StandingRecord {
  std::string country;
  double standing{0.0};
  /// The latest deed, and what it was done to.
  Deed deed{Deed::BrokeAlliance};
  std::string toward;
  std::uint64_t day{0};

  [[nodiscard]] friend bool operator==(const StandingRecord&, const StandingRecord&) = default;
};

/// Only countries that did something are listed.
struct ReputationState {
  std::vector<StandingRecord> records;

  [[nodiscard]] friend bool operator==(const ReputationState&, const ReputationState&) = default;
};

/// PLACEHOLDERS awaiting calibration.
struct ReputationParams {
  static inline double k_recover_per_year = 0.06;
  static inline double k_broke_alliance = 0.20;
  static inline double k_broke_trade = 0.06;
  static inline double k_attacked_partner = 0.35;
  static inline double k_attacked_unprovoked = 0.25;
  static inline double k_spies_caught = 0.03;
  static inline double k_sabotage_caught = 0.12;
  static inline double k_secret_weapons = 0.15;
  static inline double k_built_weapons = 0.15;
  static inline double k_nuclear_threat = 0.08;
  static inline double k_nuclear_use = 2.0;
  static inline double k_cut_arsenal = -0.01;
  static inline double k_condemned = 0.12;
  static inline double k_vetoed = 0.04;
  static inline double k_defied_council = 0.08;
  static inline double k_broke_loan = 0.12;
  static inline double k_kept_loan = -0.08;
  static inline double k_broke_peace = 0.30;
};

/// Standing of a country, 0 when it has no record.
[[nodiscard]] double standing_of(const WorldState& world, std::string_view country) noexcept;
/// Its record, or null.
[[nodiscard]] const StandingRecord* standing_record(const WorldState& world,
                                                    std::string_view country) noexcept;

/// What a deed costs. Below zero for a deed that earns standing.
[[nodiscard]] double deed_cost(Deed deed) noexcept;

/// `country` did `deed` to `toward`.
void record_deed(WorldState& world, std::string_view country, Deed deed,
                 std::string_view toward);

/// How the world would judge `from` declaring war on `target` today: Count
/// when it has cause and breaks no peace (settlement.hpp) (a crisis or grievance between them, hostile relations,
/// an ally under attack), otherwise the deed it would be.
[[nodiscard]] Deed judge_war(const WorldState& world, std::string_view from,
                             std::string_view target);

/// One day of slow forgetting. Called from WorldState::advance_day.
void apply_reputation_day(WorldState& world) noexcept;

} // namespace gsg
