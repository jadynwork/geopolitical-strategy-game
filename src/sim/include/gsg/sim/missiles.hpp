#pragma once

/// Missiles fired from a country's depots (D-070). Two sets of the catalogue
/// can be launched as well as issued to a company:
///
/// Smart missiles   short reach; they go for the strongest enemy company in
///                  the region, its men and its vehicles, or for the garrison
///                  where no company stands.
/// Guided rockets   long reach; they wreck the region: its output,
///                  infrastructure and the owner's will to fight.
///
/// A launch uses up one spare set. It needs a war with whoever holds the
/// region, and a region the country holds, or one of its companies, in reach.
/// Missiles wear a company down but never wipe it out, and add less to a region
/// the more of it is in ruins, so ground is still taken by troops. Everything
/// they change is in the save already.

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace gsg {

class WorldState;

struct MissileParams {
  /// Reach from a held region's or a company's region's centre, km. A
  /// neighbouring region is always in reach.
  static inline double k_smart_range_km = 400.0;
  static inline double k_rocket_range_km = 1200.0;
  /// Share of the men and vehicles struck that are out of action.
  static inline double k_smart_losses = 0.20;
  static inline double k_rocket_losses = 0.08;
  /// Damage to the region, on the scale of a battle's damage01.
  static inline double k_smart_damage = 0.05;
  static inline double k_rocket_damage = 0.15;
  /// Of the men hit, the share killed. The rest are wounded.
  static inline double k_killed_share = 0.35;
};

/// What can be launched, by equipment id.
inline constexpr std::array<std::string_view, 2> k_missile_items{"smart_missiles",
                                                                 "guided_rockets"};
[[nodiscard]] bool is_missile(std::string_view item) noexcept;

enum class MissileBlock : std::uint8_t {
  None = 0,
  NotAMissile,
  NoneSpare,   ///< no set in the depots
  NoTarget,    ///< unknown region, or nobody's
  OwnRegion,
  NotAtWar,    ///< with the country that holds the region
  OutOfReach,
};

/// Why `from` cannot launch `item` at `region` now. None when it can.
[[nodiscard]] MissileBlock missile_blocked(const WorldState& world, std::string_view from,
                                           std::string_view item, std::string_view region);

struct MissileResult {
  MissileBlock block{MissileBlock::None};
  std::string holder;   ///< country that was hit
  std::string company;  ///< name of the company that was hit, empty for the garrison
  int killed{0};
  int wounded{0};
  int vehicles{0};
  double damage01{0.0};  ///< added to the region
};
/// Uses up one set and strikes. Changes nothing when blocked.
MissileResult launch_missiles(WorldState& world, std::string_view from, std::string_view item,
                              std::string_view region);

} // namespace gsg
