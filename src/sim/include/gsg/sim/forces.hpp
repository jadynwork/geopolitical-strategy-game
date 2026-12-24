#pragma once

// Companies, unit purchasing, regional resources and company engagements.
//
// The gameplay loop on the strategic map:
//   earn  - tax and trade (economy), plus resource sites the player builds on
//           regional deposits (oil, gas, minerals, farmland, timber);
//   spend - buy units (rifle, mechanized, tank, recon, artillery, anti-tank)
//           grouped into companies, placed in a region of the buyer's country;
//   move  - order a company to a region; it walks the region graph along the
//           shortest path at the speed of its slowest unit;
//   fight - when hostile forces share a region an engagement starts. It is
//           either auto-resolved (shared rules, see `auto_resolve_engagement`)
//           or, for the player, held until the tactical layer returns a result.
//           The winner can take the region; losses feed back into national
//           army strength, and captured resource sites pay their new owner.
//
// Money: every price is in millions of US dollars and is converted to the
// owner's treasury units with `money_per_musd` (treasury is a per-capita
// index in this simulation, so the same dollar price is a larger share of a
// small country's budget). This file does not change the macro economy.

#include "gsg/sim/civil_war.hpp"
#include "gsg/sim/fleet.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace gsg {

class WorldState;
struct CountryState;

// ---------------------------------------------------------------- region map

enum class Terrain : std::uint8_t { Plains = 0, Urban, Desert, Forest, Mountain, Count };

[[nodiscard]] std::string_view terrain_name(Terrain terrain) noexcept;
/// Parses "plains", "urban", "desert", "forest", "mountain". Unknown -> Plains.
[[nodiscard]] Terrain terrain_from_name(std::string_view name) noexcept;
/// Defender multiplier in an engagement (urban and mountains favour defence).
[[nodiscard]] double terrain_defense_factor(Terrain terrain) noexcept;

/// Saved by position: add new kinds at the end, before Count.
enum class ResourceKind : std::uint8_t { Oil = 0, Gas, Minerals, Farmland, Timber, Tourism, Count };
inline constexpr std::size_t k_resource_kind_count = static_cast<std::size_t>(ResourceKind::Count);

[[nodiscard]] std::string_view resource_name(ResourceKind kind) noexcept;

/// Static geography of one sim region (data/world/roster/region_geo.csv).
struct RegionGeo {
  std::string id;
  double lat{0.0};
  double lon{0.0};
  double area_km2{0.0};
  Terrain terrain{Terrain::Plains};
  /// Indices into RegionMap::regions.
  std::vector<std::uint32_t> neighbors;
  /// Deposit size in [0, 1] per ResourceKind.
  std::array<double, k_resource_kind_count> deposits{};
  /// Real towns, biggest first (region_towns.csv). May be empty.
  std::vector<RegionTown> towns;
};

/// Region graph and centroids. Not saved: loaded from data at startup.
class SeaMap;

struct RegionMap {
  std::vector<RegionGeo> regions;
  std::unordered_map<std::string, std::uint32_t> index_of;
  /// Sea lanes and straits (sea.hpp); null without lane data.
  std::shared_ptr<const SeaMap> sea;
  /// The water ships sail on and each region's port (sea_grid.hpp); null
  /// without that data.
  std::shared_ptr<const SeaGrid> grid;

  [[nodiscard]] const RegionGeo* find(std::string_view id) const noexcept;
  [[nodiscard]] std::uint32_t index(std::string_view id) const noexcept; // npos -> UINT32_MAX
};

inline constexpr std::uint32_t k_no_region = 0xFFFFFFFFu;

/// Parses region_geo.csv text. Lines starting with '#' are comments.
/// Throws std::runtime_error on a malformed row.
[[nodiscard]] std::shared_ptr<RegionMap> parse_region_map(std::string_view csv_text);
/// Also reads region_towns.csv, sea_lanes.csv and sea_grid.txt next to it, when they are there.
[[nodiscard]] std::shared_ptr<RegionMap> load_region_map(const std::string& path);
/// Adds the towns of a region_towns.csv text to `map`. Throws like
/// parse_region_map; towns of unknown regions are skipped.
void add_region_towns(RegionMap& map, std::string_view csv_text);

/// Great-circle distance in km between two regions' centroids.
/// Output scale of a region's resource sites by its area (0.25 to 4).
[[nodiscard]] double region_output_scale(const RegionGeo& geo) noexcept;
/// The same for a country's economy (D-071): one too small for the smallest
/// ordinary site (0.25) builds smaller ones, for less money and less income.
/// `gdp_musd` is the GDP of the country that holds the region, $M.
[[nodiscard]] double site_scale(const RegionGeo& geo, double gdp_musd) noexcept;
[[nodiscard]] double region_distance_km(const RegionGeo& a, const RegionGeo& b) noexcept;
/// Great-circle distance between two points in degrees, km.
[[nodiscard]] double distance_km(double lat1, double lon1, double lat2, double lon2) noexcept;

// ---------------------------------------------------------------- units

/// Saved by position: add new kinds at the end, before Count.
enum class UnitKind : std::uint8_t {
  Rifle = 0,   // rifle platoon
  Mechanized,  // mechanized infantry platoon with IFVs
  Tank,        // tank platoon
  Recon,       // recon section
  Artillery,   // artillery battery
  AntiTank,    // anti-tank team
  Count
};
inline constexpr std::size_t k_unit_kind_count = static_cast<std::size_t>(UnitKind::Count);

struct UnitSpec {
  std::string_view name;       // "Rifle platoon"
  std::string_view short_name; // "Rifle"
  int troops;
  int vehicles;
  double cost_musd;            // purchase price, $M
  double upkeep_musd_year;     // running cost, $M per year
  double attack;               // per unit at full strength
  double defense;
  double speed_km_day;         // road march speed
  int build_days;              // days before a new unit is ready
};

[[nodiscard]] const UnitSpec& unit_spec(UnitKind kind) noexcept;

using UnitCounts = std::array<std::uint16_t, k_unit_kind_count>;

/// Equipment id per unit type (equipment.hpp); empty = the standard set.
using GearChoice = std::array<std::string, k_unit_kind_count>;

/// Largest number of units in one company.
inline constexpr int k_max_units_per_company = 8;

