#pragma once

#include "gsg/data/types.hpp"
#include "gsg/sim/calendar.hpp"
#include "gsg/sim/clock.hpp"
#include "gsg/sim/rng.hpp"
#include "gsg/sim/world_state.hpp"

#include <cstdint>

namespace gsg {

struct SimulationConfig {
  CalendarDate start_date{2000, 1, 1};
  std::uint64_t rng_seed{0xC0FFEEULL};
  std::uint32_t initial_speed{1};
  bool start_paused{false};
};

/// Headless simulation façade: owns clock, deterministic RNG, and live world state.
class Simulation {
public:
  explicit Simulation(SimulationConfig config = {});

  [[nodiscard]] GameClock& clock() noexcept { return clock_; }
  [[nodiscard]] const GameClock& clock() const noexcept { return clock_; }
  [[nodiscard]] DeterministicRng& rng() noexcept { return rng_; }
  [[nodiscard]] const DeterministicRng& rng() const noexcept { return rng_; }
  [[nodiscard]] WorldState& world() noexcept { return world_; }
  [[nodiscard]] const WorldState& world() const noexcept { return world_; }
  [[nodiscard]] const SimulationConfig& config() const noexcept { return config_; }

  /// Replace live world from loaded content (ids, ownership, placeholder numbers).
  void load_world_data(const data::WorldData& data);

  /// Advance one calendar day and apply one deterministic world tick.
  void tick_one_day() noexcept;

  /// One input frame: apply pause/speed to advance day ticks (and world with them).
  /// Returns the number of day ticks that ran.
  std::uint32_t advance_step() noexcept;

  void replace_state(GameClock clock, DeterministicRng rng, WorldState world) noexcept;

  [[nodiscard]] friend bool operator==(const Simulation& a, const Simulation& b) noexcept {
    return a.clock_ == b.clock_ && a.rng_ == b.rng_ && a.world_ == b.world_;
  }

private:
  SimulationConfig config_{};
  GameClock clock_;
  DeterministicRng rng_;
  WorldState world_;
};

} // namespace gsg
