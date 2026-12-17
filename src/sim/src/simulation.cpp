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

void Simulation::load_world_data(const data::WorldData& data) {
  world_ = WorldState::from_world_data(data);
}

void Simulation::tick_one_day() noexcept {
  const std::uint8_t month = clock_.current_date().month;
  clock_.tick_one_day();
  world_.advance_day(rng_);
  if (clock_.current_date().month != month) {
    world_.apply_ai_governments();
  }
}

std::uint32_t Simulation::advance_step() noexcept {
  if (clock_.paused() || clock_.speed() == 0) {
    return 0;
  }
  const std::uint32_t speed = clock_.speed();
  for (std::uint32_t i = 0; i < speed; ++i) {
    tick_one_day();
  }
  return speed;
}

void Simulation::replace_state(GameClock clock, DeterministicRng rng, WorldState world) noexcept {
  clock_ = std::move(clock);
  rng_ = std::move(rng);
  world_ = std::move(world);
}

} // namespace gsg
