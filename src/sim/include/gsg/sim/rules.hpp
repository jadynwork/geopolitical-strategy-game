#pragma once

// Game rules read from data files (fix log item 28): unit specs, equipment, the law
// catalogue and resource site economics. The compiled tables are the
// defaults, so tests and tools run without data; the game and the headless
// runner load data/world/rules/*.csv at startup, and the shipped files hold
// exactly the compiled values (tests/test_rules.cpp checks that).
//
// Rules are global and read-only once loaded. They are not saved: a save
// played under other rules plays on under the ones loaded now.

#include "gsg/sim/equipment.hpp"
#include "gsg/sim/forces.hpp"
#include "gsg/sim/laws.hpp"
#include "gsg/sim/nuclear.hpp"
#include "gsg/sim/world_bodies.hpp"

#include <array>
#include <span>
#include <string>
#include <string_view>

namespace gsg {

/// Cost and yearly revenue at level 1 of a resource site, $M.
struct SiteEconomy {
  double cost_musd{0.0};
  double revenue_musd_year{0.0};
};

/// The compiled defaults.
[[nodiscard]] std::span<const UnitSpec, k_unit_kind_count> default_unit_specs() noexcept;
[[nodiscard]] std::span<const LawDef> default_law_catalogue() noexcept;
[[nodiscard]] std::span<const SiteEconomy, k_resource_kind_count> default_site_economy() noexcept;

/// The rules in force.
[[nodiscard]] std::span<const UnitSpec, k_unit_kind_count> unit_specs() noexcept;
[[nodiscard]] const SiteEconomy& site_economy(ResourceKind kind) noexcept;
// law_catalogue() (laws.hpp) returns the laws in force.

struct RulesLoadResult {
  bool ok{true};
  std::string error; // first problem, with the file name
};

/// Parses rules CSV text into the rules in force. Each call replaces one
/// table; on error nothing changes.
RulesLoadResult load_unit_specs_csv(std::string_view text);
RulesLoadResult load_ships_csv(std::string_view text);
/// The cheap and modern equipment; the standard sets follow the unit specs.
RulesLoadResult load_equipment_csv(std::string_view text);
RulesLoadResult load_laws_csv(std::string_view text);
RulesLoadResult load_sites_csv(std::string_view text);
/// Starting arsenals (nuclear.hpp). They apply to games started afterwards.
RulesLoadResult load_arsenals_csv(std::string_view text);
/// UN membership and council seats (world_bodies.hpp).
RulesLoadResult load_council_csv(std::string_view text);

/// Loads units.csv, equipment.csv, ships.csv, laws.csv, sites.csv, arsenals.csv, council.csv and tuning.csv (tuning.hpp) from `dir`. A missing file keeps
/// that table as it is; a bad one is reported and left unchanged.
RulesLoadResult load_rules(const std::string& dir);

/// Back to the compiled defaults (tuning included).
void reset_rules() noexcept;

/// CSV text of the rules in force, in the format the loaders read.
[[nodiscard]] std::string unit_specs_csv();
[[nodiscard]] std::string ships_csv();
[[nodiscard]] std::string equipment_csv();
[[nodiscard]] std::string laws_csv();
[[nodiscard]] std::string sites_csv();
[[nodiscard]] std::string arsenals_csv();
[[nodiscard]] std::string council_csv();

/// "unit", "lever" and resource names used in the files.
[[nodiscard]] std::string_view unit_kind_id(UnitKind kind) noexcept;
[[nodiscard]] std::string_view policy_lever_id(PolicyLever lever) noexcept;

} // namespace gsg
