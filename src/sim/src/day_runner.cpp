#include "gsg/sim/day_runner.hpp"

#include <chrono>
#include <utility>

namespace gsg {

DayRunner::~DayRunner() { wait(); }

void DayRunner::wait() const {
  if (job_.valid()) {
    job_.wait();
  }
}

bool DayRunner::start(const Simulation& sim) {
  if (job_.valid()) {
    if (job_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
      return false;
    }
    job_.get();
  }
  next_ = sim;
  wanted_ = true;
  job_ = std::async(std::launch::async, [this] { next_.tick_one_day(); });
  return true;
}

bool DayRunner::collect(Simulation& sim) {
  if (!wanted_ || !job_.valid() ||
      job_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
    return false;
  }
  job_.get();
  wanted_ = false;
  std::swap(sim.world(), next_.world());
  sim.rng() = next_.rng();
  sim.clock().tick_one_day();
  return true;
}

} // namespace gsg
