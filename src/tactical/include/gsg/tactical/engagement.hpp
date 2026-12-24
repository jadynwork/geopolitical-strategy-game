#pragma once

// Strategic <-> tactical interface. Plain data only: gsg::sim fills an
// EngagementSetup when two hostile companies meet, and applies the
// EngagementResult it gets back from either the manual battle screen or
// auto_resolve(). Both paths run the same tactical rules (design doc: one
// shared combat rule set for played and auto-resolved fights).

#include <cstdint>
#include <string>
#include <vector>

namespace gsg::tactical {

/// Battlefield biome. Picks the map generator, ground, buildings, vegetation
/// and camouflage. Plains is temperate farmland.
enum class Terrain : std::uint8_t {
  Urban,       ///< dense mud-brick town (arid)
  Desert,
  Forest,      ///< temperate / boreal woodland
  Plains,      ///< temperate farmland
  Mountain,
  Industrial,  ///< brick warehouses, rail yards, concrete (temperate cities)
  Jungle,
  Arctic,
  Coast,
};

[[nodiscard]] const char* terrain_name(Terrain terrain) noexcept;  // "INDUSTRIAL"

/// Pick the battlefield biome for a region from its strategic terrain class
/// and geography (latitude in degrees, deposits in [0, 1]).
[[nodiscard]] Terrain refine_biome(Terrain base, double lat, double minerals01,
                                   double timber01, bool coastal = false) noexcept;

/// Role of one battlefield unit (a soldier, or one vehicle with its crew).
enum class UnitRole : std::uint8_t {
  Lead,       ///< squad leader: rifle, +aim to nearby allies
  Rifleman,   ///< baseline
  Heavy,      ///< machine gun: suppress specialist
  Medic,      ///< extra medkits
  Marksman,   ///< long range, high aim
  Assault,    ///< mobile, close range
  AntiTank,   ///< rocket: big damage vs vehicles
  Vehicle,    ///< APC / technical: armour, heavy gun
};

[[nodiscard]] const char* role_name(UnitRole role) noexcept;  // "MEDIC"

/// One named member of the player's lead squad.
struct SquadMember {
  std::string name;          ///< e.g. "SGT. DIAKITE"
  UnitRole role = UnitRole::Rifleman;
  float health01 = 1.f;      ///< carried-over wounds (1 = fit)
  float experience01 = 0.f;  ///< raises aim
};

/// One side of an engagement: a company (or a militia/garrison when
/// company_id is empty).
struct ForceDesc {
  std::string company_id;    ///< "" = garrison / militia
  std::string country_id;    ///< owner country id or ISO
  std::string display_name;  ///< "3rd Infantry Company"
  int troops = 120;          ///< men in the company
  int vehicles = 2;          ///< armoured / technical vehicles
  float quality01 = 0.5f;    ///< training x equipment (aim, armour)
  float morale01 = 0.7f;     ///< how long before the side breaks
  /// The named lead squad's survivors from its last battle (may be empty).
  /// The battle fills the open places from the company, up to a full squad if
  /// it has the men.
  std::vector<SquadMember> lead_squad;
  /// The company's units by type (fix log item 6). All zero = unknown: the
  /// battle uses its generic rifle mix. Rifle platoons field riflemen and
  /// MG teams, recon sections marksmen, anti-tank teams rocket teams,
  /// mechanized platoons IFVs and tank platoons tanks. Artillery has no
  /// figure on the field.
  struct UnitMix {
    int rifle = 0;
    int mechanized = 0;
    int tank = 0;
    int recon = 0;
    int artillery = 0;
    int antitank = 0;
    [[nodiscard]] bool known() const noexcept {
      return rifle + mechanized + tank + recon + artillery + antitank > 0;
    }
  };
  UnitMix mix;
  /// Company experience in [0, 1]: veterans aim better (lead squad and the
  /// rest of the company alike).
  float experience01 = 0.f;
};

struct EngagementSetup {
  std::string engagement_id;
  std::string region_id;
  std::string sector_name;   ///< shown in the title bar: the state or province, e.g. "Gao"
  Terrain terrain = Terrain::Urban;
  std::uint64_t seed = 1;
  ForceDesc attacker;
  ForceDesc defender;
  /// Which force the player commands when fighting manually.
  bool player_is_attacker = true;
  /// Free tactical view with no engagement: the player's troops on the
  /// ground of the region, no enemy, nothing decided. Leaving changes nothing
  /// on the strategic map.
  bool patrol = false;
};

enum class Outcome : std::uint8_t { AttackerWon, DefenderWon, Inconclusive };

struct EngagementResult {
  std::string engagement_id;
  Outcome outcome = Outcome::Inconclusive;
  int attacker_killed = 0;
  int attacker_wounded = 0;
  int defender_killed = 0;
  int defender_wounded = 0;
  int attacker_vehicles_lost = 0;
  int defender_vehicles_lost = 0;
  /// Share of the sector the attacker holds at the end (0..1). The strategic
  /// layer captures the region at >= 0.5.
  float territory_secured01 = 0.f;
  bool played_manually = false;
  int turns = 0;
  /// Experience each side's company gains from the fight (fix log item 7).
  float attacker_experience_gain = 0.f;
  float defender_experience_gain = 0.f;
  /// Share of the battlefield's cover and buildings destroyed, 0..1.
  float damage01 = 0.f;
  /// The commanded side's lead squad afterwards: survivors only, with their
  /// wounds (health01) and experience. Feed it back as that force's
  /// lead_squad next time.
  std::vector<SquadMember> lead_squad;
  /// The squad above belongs to the attacker (else the defender).
  bool lead_squad_is_attacker = true;
};

/// Fight the engagement headless with AI on every side. Deterministic for a
/// given setup (including seed).
[[nodiscard]] EngagementResult auto_resolve(const EngagementSetup& setup);

/// A ready-made engagement for demos and tests (urban sector, 3rd Infantry
/// Company vs rebel militia).
[[nodiscard]] EngagementSetup make_sample_setup(std::uint64_t seed = 7);

}  // namespace gsg::tactical