/// What a company is drawn as, from its strongest unit type.
enum class CompanyRole : std::uint8_t { Infantry = 0, Mechanized, Armored, Recon, Artillery, AntiTank };
[[nodiscard]] std::string_view company_role_name(CompanyRole role) noexcept;
[[nodiscard]] CompanyRole company_role(const UnitCounts& units) noexcept;

enum class CompanyOrder : std::uint8_t { Hold = 0, Move, Defend, Retreat };

/// One named soldier (or crewed vehicle) of a company's lead squad, the part
/// of the company the player commands in a battle. Carried between battles so
/// wounds and experience persist (fix log item 7). Role values match
/// gsg::tactical::UnitRole.
struct SquadMember {
  std::string name;
  std::uint8_t role{0};
  double health01{1.0};     // 1 = fit
  double experience01{0.0}; // [0, 1]

  [[nodiscard]] friend bool operator==(const SquadMember&, const SquadMember&) = default;
};
[[nodiscard]] std::string_view company_order_name(CompanyOrder order) noexcept;

struct Company {
  std::uint32_t id{0};
  std::string owner;     // country id
  std::string name;      // "3rd Infantry Company"
  std::string region;    // current region id
  UnitCounts units{};    // units bought (full establishment)
  int troops{0};         // men in the line now
  int vehicles{0};       // vehicles in the line now
  /// Men out of the line with wounds. They return over the following weeks
  /// (ForcesParams::k_wound_return_per_day); some never do.
  int wounded{0};
  double experience{0.0}; // [0, 1]
  double morale{0.7};     // [0, 1]
  CompanyOrder order{CompanyOrder::Hold};
  /// Remaining regions to walk through, next first. Empty when holding.
  std::vector<std::string> path;
  /// Km already marched toward path.front().
  double progress_km{0.0};
  /// Days until newly bought units are ready (cannot move while > 0).
  std::uint32_t training_days{0};
  /// Engagement this company is held in (0 = none).
  std::uint32_t engagement{0};
  /// Named lead squad as it came out of its last battle. Empty until the
  /// company has fought one; the battle then names it from its seed.
  std::vector<SquadMember> lead_squad;
  /// What each unit type fights with (D-055, equipment.hpp).
  GearChoice gear{};
  /// Gets a bigger share of the country's training and best recruits, out of
  /// the other companies' (company_quality.hpp).
  bool favored{false};
  /// Its record: battles fought and won, and the last regions it won in,
  /// newest last.
  int battles{0};
  int wins{0};
  std::vector<std::string> honours;
  /// Spot inside its region (a sector of the region view), in degrees.
  /// Valid only while `site_region` equals `region`: leaving the region
  /// drops it, and the map then places the company itself.
  std::string site_region;
  double site_lat{0.0};
  double site_lon{0.0};
  /// A march to another spot in the same region (sector move).
  bool site_moving{false};
  double site_to_lat{0.0};
  double site_to_lon{0.0};
  double site_progress_km{0.0};
  /// Going by sea (D-072, naval.hpp): the fleet it is booked on, 0 for none,
  /// and the region it is bound for. Aboard, it is in no region.
  std::uint32_t fleet{0};
  std::string sea_target;

  [[nodiscard]] bool aboard() const noexcept { return fleet != 0 && region.empty(); }
  [[nodiscard]] bool has_site() const noexcept { return !site_region.empty() && site_region == region; }
  /// Where the company stands inside its region now (moves interpolated).
  /// False when it has no spot of its own.
  [[nodiscard]] bool site_now(double& lat, double& lon) const noexcept;
  /// Km of the current sector move (0 when not moving).
  [[nodiscard]] double site_leg_km() const noexcept;

  [[nodiscard]] int full_troops() const noexcept;
  [[nodiscard]] int full_vehicles() const noexcept;
  [[nodiscard]] int unit_count() const noexcept;
  [[nodiscard]] double strength01() const noexcept; // troops / full_troops

  [[nodiscard]] friend bool operator==(const Company&, const Company&) = default;
};

/// Regions a company's record keeps.
inline constexpr std::size_t k_honours_keep = 3;

/// Spare equipment in a country's depots (D-055).
struct ArsenalEntry {
  int sets{0};
  /// Of all the sets the country owns, those that came from abroad.
  int bought{0};

  [[nodiscard]] friend bool operator==(const ArsenalEntry&, const ArsenalEntry&) = default;
};
/// Country id, then equipment id.
using Arsenals = std::map<std::string, std::map<std::string, ArsenalEntry, std::less<>>, std::less<>>;
using Licences = std::map<std::string, std::set<std::string, std::less<>>, std::less<>>;

/// A vehicle a country designed (D-062). What it is stands in its id: see
/// vehicle_design.hpp.
struct VehicleDesign {
  std::string id;
  std::string owner;
  double progress01{0.0}; // 1 = ready to build
  bool retired{false};    // no longer built; its sets stay in service

  [[nodiscard]] friend bool operator==(const VehicleDesign&, const VehicleDesign&) = default;
};

/// A company that was wiped out: its name and record outlive it.
struct FallenCompany {
  std::uint64_t day{0};
  std::string owner;
  std::string name;
  std::string region;
  double experience{0.0};
  int battles{0};
  int wins{0};

  [[nodiscard]] friend bool operator==(const FallenCompany&, const FallenCompany&) = default;
};

/// A quarter or more of the company's men are wounded. Wounded heal only away
/// from the front (P2d), so it should rotate out.
[[nodiscard]] constexpr bool needs_rotation(int troops, int wounded) noexcept {
  return wounded > 0 && 4 * wounded >= troops + wounded;
}
[[nodiscard]] inline bool needs_rotation(const Company& c) noexcept {
  return needs_rotation(c.troops, c.wounded);
}

// ---------------------------------------------------------------- engagements

/// One side of an engagement as the resolver sees it.
struct ForceSide {
  std::uint32_t company{0}; // 0 = regional garrison (no company)
  std::string country;
  std::string name;
  int troops{0};
  int vehicles{0};
  double attack{0.0};       // summed unit attack scaled by strength
  double defense{0.0};      // summed unit defense scaled by strength
  double quality01{0.5};    // readiness x experience
  double morale01{0.7};
  double experience01{0.0}; // the company's experience (0 for a garrison)
  /// Its gear against standard gear (company_gear_quality). `attack` and
  /// `defense` already count it; the battle layer scales quality by it.
  double gear_quality{1.0};
  UnitCounts units{};
  /// The company's lead squad from its last battle (empty = not named yet).
  std::vector<SquadMember> lead_squad;
};

