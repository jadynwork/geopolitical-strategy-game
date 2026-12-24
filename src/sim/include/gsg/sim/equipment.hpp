#pragma once

// Equipment: what the platoons of a company fight with (D-055). Each unit
// type has a cheap, a standard and a modern choice, and a company picks one
// per unit type. Equipment is counted in sets; one set equips one platoon.
//
// The standard sets come from units.csv, so a company nobody re-equips costs
// and fights exactly as units.csv says. The others are rows of
// data/world/rules/equipment.csv.
//
// A country can build basic and standard sets as it likes. Modern sets are
// limited by its industry (modern_capacity): past the limit it has to take
// them from another company or bring them in from abroad.

#include "gsg/sim/forces.hpp"

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gsg {

class WorldState;

/// Generations, 1 is the oldest.
inline constexpr int k_generation_basic = 1;
inline constexpr int k_generation_standard = 2;
inline constexpr int k_generation_modern = 3;

struct EquipmentSpec {
  std::string id;          // "modern_tank"; the standard sets use the unit's id
  UnitKind unit{UnitKind::Rifle};
  std::string name;        // "Modern tanks", at most 18 characters
  int generation{k_generation_standard};
  double cost_musd{0.0};   // one platoon with its men and this equipment, $M
  double upkeep_musd_year{0.0};
  double attack{0.0};      // per platoon at full strength
  double defense{0.0};
  double speed_km_day{0.0};
  int build_days{0};
  /// Country whose design it is; empty = known everywhere.
  std::string maker{};

  [[nodiscard]] friend bool operator==(const EquipmentSpec&, const EquipmentSpec&) = default;
};

/// Everything in the rules, by unit type and then by generation.
[[nodiscard]] std::span<const EquipmentSpec> equipment_catalogue() noexcept;
/// Null for an unknown id. Knows vehicle designs too (vehicle_design.hpp).
[[nodiscard]] const EquipmentSpec* find_equipment(std::string_view id) noexcept;
/// The unit type's standard set.
[[nodiscard]] const EquipmentSpec& standard_equipment(UnitKind kind) noexcept;
/// The unit type's set of a generation (its standard one when it has none).
[[nodiscard]] const EquipmentSpec& equipment_of(UnitKind kind, int generation) noexcept;

/// What a country can pick from for a unit type, cheapest generation first:
/// what everyone knows, its own designs, and foreign equipment it owns or may
/// build under licence.
[[nodiscard]] std::vector<const EquipmentSpec*> equipment_choices(const WorldState& world,
                                                                  std::string_view country, UnitKind kind);

/// What the equipment alone costs (the price less the platoon's recruits):
/// what re-equipping a platoon, or selling a set, is worth.
[[nodiscard]] double equipment_set_cost_musd(const EquipmentSpec& spec) noexcept;

/// Whether an AI country would replace `now` with `next`: clearly stronger, by
/// attack and defense together.
[[nodiscard]] bool is_upgrade(const EquipmentSpec& now, const EquipmentSpec& next) noexcept;

// ------------------------------------------------------------ what one has

/// Spare sets in the country's depots.
[[nodiscard]] int arsenal_sets(const WorldState& world, std::string_view country,
                               std::string_view id) noexcept;
/// Puts sets in the country's depots; `bought` when they come from abroad.
/// False for an unknown country or id, or fewer than one set.
bool add_to_arsenal(WorldState& world, std::string_view country, std::string_view id, int sets,
                    bool bought = false);
/// Takes sets out of the depots (sold or given away). False, and nothing
/// taken, when there are fewer.
bool take_from_arsenal(WorldState& world, std::string_view country, std::string_view id, int sets);
/// Drops empty entries, and counts of bought sets that were lost. The calls
/// here do it themselves; needed only after a company is gone.
void settle_arsenal(WorldState& world, std::string_view country);
/// Sets the country owns, in depots and with its companies.
[[nodiscard]] int equipment_held(const WorldState& world, std::string_view country,
                                 std::string_view id) noexcept;

// ----------------------------------------------------------- what one builds

/// Whether the country can build the set at all: basic and standard always,
/// modern with the industry for it or a licence, its own designs once they
/// are ready, another country's only under licence.
[[nodiscard]] bool can_make(const WorldState& world, std::string_view country,
                            const EquipmentSpec& spec);
[[nodiscard]] bool can_make(const WorldState& world, std::string_view country, std::string_view id);
/// A bought licence: can_make is true from now on, whatever the industry.
/// False for an unknown country or id.
bool grant_licence(WorldState& world, std::string_view country, std::string_view id);
[[nodiscard]] bool has_licence(const WorldState& world, std::string_view country,
                               std::string_view id) noexcept;

/// How many modern sets the country's industry keeps in service (each licence
/// adds a few of what it is for), and how many it owns that it built itself. Bought sets don't
/// count.
[[nodiscard]] int modern_capacity(const WorldState& world, std::string_view country) noexcept;
[[nodiscard]] int modern_built(const WorldState& world, std::string_view country) noexcept;

/// Sets of `spec` the country can still build. A licence's own few count for
/// what it licenses only; past those a set takes from the country's industry.
[[nodiscard]] int sets_buildable(const WorldState& world, std::string_view country,
                                 const EquipmentSpec& spec);

/// Share [0, 1] of the spare parts the owner gets for a type of equipment. A
/// company's gear fights at this share of its strength. 1 unless a country
/// that sold it has cut the owner off (parts_supply in market.hpp).
[[nodiscard]] double equipment_parts01(const WorldState& world, std::string_view owner,
                                       std::string_view id) noexcept;

// -------------------------------------------------------- what a company has

/// The set a company's platoons of `kind` use.
[[nodiscard]] const EquipmentSpec& company_equipment(const Company& company, UnitKind kind) noexcept;
/// The gear a company raised with `gear` would use for `kind`.
[[nodiscard]] const EquipmentSpec& chosen_equipment(const GearChoice& gear, UnitKind kind) noexcept;
/// Every unit type at one generation ("all cheap", "all modern").
[[nodiscard]] GearChoice gear_of_generation(int generation);
/// Attack or defense of the whole company at full strength, with its gear.
[[nodiscard]] double company_attack(const WorldState& world, const Company& company) noexcept;
[[nodiscard]] double company_defense(const WorldState& world, const Company& company) noexcept;
[[nodiscard]] double company_upkeep_musd_year(const Company& company) noexcept;
/// Road speed of its slowest platoon, km a day.
[[nodiscard]] double company_road_speed(const Company& company) noexcept;
/// The company's gear against standard gear, for the battle layer: 1 = all
/// standard, about 0.8 all basic, 1.2 all modern.
[[nodiscard]] double company_gear_quality(const WorldState& world, const Company& company) noexcept;

/// What changing one unit type of a company to `id` would take.
struct RefitQuote {
  ForcesError error{ForcesError::None};
  int sets{0};           // platoons to equip
  int from_stock{0};     // of those, sets already in the depots
  double cost_musd{0.0}; // to build the rest
  int days{0};           // out of action while it learns them
  /// Company that hands its sets over (0 = none needed): it gets this
  /// company's old sets in return.
  std::uint32_t donor{0};
};
/// `take` allows taking the sets from the owner's least experienced company
/// that has them, when none can be built.
[[nodiscard]] RefitQuote refit_quote(const WorldState& world, std::uint32_t company, UnitKind kind,
                                     std::string_view id, bool take = false);
/// Does it: pays, moves the sets and puts the company in training.
PurchaseResult refit_company(WorldState& world, std::uint32_t company, UnitKind kind,
                             std::string_view id, bool take = false);

/// Price of a new company with the given gear (one id per unit type, empty =
/// standard), $M: spare sets cost only their men. `error` says why not.
struct RaiseQuote {
  ForcesError error{ForcesError::None};
  double cost_musd{0.0};
  int days{0};
};
[[nodiscard]] RaiseQuote raise_quote(const WorldState& world, std::string_view country,
                                     const UnitCounts& units, const GearChoice& gear);
/// Takes the spare sets a new or growing company uses out of the depots
/// (purchase_company and reinforce_company do this themselves).
void draw_sets(WorldState& world, std::string_view country, const UnitCounts& units,
               const GearChoice& gear);

} // namespace gsg
