#pragma once

/// Ships: carrying companies across water, and battles at sea (D-070).
///
///   Build    In any of a country's own regions with a port. New ships join a
///            fleet lying idle there, or make a new one.
///   Carry    A company ordered to a region no road leads to goes by sea
///            (order_move). It marches to a port, a fleet with room takes it
///            on, lands it at the nearest port to where it is going, and it
///            marches on from there. Companies going to the same landing
///            share a fleet up to its room.
///   Land     On its own, an ally's or an enemy's coast. On an enemy coast it
///            fights as it would arriving by road. A company beaten there goes
///            back aboard while its fleet lies off the coast.
///   Supply   A fleet that carries lying off a coast supplies it. Ground held
///            overseas is supplied while its owner has ships that carry,
///            unless enemy warships lie off its ports.
///   Fight    Fleets at war that come within k_contact_km of each other fight
///            if either has warships. Warships shield the carriers with them.
///            Men aboard who no longer fit drown. The loser runs for port.
///
/// Straits closed to a country (sea.hpp) are closed to its ships.

#include "gsg/sim/fleet.hpp"
#include "gsg/sim/forces.hpp"

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gsg {

class WorldState;

/// PLACEHOLDERS awaiting calibration.
struct NavalParams {
  static constexpr double k_contact_km = 120.0;
  static constexpr int k_battle_rounds = 3;
  /// Hull damage a round does per point of power.
  static constexpr double k_hit_per_power = 0.3;
  /// Strength of a fleet fighting off one of its own ports.
  static constexpr double k_home_water = 1.25;
  /// Days before a fleet fights again.
  static constexpr std::uint64_t k_battle_pause_days = 5;
  /// Share of its hulls a fleet in its own port repairs a day.
  static constexpr double k_repair_per_day = 0.02;
  /// Most ships one country keeps, built or on the slips.
  static constexpr int k_max_ships = 60;
  /// How much farther a kilometre by road counts than one by sea when a
  /// company picks a port: ships are about this much faster.
  static constexpr double k_road_factor = 8.0;
  /// Detour, km by road, a company takes to land on friendly ground.
  static constexpr double k_hostile_landing_km = 150.0;
  /// Times the price of a ship an AI country has in the treasury before it buys.
  static constexpr double k_ai_reserve = 6.0;
};

[[nodiscard]] std::span<const ShipSpec, k_ship_class_count> ship_specs() noexcept;
[[nodiscard]] std::span<const ShipSpec, k_ship_class_count> default_ship_specs() noexcept;
[[nodiscard]] const ShipSpec& ship_spec(ShipClass ship) noexcept;
[[nodiscard]] std::string_view ship_class_id(ShipClass ship) noexcept;
[[nodiscard]] inline bool carries(ShipClass ship) noexcept { return ship_spec(ship).room > 0; }

[[nodiscard]] int ship_count(const Fleet& fleet) noexcept;
/// Room for platoons, all its ships together.
[[nodiscard]] int fleet_room(const Fleet& fleet) noexcept;
/// Speed of its slowest ship.
[[nodiscard]] double fleet_speed_km_day(const Fleet& fleet) noexcept;
/// Strength in a battle, less for damage.
[[nodiscard]] double fleet_power(const Fleet& fleet) noexcept;
[[nodiscard]] double fleet_hull(const Fleet& fleet) noexcept;
[[nodiscard]] double fleet_upkeep_musd_year(const Fleet& fleet) noexcept;
/// Room one platoon takes, and a whole company.
[[nodiscard]] int unit_load(UnitKind kind) noexcept;
[[nodiscard]] int company_load(const Company& company) noexcept;
/// Room taken by the companies aboard a fleet or booked on it.
[[nodiscard]] int fleet_load(const WorldState& world, std::uint32_t fleet) noexcept;
/// Where it is now. False without a map or port.
[[nodiscard]] bool fleet_position(const WorldState& world, const Fleet& fleet, SeaSpot& out) noexcept;
/// Days until it reaches the port it is sailing to (0 in port).
[[nodiscard]] double fleet_eta_days(const Fleet& fleet) noexcept;

/// The port of a region; null inland or without a sea grid.
[[nodiscard]] const SeaSpot* region_port(const WorldState& world, std::string_view region) noexcept;
[[nodiscard]] bool has_port(const WorldState& world, std::string_view country) noexcept;

/// Why a ship can't be laid down there (None = it can).
[[nodiscard]] ForcesError ship_block(const WorldState& world, std::string_view country,
                                     std::string_view region, ShipClass ship);
/// Lays down a ship and pays for it.
PurchaseResult build_ship(WorldState& world, std::string_view country, std::string_view region,
                          ShipClass ship);
/// The region a country builds ships in unless told: its capital if that has
/// a port, else its most populous region that does. Empty when it has none.
[[nodiscard]] std::string home_port(const WorldState& world, std::string_view country);

/// Sends a fleet to a region's port, with whoever is aboard. A port on foreign
/// ground: it lies off the coast. With companies aboard it lands them.
ForcesError order_fleet(WorldState& world, std::uint32_t fleet, std::string_view region);
/// Sends it to the nearest port of its own.
ForcesError order_fleet_home(WorldState& world, std::uint32_t fleet);
/// Parts the warships from the carriers, or halves a fleet of one sort. Only
/// in port with nobody booked. `out` gets the new fleet.
ForcesError split_fleet(WorldState& world, std::uint32_t fleet, std::uint32_t* out = nullptr);
/// Every other idle fleet of its owner in the same port joins it.
ForcesError join_fleets(WorldState& world, std::uint32_t fleet);

/// Sends a company to a region by sea (order_move does so when there is no
/// way by land).
ForcesError order_sea_move(WorldState& world, std::uint32_t company, std::string_view target);
/// Whether order_sea_move would find a way, without working out the course.
[[nodiscard]] ForcesError sea_move_block(const WorldState& world, const Company& company,
                                         std::string_view target);
/// Takes a company off the passenger list; one at sea stays aboard.
void leave_fleet(WorldState& world, Company& company);
/// A company with nowhere to fall back to boards a fleet of its owner lying
/// off its region. False when none has room.
bool evacuate_by_sea(WorldState& world, Company& company);
/// Days until a company going by sea lands.
[[nodiscard]] double voyage_eta_days(const WorldState& world, const Company& company);

/// Starting fleets for every country with a coast (new games, and saves from
/// before there were ships). Does nothing without a sea grid or when done.
void seed_starting_fleets(WorldState& world);

/// One day at sea, after the day's marches.
void apply_naval_day(WorldState& world);
/// An AI country's monthly decisions: ships for a war overseas, and landings.
void ai_naval_turn(WorldState& world, std::string_view country);

/// Regions where ships of `country` that carry lie, and whether it may supply
/// held ground overseas at all (supply.cpp).
struct SeaSupply {
  bool carriers{false};
  std::vector<std::string> lying;      // regions its carriers lie off
  std::vector<std::string> blockaded;  // regions enemy warships lie off
};
[[nodiscard]] SeaSupply sea_supply(const WorldState& world, std::string_view country);

} // namespace gsg