struct EngagementInput {
  std::uint32_t id{0};
  std::string region;
  std::string region_name;
  /// Town or district fought over in a civil war (empty = the open region).
  std::string place;
  Terrain terrain{Terrain::Plains};
  std::uint64_t seed{0};
  ForceSide attacker;
  ForceSide defender;
  bool player_is_attacker{false};
  bool player_involved{false};
};

enum class EngagementWinner : std::uint8_t { Attacker = 0, Defender, Inconclusive };

struct EngagementOutcome {
  EngagementWinner winner{EngagementWinner::Inconclusive};
  int attacker_killed{0};
  int attacker_wounded{0};
  int defender_killed{0};
  int defender_wounded{0};
  int attacker_vehicles_lost{0};
  int defender_vehicles_lost{0};
  double territory_secured01{0.0};
  bool played_manually{false};
  /// Experience each side's company gains. Negative = use the default
  /// (ForcesParams::k_default_experience_gain).
  double attacker_experience_gain{-1.0};
  double defender_experience_gain{-1.0};
  /// Share of the battlefield's buildings and cover destroyed, [0, 1].
  /// Damages the region's infrastructure and, past a threshold, its
  /// resource sites.
  double damage01{0.0};
  /// Lead squads after the battle, when the resolver tracked them (the
  /// tactical layer tracks one side's). Members killed are left out.
  bool attacker_squad_known{false};
  bool defender_squad_known{false};
  std::vector<SquadMember> attacker_squad;
  std::vector<SquadMember> defender_squad;
};

/// Built-in auto-resolve: force ratio with terrain, quality, morale and a
/// seeded +-15% swing. Deterministic from input.seed.
[[nodiscard]] EngagementOutcome auto_resolve_engagement(const EngagementInput& input) noexcept;

/// Pluggable resolver (the tactical layer's headless auto-resolve).
using EngagementResolver = std::function<EngagementOutcome(const EngagementInput&)>;

struct Engagement {
  std::uint32_t id{0};
  std::string region;
  std::uint32_t attacker{0};       // company id
  std::uint32_t defender{0};       // company id, 0 = garrison
  std::string attacker_country;
  std::string defender_country;
  int garrison_troops{0};          // when defender == 0
  std::uint64_t seed{0};
  std::uint64_t day_started{0};
  /// The player is in it and must choose fight or auto-resolve.
  bool awaiting_player{false};
  /// The defender is the region's own rebels (fix log item 2): the attacker
  /// is the region's owner, defender_country is empty, and garrison_troops
  /// are the rebel fighters. Winning lowers the region's unrest instead of
  /// capturing it. In a civil war the rebels may be the attacker instead:
  /// attacker is then 0, attacker_country empty, and the owner's company
  /// defends.
  bool rebels{false};
  /// Town or district fought over (civil war only; saved when set).
  std::string place;

  [[nodiscard]] friend bool operator==(const Engagement&, const Engagement&) = default;
};

/// A finished engagement, for the news feed and the map (not saved).
struct EngagementReport {
  std::uint32_t id{0};
  std::string region;
  std::string attacker_name;
  std::string defender_name;
  std::string attacker_country;
  std::string defender_country;
  EngagementOutcome outcome;
  bool region_captured{false};
  std::uint64_t day{0};
  /// A fight against the region's own rebels, and the place it was over.
  bool rebels{false};
  std::string place;
  /// The company reached its next tier in this battle (D-055).
  bool attacker_promoted{false};
  bool defender_promoted{false};
  /// Materials stock each side spent replacing lost vehicles (item 18).
  double attacker_materials_used{0.0};
  double defender_materials_used{0.0};
  /// Materials each side fired as ammunition (fix log item 19).
  double attacker_ammo_used{0.0};
  double defender_ammo_used{0.0};
};

// ---------------------------------------------------------------- AI wars

/// Why an AI country went to war (fix log item 8). The design doc asks the AI
/// to follow the player's rules and say why it fights.
enum class WarReason : std::uint8_t {
  ReclaimBreakaway = 0, ///< the target seceded from the aggressor
  DefendAlly,           ///< the target is at war with the aggressor's ally
  BorderHostility,      ///< hostile neighbour, and the aggressor is much stronger
  Opportunism,          ///< a militarist government preys on a neighbour in turmoil
};
[[nodiscard]] std::string_view war_reason_text(WarReason reason) noexcept;

/// A war an AI country declared (saved: it also spaces out declarations).
struct WarDeclaration {
  std::uint64_t day{0};
  std::string aggressor;
  std::string target;
  WarReason reason{WarReason::BorderHostility};

  [[nodiscard]] friend bool operator==(const WarDeclaration&, const WarDeclaration&) = default;
};

/// "Ruritania declares war on Borduria to reclaim the breakaway region".
[[nodiscard]] std::string war_declaration_text(const WorldState& world, const WarDeclaration& d);

/// A grievance one AI country builds up against another while a war reason
/// holds (docs/INERTIA_ARCHITECTURE.md 2.8; saved from v51; used from P2f).
struct Grievance {
  std::string aggressor;
  std::string target;
  WarReason reason{WarReason::BorderHostility};
  double value{0.0};

  [[nodiscard]] friend bool operator==(const Grievance&, const Grievance&) = default;
};

/// A grievance that surfaced as a diplomatic crisis before any war (saved
/// from v51). The target can deter or negotiate it down until `day_ends`.
struct Crisis {
  std::uint32_t id{0};
  std::string aggressor;
  std::string target;
  WarReason reason{WarReason::BorderHostility};
  std::uint64_t day_started{0};
  std::uint64_t day_ends{0};
  double grievance{0.0};
  /// What has been done about it (crisis.hpp; optional save keys). The relief
  /// says what settled it in the end.
  double talks_relief{0.0};
  double deal_relief{0.0};
  /// Day of the last round of talks, 0 before the first.
  std::uint64_t talks_day{0};
  /// The target has mobilised against the threat.
  bool stood_firm{false};
  /// A third country that will fight beside the target. Empty for none.
  std::string guarantor{};

  [[nodiscard]] friend bool operator==(const Crisis&, const Crisis&) = default;
};

/// How a crisis ended.
enum class CrisisEnd : std::uint8_t {
  War = 0,
  Passed,      ///< the deadline came and they did not dare
  CauseGone,   ///< what they held against the target is over
  Deterred,    ///< an attack became too costly
  Talks,       ///< talked down
  Deal,        ///< paid off
  BluffCalled, ///< faced down on the spot
  TargetStruck, ///< the threatened country went to war first
};

