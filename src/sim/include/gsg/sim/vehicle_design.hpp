#pragma once

// Vehicle designs (D-062): a country's own equipment, drawn up by the player
// or an AI. A design starts from a generation's ordinary vehicle and shares
// points between firepower, armor and speed. Research opens the newer
// generations and adds points; the newest one exists only as designs.
//
// Everything about a design but its progress is in its id, so
// find_equipment() answers for one as for a row of equipment.csv, and every
// call that takes an equipment id takes a design's: refits, depots, licences.

#include "gsg/sim/equipment.hpp"
#include "gsg/sim/forces.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace gsg {

class WorldState;

/// Generations beyond the rows of equipment.csv: only designs reach it.
inline constexpr int k_generation_next = 4;

/// Tuning (data/world/rules/tuning.csv). PLACEHOLDERS.
struct DesignParams {
  /// Weapons research is the research level, plus these times industrial
  /// depth and size squared (as for modern sets): a big country has more
  /// engineers to start with.
  static inline double k_tech_industry = 0.5;
  static inline double k_tech_size = 0.4;
  /// Weapons research that opens the modern and the next generation, and that
  /// each extra point takes.
  static inline double k_modern_tech = 0.45;
  static inline double k_next_tech = 1.0;
  static inline double k_point_tech = 0.2;
  /// What one point above or below the ordinary changes: attack or defense,
  /// and speed. Every point over the ordinary nine adds k_price_step to the
  /// price; one under it saves only k_saving_step, or a stripped-down modern
  /// vehicle would cost less than the standard one it beats.
  static inline double k_power_step = 0.15;
  static inline double k_speed_step = 0.12;
  static inline double k_price_step = 0.10;
  static inline double k_saving_step = 0.05;
  /// The next generation against the modern vehicle: strength and price.
  static inline double k_next_power = 1.3;
  static inline double k_next_price = 1.5;
  /// Developing a design costs this many sets of it, and takes this many days
  /// at full research spending (half as fast without any).
  static inline double k_develop_sets = 10.0;
  static inline double k_develop_days = 180.0;
};

/// Points in each trait, 1 to k_design_trait_max; k_design_ordinary is the
/// generation's ordinary vehicle.
inline constexpr int k_design_trait_max = 5;
inline constexpr int k_design_ordinary = 3;
/// Extra points research can add to the ordinary 9.
inline constexpr int k_design_bonus_max = 3;
/// Designs a country keeps in production per unit type.
inline constexpr int k_designs_per_unit = 3;

struct DesignChoice {
  UnitKind unit{UnitKind::Tank};
  int generation{k_generation_standard};
  int firepower{k_design_ordinary};
  int armor{k_design_ordinary};
  int speed{k_design_ordinary};

  [[nodiscard]] int points() const noexcept { return firepower + armor + speed; }
  [[nodiscard]] friend bool operator==(const DesignChoice&, const DesignChoice&) = default;
};

/// Unit types with a vehicle to design.
[[nodiscard]] bool can_design(UnitKind kind) noexcept;
/// "Basic", "Standard", "Modern", "Next-gen".
[[nodiscard]] std::string_view generation_name(int generation) noexcept;

/// The equipment the choice makes. `serial` numbers the owner's designs of the
/// unit type. For a preview any owner and serial do.
[[nodiscard]] EquipmentSpec design_spec(std::string_view owner, const DesignChoice& choice, int serial);
/// The spec of a design's id; null when it isn't one.
[[nodiscard]] const EquipmentSpec* find_design_spec(std::string_view id);

/// What a design's id stands for; empty when it isn't one.
[[nodiscard]] std::optional<DesignChoice> design_choice_of(std::string_view id);

/// The country's weapons research.
[[nodiscard]] double design_tech(const WorldState& world, std::string_view country) noexcept;
/// Weapons research a generation takes; 0 for the first two.
[[nodiscard]] double generation_tech(int generation) noexcept;
[[nodiscard]] int best_generation(const WorldState& world, std::string_view country) noexcept;
/// Points the country may spend on a design of `generation`; 0 when it is
/// still closed.
[[nodiscard]] int design_points(const WorldState& world, std::string_view country, int generation) noexcept;

struct DesignQuote {
  ForcesError error{ForcesError::None};
  double cost_musd{0.0};
  int days{0};
};
/// Busy while another design is on the drawing board, NoEquipment for a closed
/// generation or too many points, TooManyUnits with no room for another.
[[nodiscard]] DesignQuote design_quote(const WorldState& world, std::string_view country,
                                       const DesignChoice& choice);
/// Pays for a design and starts it. `cost_money` is what it took.
PurchaseResult start_design(WorldState& world, std::string_view country, const DesignChoice& choice);
/// The design being developed; null when there is none.
[[nodiscard]] const VehicleDesign* current_design(const WorldState& world, std::string_view country) noexcept;
[[nodiscard]] int design_days_left(const WorldState& world, const VehicleDesign& design) noexcept;
/// Finished and not retired.
[[nodiscard]] bool design_ready(const WorldState& world, std::string_view id) noexcept;
/// Takes a design out of production, or cancels its development. Sets already built stay in service.
bool retire_design(WorldState& world, std::string_view id);

/// Daily: moves every design on.
void advance_designs(WorldState& world);
/// What an AI country would develop now: its army's main vehicle, in a newer
/// generation than it has. Starts it when it can afford to.
void ai_start_design(WorldState& world, std::string_view country);

} // namespace gsg
