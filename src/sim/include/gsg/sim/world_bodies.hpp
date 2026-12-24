#pragma once

/// International bodies (design map, Diplomacy; D-053): the UN Security Council
/// and emergency loans from the IMF.
///
/// Council   five permanent members with a veto and ten elected for two years,
///           by regional group (data/world/rules/council.csv). A resolution is
///           on the floor for 30 days, then passes with nine votes and no
///           veto. Each member's vote is worked out from what it can see
///           (ballot_of): how strong the case is, how close it stands to the
///           target and to whoever proposed it, whether it belongs to the same
///           regional group or shares its regime, and how far the target
///           outweighs it, so the strong are hard to condemn. The same sum
///           gives the forecast on the screen, so lobbying a member shows its
///           effect at once.
/// Resolutions
///   Condemn    costs the target standing (reputation.hpp). Once a year.
///   Sanction   every AI country that is no friend of the target cuts trade
///              with it for a year. The player is asked to join, and pays in
///              standing for ignoring it.
///   Authorise  going to war with the target needs no other cause for a year.
/// Loan      a country in trouble can borrow from the IMF. The money comes at
///           once, as debt, with conditions on its budget for two years.
///           Breaking them costs standing and shuts the door for ten.
///
/// AI countries only bring resolutions against the player, when it has given
/// them a case. Without a player nothing passes, so that world is unchanged.
/// Seats still rotate every year, on seeded rolls.

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gsg {

class WorldState;

enum class UnGroup : std::uint8_t {
  Africa = 0,
  AsiaPacific,
  EasternEurope,
  LatinAmerica,
  Western,
  Count,
};

/// A UN member and its seat when the game starts.
struct UnMember {
  std::string country;
  UnGroup group{UnGroup::Africa};
  bool permanent{false};
  /// Last year of an elected term. 0 for none.
  int until{0};

  [[nodiscard]] friend bool operator==(const UnMember&, const UnMember&) = default;
};
/// The membership in force (rules.hpp loads it) and the compiled default.
[[nodiscard]] std::span<const UnMember> un_members() noexcept;
[[nodiscard]] std::vector<UnMember> default_un_members();
[[nodiscard]] std::string_view un_group_id(UnGroup group) noexcept;

struct CouncilSeat {
  std::string country;
  bool permanent{false};
  int from{0};
  int until{0};

  [[nodiscard]] friend bool operator==(const CouncilSeat&, const CouncilSeat&) = default;
};

enum class ResolutionKind : std::uint8_t { Condemn = 0, Sanction, Authorise, Count };
enum class Vote : std::uint8_t { Abstain = 0, Yes, No, Count };

struct Lobbied {
  std::string country;
  bool yes{true};  ///< talked into voting for, or against

  [[nodiscard]] friend bool operator==(const Lobbied&, const Lobbied&) = default;
};

/// On the floor until `day_vote`.
struct Resolution {
  ResolutionKind kind{ResolutionKind::Condemn};
  std::string proposer;
  std::string target;
  std::uint64_t day_vote{0};
  std::vector<Lobbied> lobbied;
  /// How the player votes, when it has a seat.
  Vote player{Vote::Abstain};

  [[nodiscard]] friend bool operator==(const Resolution&, const Resolution&) = default;
};

/// A resolution in force.
struct CouncilOrder {
  ResolutionKind kind{ResolutionKind::Sanction};
  std::string target;
  std::uint64_t day{0};
  std::uint64_t until{0};
  /// The countries whose sanctions this order brought, so they end with it.
  std::vector<std::string> by;
  /// The player was asked to join and ignored it.
  bool defied{false};

  [[nodiscard]] friend bool operator==(const CouncilOrder&, const CouncilOrder&) = default;
};

enum class CouncilOutcome : std::uint8_t {
  Passed = 0,
  Failed,
  Vetoed,
  Elected,   ///< `country` won a seat
  LostRace,  ///< the player ran and lost
  Count,
};

struct CouncilEvent {
  std::uint64_t day{0};
  CouncilOutcome outcome{CouncilOutcome::Passed};
  ResolutionKind kind{ResolutionKind::Condemn};
  std::string target;
  /// The proposer, the country that vetoed, or the one elected.
  std::string country;
  int yes{0};

  [[nodiscard]] friend bool operator==(const CouncilEvent&, const CouncilEvent&) = default;
};

struct EmergencyLoan {
  std::string country;
  std::uint64_t day{0};
  std::uint64_t until{0};
  /// The terms were broken; no new loan before `until`.
  bool broken{false};

  [[nodiscard]] friend bool operator==(const EmergencyLoan&, const EmergencyLoan&) = default;
};

struct WorldBodiesState {
  std::vector<CouncilSeat> seats;
  /// At most one.
  std::vector<Resolution> floor;
  std::vector<CouncilOrder> orders;
  std::vector<CouncilEvent> events;  ///< oldest first
  std::vector<EmergencyLoan> loans;
  /// Countries running for a seat in the next election.
  std::vector<std::string> campaigns;
  /// Last day a resolution against the player was brought.
  std::uint64_t last_case{0};

  [[nodiscard]] friend bool operator==(const WorldBodiesState&, const WorldBodiesState&) = default;
};

/// PLACEHOLDERS awaiting calibration.
struct WorldBodiesParams {
  static constexpr int k_first_year = 2026;
  static constexpr int k_votes_needed = 9;
  static constexpr std::uint64_t k_floor_days = 30;
  static constexpr std::uint64_t k_order_days = 365;
  /// Days the player has to join sanctions.
  static constexpr std::uint64_t k_join_days = 60;
  static constexpr std::uint64_t k_case_days = 180;  ///< between AI resolutions
  static constexpr std::uint64_t k_month_days = 30;
  /// How long a deed counts against a country here.
  static constexpr std::uint64_t k_case_memory_days = 730;
  static constexpr std::size_t k_event_keep = 24;

  // The case against a country, 0 to 1.
  static inline double k_case_war = 0.35;        ///< at war by its own choice
  static inline double k_case_unprovoked = 0.25; ///< and without cause
  static inline double k_case_nuclear_use = 0.9;
  static inline double k_case_nuclear_threat = 0.2;
  static inline double k_case_nuclear_program = 0.35;
  static inline double k_case_crisis = 0.1;      ///< threatening somebody now
  static inline double k_case_standing = 0.3;    ///< times standing lost

  // A member's score: the case, less what it takes, less its ties to the
  // target, plus its ties to the proposer.
  static inline double k_need_condemn = 0.20;
  static inline double k_need_sanction = 0.40;
  static inline double k_need_authorise = 0.60;
  static inline double k_vote_ally = 1.0;
  static inline double k_vote_relation = 0.8;
  static inline double k_vote_proposer = 0.5;
  static inline double k_vote_standing = 0.3;    ///< times the proposer's standing
  static inline double k_vote_regime = 0.15;     ///< like regimes shield each other
  static inline double k_vote_fear = 0.35;       ///< times how far the target outweighs it
  static inline double k_vote_group = 0.10;      ///< neighbours in the same regional group
  static inline double k_vote_lobby = 0.30;
  /// Votes for above this, against below its negative, and abstains between.
  static inline double k_vote_band = 0.05;

  static inline double k_propose_capital = 1.0;
  static inline double k_propose_relation = 0.10;  ///< relations with the target it costs
  static inline double k_lobby_capital = 0.5;
  static inline double k_lobby_gdp_share = 0.0001;
  static inline double k_campaign_capital = 1.0;

  /// AI countries with less relation than this to the target join sanctions.
  static inline double k_join_relation = 0.4;
  /// Case at which AI members condemn the player, and call for sanctions.
  static inline double k_ai_condemn = 0.30;
  static inline double k_ai_sanction = 0.55;

  // An election: standing, mass, a seeded roll, and a campaign.
  static inline double k_elect_standing = 1.0;
  static inline double k_elect_mass = 0.3;
  static inline double k_elect_luck = 0.5;
  static inline double k_elect_campaign = 0.4;

  // The IMF.
  /// Lends when the treasury holds less than this share of a year's GDP.
  static inline double k_loan_need = 0.02;
  static inline double k_loan_gdp_share = 0.03;
  static inline double k_loan_approval = 0.03;   ///< approval it costs
  static inline double k_loan_min_standing = -0.6;
  static inline double k_loan_spending_max = 0.45;
  static inline double k_loan_tax_min = 0.5;
  static constexpr std::uint64_t k_loan_days = 730;
  static constexpr std::uint64_t k_loan_grace_days = 60;
  static constexpr std::uint64_t k_loan_ban_days = 3650;
};

/// Fill the seats of the first year.
void seed_council(WorldState& world);
[[nodiscard]] int council_year(const WorldState& world) noexcept;
/// The seat of `country`, or null.
[[nodiscard]] const CouncilSeat* council_seat(const WorldState& world,
                                              std::string_view country) noexcept;

/// Why the world can hold something against a country, and how much.
enum class CaseReason : std::uint8_t {
  War = 0,
  Unprovoked,
  NuclearUse,
  NuclearThreat,
  NuclearProgram,
  Crisis,
  Standing,
  Count,
};
struct CasePart {
  CaseReason reason{CaseReason::War};
  double weight{0.0};
};
/// The heaviest first. Empty when there is nothing.
[[nodiscard]] std::vector<CasePart> council_case_parts(const WorldState& world,
                                                       std::string_view target);
[[nodiscard]] std::string_view case_reason_text(CaseReason reason) noexcept;
/// All of it together, 0 to 1.
[[nodiscard]] double council_case(const WorldState& world, std::string_view target);

struct Ballot {
  std::string_view country;
  bool permanent{false};
  Vote vote{Vote::Abstain};
  double score{0.0};
};
/// How `member` would vote on `resolution` today.
[[nodiscard]] Ballot ballot_of(const WorldState& world, const CouncilSeat& member,
                               const Resolution& resolution);
struct Tally {
  std::vector<Ballot> ballots;  ///< in seat order
  int yes{0};
  /// The first permanent member voting against. Empty for none.
  std::string_view veto;
  [[nodiscard]] bool passes() const noexcept {
    return veto.empty() && yes >= WorldBodiesParams::k_votes_needed;
  }
};
[[nodiscard]] Tally count_votes(const WorldState& world, const Resolution& resolution);
/// The vote on a resolution `proposer` might bring.
[[nodiscard]] Tally forecast(const WorldState& world, std::string_view proposer,
                             std::string_view target, ResolutionKind kind);

struct BodyResult {
  bool done{false};
  std::string message;
};

/// Why `proposer` cannot bring it today. Empty when it can.
[[nodiscard]] std::string proposal_blocked(const WorldState& world, std::string_view proposer,
                                           std::string_view target, ResolutionKind kind);
BodyResult propose_resolution(WorldState& world, std::string_view proposer,
                              std::string_view target, ResolutionKind kind);
/// How the player votes on the resolution on the floor.
BodyResult cast_vote(WorldState& world, Vote vote);

/// The member the player could most easily win over: undecided or narrowly on
/// the other side, not lobbied yet. Empty for none.
[[nodiscard]] std::string lobby_target(const WorldState& world, bool yes);
[[nodiscard]] double lobby_cost(const WorldState& world, std::string_view country);
BodyResult lobby(WorldState& world, bool yes);

/// The day the elected seats next change hands.
[[nodiscard]] std::uint64_t next_election(const WorldState& world) noexcept;
[[nodiscard]] std::string campaign_blocked(const WorldState& world, std::string_view country);
BodyResult start_campaign(WorldState& world, std::string_view country);

/// The order in force of this kind against `target`, or null.
[[nodiscard]] const CouncilOrder* council_order(const WorldState& world, ResolutionKind kind,
                                                std::string_view target) noexcept;

[[nodiscard]] const EmergencyLoan* loan_of(const WorldState& world,
                                           std::string_view country) noexcept;
/// What it would get, in its treasury units.
[[nodiscard]] double loan_size(const WorldState& world, std::string_view country);
[[nodiscard]] std::string loan_blocked(const WorldState& world, std::string_view country);
BodyResult take_loan(WorldState& world, std::string_view country);
/// Whether its budget keeps the terms today.
[[nodiscard]] bool keeps_loan_terms(const WorldState& world, std::string_view country) noexcept;

/// One day of votes, orders, elections and loans. Called from
/// WorldState::advance_day.
void apply_world_bodies_day(WorldState& world) noexcept;

/// "Condemn Iran", "Sanctions on you".
[[nodiscard]] std::string resolution_text(const WorldState& world, ResolutionKind kind,
                                          std::string_view target, std::string_view viewer);
/// One line of news. Empty when it is not worth telling `viewer`.
[[nodiscard]] std::string council_event_text(const WorldState& world, const CouncilEvent& event,
                                             std::string_view viewer);

} // namespace gsg