/// A crisis that is over: news, and the peace it bought (optional save keys).
struct CrisisOutcome {
  std::uint64_t day{0};
  std::string aggressor;
  std::string target;
  WarReason reason{WarReason::BorderHostility};
  CrisisEnd how{CrisisEnd::Passed};
  /// The aggressor builds no new grievance against the target before this day.
  std::uint64_t respite_until{0};
  /// The country that backed the target, if any.
  std::string guarantor{};

  [[nodiscard]] friend bool operator==(const CrisisOutcome&, const CrisisOutcome&) = default;
};

/// "Ruritania threatens Borduria over a hostile border" (P2f).
[[nodiscard]] std::string crisis_text(const WorldState& world, const Crisis& c);

/// What a declared war is for: the regions the aggressor means to take or
/// restore (saved from v51). Peace settles on these regions.
struct WarGoal {
  std::string aggressor;
  std::string target;
  WarReason reason{WarReason::BorderHostility};
  std::uint64_t day{0};
  std::vector<std::string> regions;

  [[nodiscard]] friend bool operator==(const WarGoal&, const WarGoal&) = default;
};

/// A region taken in a war that is not settled yet (D-046). The holder owns it
/// for every daily rule; peace decides whether it keeps it (settlement.hpp).
struct Occupation {
  std::string region;
  std::string owner;   ///< whose it was before the war
  std::string holder;  ///< who holds it now
  std::uint64_t day{0};

  [[nodiscard]] friend bool operator==(const Occupation&, const Occupation&) = default;
};

/// A peace that was signed, for the news and the truce it starts
/// (settlement.hpp, truce_between). Saved.
struct PeaceSigned {
  std::uint64_t day{0};
  std::string a;
  std::string b;
  int a_gained{0};  ///< regions each side keeps from the other
  int b_gained{0};
};

// ---------------------------------------------------------------- resources

/// Resource sites built in one region, levels 0..k_max_site_level per kind.
using SiteLevels = std::array<std::uint8_t, k_resource_kind_count>;
inline constexpr int k_max_site_level = 3;

/// Price of the next site level, $M. Rises with each level.
[[nodiscard]] double site_cost_musd(ResourceKind kind, int current_level) noexcept;
/// Yearly revenue of a site, $M, for a deposit size and level.
[[nodiscard]] double site_revenue_musd_year(ResourceKind kind, double deposit, int level,
                                            double infrastructure) noexcept;

// ---------------------------------------------------------------- state

struct ForcesParams {
  /// People per treasury unit scale: treasury units per $M =
  /// 1e6 * 1000 / (k_usd_per_capita_neutral * population).
  static inline double k_usd_per_capita_neutral = 14356.303230;
  /// Smallest site a country can build, as a share of an ordinary one, per $M
  /// of its GDP (D-071). At this rate a farm costs 2% of GDP, and countries
  /// over $1.9B build ordinary sites.
  static inline double k_small_site_per_musd = 0.000133;
  /// The army a country starts with costs at most this share of its GDP a
  /// year, unless one platoon with cheap weapons already costs more (D-071).
  static inline double k_start_upkeep_share = 0.01;
  /// Days between AI procurement / resource / war decisions.
  static constexpr std::uint32_t k_ai_period_days = 30;
  /// Below this share of full troops a company disbands.
  static inline double k_disband_strength = 0.15;
  /// Unrest added to a region captured in war.
  static inline double k_capture_unrest = 0.25;
  /// Unrest removed from a rebelling region when its owner beats the rebels,
  /// times the share of territory secured. PLACEHOLDER.
  static inline double k_secure_unrest_relief = 0.20;
  /// Unrest added when the rebels beat the owner's company. PLACEHOLDER.
  static inline double k_rebel_win_unrest = 0.02;
  /// Experience a company gains from a battle when the resolver gives none.
  static inline double k_default_experience_gain = 0.05;
  /// Share of a company's wounded who return to the line each day, and
  /// share who are invalided out for good (about 4 in 5 come back).
  static inline double k_wound_return_per_day = 0.04;
  static inline double k_wound_invalided_per_day = 0.01;
  /// Daily healing of a lead-squad member's wounds out of combat.
  static inline double k_squad_heal_per_day = 0.03;
  /// Region infrastructure lost for a battle that levels its whole
  /// battlefield (scaled by damage01). PLACEHOLDER.
  static inline double k_battle_infrastructure_damage = 0.05;
  /// A battle destroying at least this share of the battlefield knocks the
  /// region's best resource site down one level. PLACEHOLDER.
  static inline double k_battle_site_damage_threshold = 0.25;
  /// Materials stock each vehicle lost in battle costs its owner (fix
  /// log item 18), taken from the owner's regions in proportion to their
  /// stocks. A region's default stock is 100. PLACEHOLDER.
  static inline double k_materials_per_vehicle = 2.0;
  /// Army strength removed per soldier killed (strategic feedback).
  static inline double k_strength_per_soldier = 0.001;
  /// Daily morale recovery toward k_rest_morale out of combat.
  static inline double k_morale_recovery = 0.01;
  static inline double k_rest_morale = 0.7;
  /// Morale lost a day by an army that gets no pay at all, less in proportion
  /// when part of it is paid. With the recovery above, morale settles as many
  /// points under its rest as the pay is short.
  static inline double k_unpaid_morale = 0.01;
  /// Soldiers per regional garrison at readiness 1.
  static inline double k_garrison_troops = 120.0;
  /// Companies an AI country keeps at peace, and the most it raises at war:
  /// k_ai_war_companies_base plus one per k_ai_strength_per_company of army
  /// strength, up to k_ai_max_companies (fix log item 8; was a flat 6).
  static constexpr int k_ai_peace_companies = 3;
  static constexpr int k_ai_war_companies_base = 4;
  static inline double k_ai_strength_per_company = 5.0;
  static constexpr int k_ai_max_companies = 12;
  /// AI war declarations (fix log item 8). PLACEHOLDERS. No AI declares in
  /// the first k_ai_war_grace_days of a game, nor within
  /// k_ai_war_cooldown_days of its last declaration. A reason that holds
  /// turns into war on a seeded roll of the given chance per AI decision
  /// (every k_ai_period_days).
  static constexpr std::uint64_t k_ai_war_grace_days = 180;
  static constexpr std::uint64_t k_ai_war_cooldown_days = 730;
  static inline double k_ai_war_chance_ally = 0.30;
  static inline double k_ai_war_chance_reclaim = 0.10;
  static inline double k_ai_war_chance_border = 0.05;
  static inline double k_ai_war_chance_opportunism = 0.05;
  /// A neighbour counts as in turmoil below this approval, or with a region
  /// in rebellion.
  static inline double k_ai_war_turmoil_approval = 0.45;
  /// Army strength the aggressor needs over a hostile neighbour.
  static inline double k_ai_war_strength_ratio = 2.0;
  /// P2f crises before war (INERTIA_ARCHITECTURE.md 2.8). A reason that
  /// holds adds k_grievance_step to its grievance each AI period and one that
  /// doesn't takes k_grievance_relief off; at k_crisis_threshold a crisis
  /// opens for k_crisis_days, and if the grievance still stands when it ends,
  /// war follows on a seeded roll of k_crisis_war_chance (reclaiming a
  /// breakaway: k_crisis_war_chance_reclaim), scaled by how strong the
  /// grievance is (crisis.hpp). The monthly k_ai_war_chance_*
  /// rolls now apply only to defending an ally.
  static inline double k_grievance_step = 0.25;
  static inline double k_grievance_relief = 0.5;
  static inline double k_grievance_max = 2.0;
  static inline double k_crisis_threshold = 1.0;
  static constexpr std::uint64_t k_crisis_days = 60;
  static inline double k_crisis_war_chance = 0.35;
  static inline double k_crisis_war_chance_reclaim = 0.6;
  static constexpr std::size_t k_grievance_keep = 64;
  /// Ready companies an AI needs before it declares.
  static constexpr int k_ai_war_min_companies = 2;
  /// Two AI countries at war make peace at the latest after this many days
  /// (a safety stop: war exhaustion normally ends a war first).
  static constexpr std::uint64_t k_ai_war_exhaustion_days = 1095;

