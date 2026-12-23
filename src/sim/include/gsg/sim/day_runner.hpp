#pragma once

#include "gsg/sim/simulation.hpp"

#include <future>

namespace gsg {

/// Works out the next day on a second thread, so a slow day never holds up the
/// thread that draws and reads input. The worker has its own copy of the
/// world; the caller's stays usable meanwhile and changes only in collect().
///
/// Call it from one thread. Anything that changes the world itself (an order, a
/// load, a battle's result) must call abandon() first: the day being worked out
/// does not know about the change, and is worked out again from the new world.
class DayRunner {
public:
  DayRunner() = default;
  ~DayRunner();
  DayRunner(const DayRunner&) = delete;
  DayRunner& operator=(const DayRunner&) = delete;

  /// Starts on the day after `sim`. Does nothing and returns false while the
  /// worker is still on an earlier day, an abandoned one included.
  bool start(const Simulation& sim);
  /// Moves `sim` to the finished day, if there is one. Never waits. The clock's
  /// pause and speed stay as they are.
  bool collect(Simulation& sim);
  /// Drops the day being worked out, if any. Never waits.
  void abandon() noexcept { wanted_ = false; }
  /// Blocks until the worker is idle. For tests.
  void wait() const;

private:
  Simulation next_;
  std::future<void> job_;
  bool wanted_{false};
};

} // namespace gsg
