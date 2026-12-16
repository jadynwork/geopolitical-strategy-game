#pragma once

#include "gsg/sim/calendar.hpp"
#include "gsg/sim/clock.hpp"
#include "gsg/sim/rng.hpp"

#include <cstdint>

namespace gsg {

struct SimulationConfig {
  CalendarDate start_date{2000, 1, 1};
  std::uint64_t rng_seed{0xC0FFEEULL};
  std::uint32_t initial_speed{1};
  bool start_paused{false};
};

/// Headless simulation façade: owns the clock and deterministic RNG.
/// Later systems (economy, politics, data) can hang off this without a screen.
class Simulation {
public:
  explicit Simulation(SimulationConfig config = {});

  [[nodiscard]] GameClock& clock() noexcept { return clock_; }
  [[nodiscard]] const GameClock& clock() const noexcept { return clock_; }
  [[nodiscard]] DeterministicRng& rng() noexcept { return rng_; }
  [[nodiscard]] const DeterministicRng& rng() const noexcept { return rng_; }
  [[nodiscard]] const SimulationConfig& config() const noexcept { return config_; }

  /// One input frame: apply pause/speed to advance day ticks.
  /// Optionally consumes one RNG draw per advanced day so save/load tests exercise RNG state.
  std::uint32_t advance_step(bool draw_rng_per_day = false);

  void replace_state(GameClock clock, DeterministicRng rng) noexcept;

  [[nodiscard]] friend bool operator==(const Simulation& a, const Simulation& b) noexcept {
    return a.clock_ == b.clock_ && a.rng_ == b.rng_;
  }

private:
  SimulationConfig config_{};
  GameClock clock_;
  DeterministicRng rng_;
};

} // namespace gsg