  // --- War exhaustion, goals and logistics (docs/INERTIA_ARCHITECTURE.md
  // 2.8 and 2.9, phase P2d). PLACEHOLDERS.
  /// Exhaustion per army-strength point lost, as a share of the army:
  /// k_exhaustion_casualties · (killed + half the wounded) · strength per
  /// soldier / army strength.
  static inline double k_exhaustion_casualties = 3.0;
  /// Exhaustion for the owner of a region a battle wrecks, times damage01.
  static inline double k_exhaustion_damage = 0.05;
  /// Exhaustion per unit of Materials drawn for lost vehicles, against the
  /// country's Materials stock (strain).
  static inline double k_exhaustion_materials = 0.5;
  /// Exhaustion each day at war, times (1 − 0.5 · trust): war weariness.
  static inline double k_exhaustion_per_war_day = 0.0006;
  /// A decisive battle (in a war-goal region or one with a level 2+ site)
  /// adds this times territory secured to the loser's exhaustion.
  static inline double k_exhaustion_decisive = 0.05;
  /// A region with this share of its country's output is worth fighting for:
  /// losing a battle there is decisive (D-048). Not in countries with fewer
  /// regions than k_decisive_min_regions, where every region would count.
  static inline double k_decisive_output_share = 0.15;
  static constexpr int k_decisive_min_regions = 4;
  /// Either side at this exhaustion makes peace (AI wars).
  static inline double k_peace_exhaustion = 0.30;
  /// A country the player attacked fights on at least this long before it
  /// takes a peace offer, and refuses while its army is this many times the
  /// player's (it expects to win).
  static constexpr std::uint64_t k_peace_min_war_days = 90;
  static inline double k_peace_winning_ratio = 2.0;
  /// Regions in a war goal, at most.
  static constexpr std::size_t k_war_goal_regions = 3;
  /// Wounded return only in the rear (no neighbouring region at war); the
  /// rate scales with national healthcare: rate · (0.5 + healthcare).
  /// Universal Healthcare multiplies it again.
  static inline double k_universal_healthcare_heal = 1.25;
  /// Region war damage per unit of a battle's damage01, its output cost
  /// (a fully wrecked region loses this share of its GDP), and the rebuild:
  /// up to k_repair_per_day · (0.5 + materials slider) a day, at
  /// k_repair_materials of the region's Materials per unit rebuilt.
  static inline double k_war_damage_per_battle = 1.0;
  static inline double k_war_damage_output = 0.5;
  static inline double k_repair_per_day = 0.002;
  static inline double k_repair_materials = 50.0;
  /// Unrest a rebel fight's destruction adds to the region, times damage01,
  /// against the relief of securing it (careful counter-insurgency wins).
  static inline double k_collateral_unrest = 0.3;
  /// Armour and mechanized march speed: (0.5 + 0.5 · energy coverage).
  static inline double k_armour_energy_floor = 0.5;
  /// AI company ceiling at war grows with mass: k_ai_max_companies is the
  /// cap for the smallest country, plus up to this many for the largest.
  static constexpr int k_ai_mass_companies = 12;
  /// Declarations kept (newest last).
  static constexpr std::size_t k_war_declaration_keep = 32;

  // --- HQ and supply (fix log item 17; INERTIA_ARCHITECTURE.md 2.9).
  // PLACEHOLDERS. A country's supply network is every region it or an ally
  // holds (not in rebellion) that connects to its capital, the national HQ,
  // or to one of its supply depots. Companies on the network are fully
  // supplied. Beyond it, supply reaches k_supply_reach_km from the network's
  // edge (k_depot_reach_km from a depot), times (0.5 + infrastructure) of
  // the region it leaves from, and fades to nothing over the last
  // k_supply_fade_km.
  static inline double k_supply_reach_km = 300.0;
  static inline double k_depot_reach_km = 800.0;
  static inline double k_supply_fade_km = 200.0;
  /// Depot price and running cost, $M, and how many one country may hold.
  static inline double k_depot_cost_musd = 150.0;
  static inline double k_depot_upkeep_musd_year = 15.0;
  static constexpr int k_max_depots = 8;
  /// AI countries at war build depots for companies under k_ai_depot_supply,
  /// up to k_ai_max_depots.
  static constexpr int k_ai_max_depots = 3;
  static inline double k_ai_depot_supply = 0.75;
  /// Wounded return and vehicles refit only in the rear and at this supply
  /// or better. Refit rebuilds up to k_refit_vehicles_per_day vehicles a day
  /// per company, each drawing k_materials_per_vehicle of the owner's
  /// Materials (counted as war strain while the owner is at war).
  static inline double k_refit_supply = 0.75;
  static constexpr int k_refit_vehicles_per_day = 1;
  /// Morale rests at k_rest_morale · (1 − k_supply_morale · (1 − supply)).
  static inline double k_supply_morale = 0.6;
  /// Below k_attrition_supply, this share of the men in the line falls out
  /// sick or hurt each day (they join the wounded), times (1 − supply).
  static inline double k_attrition_supply = 0.5;
  static inline double k_supply_attrition_per_day = 0.004;
  /// Attrition is taken every this many days (staggered by company id).
  static constexpr std::uint64_t k_attrition_period_days = 10;

