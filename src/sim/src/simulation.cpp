#include "gsg/sim/simulation.hpp"

#include <utility>

namespace gsg {

Simulation::Simulation(SimulationConfig config)
    : config_(config),
      clock_(config.start_date),
      rng_(config.rng_seed) {
  clock_.set_speed(config.initial_speed == 0 ? 1u : config.initial_speed);
  clock_.set_paused(config.start_paused);
}

std::uint32_t Simulation::advance_step(bool draw_rng_per_day) {
  const std::uint32_t advanced = clock_.advance_step();
  if (draw_rng_per_day) {
    for (std::uint32_t i = 0; i < advanced; ++i) {
      (void)rng_.next_u64();
    }
  }
  return advanced;
}

void Simulation::replace_state(GameClock clock, DeterministicRng rng) noexcept {
  clock_ = std::move(clock);
  rng_ = std::move(rng);
}

} // namespace gsg
