#pragma once

/// Ships and fleets as the forces state keeps them (D-072). What they do is
/// in naval.hpp.

#include "gsg/sim/sea_grid.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace gsg {

/// Four tiers of ships that carry companies, then three of warships.
enum class ShipClass : std::uint8_t {
  TransportBoat = 0,
  LandingCraft,
  LandingShip,
  AssaultShip,
  PatrolBoat,
  Frigate,
  Destroyer,
  Count
};
inline constexpr std::size_t k_ship_class_count = static_cast<std::size_t>(ShipClass::Count);

struct ShipSpec {
  std::string_view name;   // "Landing craft"
  std::string_view plural; // "Landing craft"
  int tier;                // 1 smallest
  int room;                // platoons on foot it carries; a platoon with vehicles takes two
  double cost_musd;
  double upkeep_musd_year;
  double power;            // strength in a battle at sea
  double hull;             // damage it takes to sink it
  double speed_km_day;
  int build_days;
  bool modern;             // needs the industry that builds modern equipment
};

using ShipCounts = std::array<std::uint16_t, k_ship_class_count>;

struct Fleet {
  std::uint32_t id{0};
  std::string owner;
  std::string name;
  ShipCounts ships{};
  /// Hull points of damage not yet repaired.
  double damage{0.0};
  /// Days until ships on the slip are launched (0 = in service).
  std::uint32_t build_days{0};
  /// The region whose port it lies in or off, or last left.
  std::string port;
  /// Region whose port it is sailing to; empty while it lies in port.
  std::string to;
  /// The way there from where it cast off, and how far along it is.
  std::vector<SeaSpot> course;
  double sailed_km{0.0};
  /// Carrying companies: where it takes them on (empty once they are aboard)
  /// and where it lands them.
  std::string pickup;
  std::string landing;
  /// Told to stay where it is sent, even off a foreign coast.
  bool on_station{false};
  /// Licks its wounds until this day: no new battle before it.
  std::uint64_t battle_after{0};

  [[nodiscard]] bool building() const noexcept { return build_days > 0; }
  [[nodiscard]] bool at_sea() const noexcept { return !to.empty(); }

  [[nodiscard]] friend bool operator==(const Fleet&, const Fleet&) = default;
};

/// Something that happened at sea, for the news (not saved).
struct NavalEvent {
  enum class Kind : std::uint8_t {
    Launched = 0, ///< new ships joined `fleet`
    Landed,       ///< companies went ashore in `region`
    Battle,       ///< `country` beat `other` at sea near `region`
    Lost,         ///< ships `country` was building in `region` fell with its port
  };
  Kind kind{Kind::Launched};
  std::uint64_t day{0};
  std::string country;
  std::string other;
  std::string fleet;
  std::string other_fleet;
  std::string region;
  /// Launched, Lost: ships. Landed: companies. Battle: ships `country` lost.
  int count{0};
  /// Battle: ships `other` lost, and the soldiers drowned on both sides.
  int other_count{0};
  int drowned{0};
  SeaSpot at;
};

} // namespace gsg