  // --- Army upkeep in goods (fix log item 19). PLACEHOLDERS. Companies draw
  // on their owner's national stocks, from its regions in proportion to what
  // each holds. A region's default stock is 100; a civilian uses 0.0001 a day.
  /// Food per soldier in the line per day.
  static inline double k_food_per_soldier_day = 0.0003;
  /// Energy (fuel) per vehicle per day on the march and in combat.
  static inline double k_fuel_per_vehicle_march = 0.05;
  static inline double k_fuel_per_vehicle_combat = 0.1;
  /// Materials (ammunition) per soldier and per artillery battery in a
  /// battle, on top of D-022's vehicle losses.
  static inline double k_ammo_per_soldier_battle = 0.004;
  static inline double k_ammo_per_battery_battle = 0.5;
  /// A national stock under this share of its reference (a day of the
  /// country's own use, army_reference_stock in goods.hpp) leaves
  /// armies short: hungry troops count as under-supplied for morale and
  /// attrition, and short ammunition weakens a company in battle down to
  /// k_ammo_floor of its strength with none at all.
  static inline double k_army_short_coverage = 0.25;
  static inline double k_ammo_floor = 0.5;
};

/// Per-country running totals for the HUD (not saved; rebuilt each day).
struct CountryForcesSummary {
  int companies{0};
  int ships{0};
  int troops{0};
  int vehicles{0};
  double upkeep_musd_year{0.0};
  double resource_revenue_musd_year{0.0};
  double last_resource_income{0.0}; // treasury units, latest day
  double last_upkeep{0.0};          // treasury units, latest day
  double unpaid01{0.0};             // share of that day's bill nobody lent for
};

class ForcesState {
public:
  [[nodiscard]] const std::vector<Company>& companies() const noexcept { return companies_; }
  [[nodiscard]] std::vector<Company>& companies() noexcept { return companies_; }
  [[nodiscard]] const std::vector<Engagement>& engagements() const noexcept { return engagements_; }
  [[nodiscard]] std::vector<Engagement>& engagements() noexcept { return engagements_; }
  [[nodiscard]] const std::unordered_map<std::string, SiteLevels>& sites() const noexcept {
    return sites_;
  }
  [[nodiscard]] std::unordered_map<std::string, SiteLevels>& sites() noexcept { return sites_; }
  /// Engagements finished recently, newest last (kept to k_report_keep; not saved).
  [[nodiscard]] const std::vector<EngagementReport>& recent_reports() const noexcept {
    return reports_;
  }
  [[nodiscard]] std::vector<EngagementReport>& recent_reports() noexcept { return reports_; }
  static constexpr std::size_t k_report_keep = 32;

  [[nodiscard]] const Company* find_company(std::uint32_t id) const noexcept;
  [[nodiscard]] Company* find_company(std::uint32_t id) noexcept;
  [[nodiscard]] const Engagement* find_engagement(std::uint32_t id) const noexcept;

  [[nodiscard]] std::uint32_t next_company_id() const noexcept { return next_company_id_; }
  [[nodiscard]] std::uint32_t next_engagement_id() const noexcept { return next_engagement_id_; }
  [[nodiscard]] std::uint64_t day() const noexcept { return day_; }
  void set_counters(std::uint32_t next_company, std::uint32_t next_engagement,
                    std::uint64_t day) noexcept {
    next_company_id_ = next_company;
    next_engagement_id_ = next_engagement;
    day_ = day;
  }
  /// Ordinal counters for company names, per country and role (saved).
  [[nodiscard]] const std::unordered_map<std::string, std::uint32_t>& name_counters() const noexcept {
    return name_counters_;
  }
  [[nodiscard]] std::unordered_map<std::string, std::uint32_t>& name_counters() noexcept {
    return name_counters_;
  }

  [[nodiscard]] const std::shared_ptr<const RegionMap>& map() const noexcept { return map_; }
  void set_map(std::shared_ptr<const RegionMap> map) noexcept { map_ = std::move(map); }

  void set_resolver(EngagementResolver resolver) { resolver_ = std::move(resolver); }
  [[nodiscard]] bool has_resolver() const noexcept { return static_cast<bool>(resolver_); }
  [[nodiscard]] EngagementResolver resolver() const { return resolver_; }
  /// Copies the not-saved runtime parts (map, resolver, auto-resolve flag) from `other`.
  void adopt_runtime(const ForcesState& other) {
    map_ = other.map_;
    resolver_ = other.resolver_;
    auto_resolve_player_ = other.auto_resolve_player_;
  }
  /// true (default): the player's engagements are auto-resolved at once (headless).
  /// The game sets false and resolves them through the engagement panel.
  void set_auto_resolve_player(bool on) noexcept { auto_resolve_player_ = on; }
  [[nodiscard]] bool auto_resolve_player() const noexcept { return auto_resolve_player_; }

  [[nodiscard]] const std::unordered_map<std::string, CountryForcesSummary>& summaries() const noexcept {
    return summaries_;
  }
  [[nodiscard]] std::unordered_map<std::string, CountryForcesSummary>& summaries() noexcept {
    return summaries_;
  }
  [[nodiscard]] CountryForcesSummary summary_of(std::string_view country) const;

  /// Wars AI countries declared, newest last (saved).
  [[nodiscard]] const std::vector<WarDeclaration>& war_declarations() const noexcept {
    return declarations_;
  }
  [[nodiscard]] std::vector<WarDeclaration>& war_declarations() noexcept { return declarations_; }

  /// Grievances, open crises and war goals (saved from v51; RFC 2.8).
  [[nodiscard]] const std::vector<Grievance>& grievances() const noexcept { return grievances_; }
  [[nodiscard]] std::vector<Grievance>& grievances() noexcept { return grievances_; }
  [[nodiscard]] const std::vector<Crisis>& crises() const noexcept { return crises_; }
  [[nodiscard]] std::vector<Crisis>& crises() noexcept { return crises_; }
  /// Crises that are over, newest last.
  [[nodiscard]] const std::vector<CrisisOutcome>& crisis_outcomes() const noexcept {
    return crisis_outcomes_;
  }
  [[nodiscard]] std::vector<CrisisOutcome>& crisis_outcomes() noexcept { return crisis_outcomes_; }
  [[nodiscard]] const std::vector<WarGoal>& war_goals() const noexcept { return war_goals_; }
  [[nodiscard]] std::vector<WarGoal>& war_goals() noexcept { return war_goals_; }

  /// Regions holding a supply depot, sorted (fix log item 17; saved as
  /// optional keys, so older saves load with none). A depot serves whoever
  /// holds its region: a captured depot changes sides.
  [[nodiscard]] const std::vector<std::string>& depots() const noexcept { return depots_; }
  [[nodiscard]] std::vector<std::string>& depots() noexcept { return depots_; }
  [[nodiscard]] bool has_depot(std::string_view region) const noexcept;

  /// Civil wars under way and what has happened in them (civil_war.hpp;
  /// saved as optional keys).
  [[nodiscard]] const std::vector<Uprising>& uprisings() const noexcept { return uprisings_; }
  [[nodiscard]] std::vector<Uprising>& uprisings() noexcept { return uprisings_; }
  [[nodiscard]] const std::vector<UprisingEvent>& uprising_events() const noexcept {
    return uprising_events_;
  }
  [[nodiscard]] std::vector<UprisingEvent>& uprising_events() noexcept { return uprising_events_; }
  /// Spare equipment and build licences by country (D-055; optional save
  /// keys). Change them through equipment.hpp.
  [[nodiscard]] const Arsenals& arsenals() const noexcept { return arsenals_; }
  [[nodiscard]] Arsenals& arsenals() noexcept { return arsenals_; }
  [[nodiscard]] const Licences& licences() const noexcept { return licences_; }
  [[nodiscard]] Licences& licences() noexcept { return licences_; }
  /// Companies wiped out, newest last (kept to k_fallen_keep; optional save
  /// keys).
  [[nodiscard]] const std::vector<FallenCompany>& fallen() const noexcept { return fallen_; }
  [[nodiscard]] std::vector<FallenCompany>& fallen() noexcept { return fallen_; }
  static constexpr std::size_t k_fallen_keep = 128;
  /// Vehicle designs of every country, oldest first (D-062; optional save
  /// keys).
  [[nodiscard]] const std::vector<VehicleDesign>& designs() const noexcept { return designs_; }
  [[nodiscard]] std::vector<VehicleDesign>& designs() noexcept { return designs_; }
  /// Land taken in wars that still go on, sorted by region (D-046; saved as
  /// optional keys, so older saves load with none).
  [[nodiscard]] const std::vector<Occupation>& occupations() const noexcept { return occupations_; }
  [[nodiscard]] std::vector<Occupation>& occupations() noexcept { return occupations_; }
  /// Every country's fleets (D-072, naval.hpp; optional save keys).
  [[nodiscard]] const std::vector<Fleet>& fleets() const noexcept { return fleets_; }
  [[nodiscard]] std::vector<Fleet>& fleets() noexcept { return fleets_; }
  [[nodiscard]] const Fleet* find_fleet(std::uint32_t id) const noexcept;
  [[nodiscard]] Fleet* find_fleet(std::uint32_t id) noexcept;
  [[nodiscard]] std::uint32_t next_fleet_id() const noexcept { return next_fleet_id_; }
  void set_next_fleet_id(std::uint32_t id) noexcept { next_fleet_id_ = id; }
  /// Whether the starting fleets were handed out: saves from before there
  /// were ships get theirs on the next day.
  [[nodiscard]] bool fleets_seeded() const noexcept { return fleets_seeded_; }
  void set_fleets_seeded(bool on) noexcept { fleets_seeded_ = on; }
  /// What happened at sea lately, newest last (kept to k_report_keep; not
  /// saved).
  [[nodiscard]] const std::vector<NavalEvent>& naval_events() const noexcept { return naval_events_; }
  [[nodiscard]] std::vector<NavalEvent>& naval_events() noexcept { return naval_events_; }
  /// Peaces signed lately, newest last (kept to k_report_keep).
  [[nodiscard]] const std::vector<PeaceSigned>& peaces() const noexcept { return peaces_; }
  [[nodiscard]] std::vector<PeaceSigned>& peaces() noexcept { return peaces_; }

  void clear() noexcept;

  [[nodiscard]] friend bool operator==(const ForcesState& a, const ForcesState& b) noexcept {
    return a.companies_ == b.companies_ && a.engagements_ == b.engagements_ &&
           a.sites_ == b.sites_ && a.next_company_id_ == b.next_company_id_ &&
           a.next_engagement_id_ == b.next_engagement_id_ && a.day_ == b.day_ &&
           a.name_counters_ == b.name_counters_ && a.declarations_ == b.declarations_ &&
           a.grievances_ == b.grievances_ && a.crises_ == b.crises_ &&
           a.crisis_outcomes_ == b.crisis_outcomes_ &&
           a.war_goals_ == b.war_goals_ && a.depots_ == b.depots_ &&
           a.uprisings_ == b.uprisings_ && a.uprising_events_ == b.uprising_events_ &&
           a.occupations_ == b.occupations_ && a.arsenals_ == b.arsenals_ &&
           a.licences_ == b.licences_ && a.fallen_ == b.fallen_ && a.designs_ == b.designs_ &&
           a.fleets_ == b.fleets_ && a.next_fleet_id_ == b.next_fleet_id_ &&
           a.fleets_seeded_ == b.fleets_seeded_;
  }

private:
  std::vector<Company> companies_;
  std::vector<Engagement> engagements_;
  std::unordered_map<std::string, SiteLevels> sites_;
  std::unordered_map<std::string, std::uint32_t> name_counters_;
  std::vector<WarDeclaration> declarations_;
  std::vector<Grievance> grievances_;
  std::vector<Crisis> crises_;
  std::vector<CrisisOutcome> crisis_outcomes_;
  std::vector<WarGoal> war_goals_;
  std::vector<std::string> depots_;
  std::vector<Uprising> uprisings_;
  std::vector<UprisingEvent> uprising_events_;
  Arsenals arsenals_;
  Licences licences_;
  std::vector<FallenCompany> fallen_;
  std::vector<VehicleDesign> designs_;
  std::vector<Occupation> occupations_;
  std::vector<Fleet> fleets_;
  std::uint32_t next_fleet_id_{1};
  bool fleets_seeded_{false};
  std::uint32_t next_company_id_{1};
  std::uint32_t next_engagement_id_{1};
  std::uint64_t day_{0};
  // Not saved / not compared:
  std::shared_ptr<const RegionMap> map_;
  EngagementResolver resolver_;
  bool auto_resolve_player_{true};
  std::vector<EngagementReport> reports_;
  std::vector<PeaceSigned> peaces_;
  std::vector<NavalEvent> naval_events_;
  std::unordered_map<std::string, CountryForcesSummary> summaries_;
};

// ---------------------------------------------------------------- operations

/// Why a purchase or order was refused.
enum class ForcesError : std::uint8_t {
  None = 0,
  UnknownCountry,
  UnknownRegion,
  NotOwnRegion,
  RegionRebelling,
  NoUnits,
  TooManyUnits,
  NotEnoughMoney,
  UnknownCompany,
  NotOwner,
  InCombat,
  Training,
  NoPath,
  NoDeposit,
  MaxLevel,
  NoMap,
  DepotExists,
  TooManyDepots,
  UnknownEquipment,
  SameEquipment,
  NoEquipment,
  FullStrength,
  DesignersBusy,
  TooManyDesigns,
  // At sea (D-072).
  AtSea,
  NoShip,
  ShipsBusy,
  ShipsTooSmall,
  NoPort,
  NoSeaRoute,
  NoShipyard,
  TooManyShips,
  UnknownFleet,
  FleetBusy,
  NothingToSplit,
};
[[nodiscard]] std::string_view forces_error_text(ForcesError error) noexcept;

struct PurchaseResult {
  ForcesError error{ForcesError::None};
  std::uint32_t company{0};
  double cost_money{0.0};
};

/// Treasury units per $M for a country (see ForcesParams).
[[nodiscard]] double money_per_musd(const WorldState& world, std::string_view country) noexcept;

/// GDP of a country in $M, at the same rate.
[[nodiscard]] double gdp_musd(const WorldState& world, std::string_view country) noexcept;
/// site_scale for a region `country` holds. 1 without geography.
[[nodiscard]] double site_scale_for(const WorldState& world, std::string_view country,
                                    const RegionGeo* geo) noexcept;

/// Price of a set of units in $M.
[[nodiscard]] double units_cost_musd(const UnitCounts& units) noexcept;

/// Buys a new company of `units` in `region` (must be the buyer's own,
/// not rebelling). Pays from the treasury at once. Empty name = automatic.
/// `gear` picks the equipment (raise_quote in equipment.hpp gives the price).
PurchaseResult purchase_company(WorldState& world, std::string_view country,
                                std::string_view region, const UnitCounts& units,
                                std::string name = {}, const GearChoice& gear = {});

/// Adds units to an existing company (same region rules; not in combat).
/// They bring the company's own equipment, and recruits (D-055).
PurchaseResult reinforce_company(WorldState& world, std::uint32_t company,
                                 const UnitCounts& units);

/// Orders a company to march to `target_region` along the shortest allowed
/// path: own and allied regions, and regions of countries at war with the
/// owner. Without a way by land it goes by sea if a ship is free (naval.hpp).
/// Returns the path by land, if any, through `out_path` if not null.
ForcesError order_move(WorldState& world, std::uint32_t company, std::string_view target_region,
                       std::vector<std::string>* out_path = nullptr);
ForcesError order_hold(WorldState& world, std::uint32_t company, bool defend);
/// Falls back to the nearest region the owner holds (Retreat order).
ForcesError order_retreat(WorldState& world, std::uint32_t company);
/// Moves a company to another spot inside the region it is in (a sector of
/// the region view). `from_*` is where the map shows it now, used when it
/// has no spot of its own yet. Spots are in degrees; the march takes
/// distance / speed, like a route between regions.
ForcesError order_sector(WorldState& world, std::uint32_t company, double from_lat, double from_lon,
                         double to_lat, double to_lon);
/// Extends the current route from its last region to `target_region`.
ForcesError order_waypoint(WorldState& world, std::uint32_t company,
                           std::string_view target_region);
/// Region the company will end up in (where it goes by sea, the last path
/// region, or where it is).
[[nodiscard]] std::string company_destination(const Company& company);

/// Shortest allowed path for `country` from one region to another
/// (excludes `from`, includes `to`). Empty when unreachable.
[[nodiscard]] std::vector<std::string> find_path(const WorldState& world, std::string_view country,
                                                 std::string_view from, std::string_view to);

/// Builds the next level of a resource site in a region the country owns.
PurchaseResult develop_site(WorldState& world, std::string_view country, std::string_view region,
                            ResourceKind kind);

/// Days until a moving company reaches the end of its path (0 when holding).
[[nodiscard]] double company_eta_days(const WorldState& world, const Company& company) noexcept;
[[nodiscard]] double company_speed_km_day(const WorldState& world, const Company& company) noexcept;

/// Input the resolver would get for a pending engagement.
[[nodiscard]] EngagementInput engagement_input(const WorldState& world,
                                               const Engagement& engagement);

/// `from` goes to war with `to` and the day is recorded (as a war goal with
/// no regions), so the target's answer to a peace offer can depend on it.
bool declare_war(WorldState& world, std::string_view from, std::string_view to);
/// An AI country goes to war for a stated reason: sets the war, its goal and
/// the recorded declaration.
bool ai_declare_war(WorldState& world, const WarDeclaration& d);

/// Applies an outcome to a pending engagement (casualties, retreat,
/// capture) and removes it. Returns false for an unknown id.
bool resolve_engagement(WorldState& world, std::uint32_t engagement,
                        const EngagementOutcome& outcome);
/// Resolves a pending engagement with the installed resolver (or built-in).
bool auto_resolve_pending(WorldState& world, std::uint32_t engagement);

/// Free starting companies for every country (new game only). Uses the
/// country's population and GDP to size and equip them. Deterministic.
void seed_starting_forces(WorldState& world);

/// One day: training, upkeep, resource income, marches, contact, engagements,
/// AI procurement and war moves, morale. Called from WorldState::advance_day.
void apply_forces_day(WorldState& world) noexcept;

} // namespace gsg
