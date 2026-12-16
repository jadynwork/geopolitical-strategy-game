#pragma once

#include "gsg/sim/calendar.hpp"

#include <cstdint>

namespace gsg {

/// Discrete day-tick clock. Wall time does not drive this clock.
/// Pause and speed are inputs that control how many ticks a step advances.
class GameClock {
public:
  explicit GameClock(CalendarDate start = CalendarDate{});

  [[nodiscard]] const CalendarDate& start_date() const noexcept { return start_; }
  [[nodiscard]] const CalendarDate& current_date() const noexcept { return current_; }
  [[nodiscard]] std::uint64_t day_index() const noexcept { return day_index_; }
  [[nodiscard]] bool paused() const noexcept { return paused_; }
  [[nodiscard]] std::uint32_t speed() const noexcept { return speed_; }

  void set_paused(bool paused) noexcept { paused_ = paused; }
  void pause() noexcept { paused_ = true; }
  void resume() noexcept { paused_ = false; }

  /// Speed is how many day-ticks run per call to advance_step().
  /// Zero is treated as pause for that step (no ticks). Speed is clamped to a sane max.
  void set_speed(std::uint32_t speed) noexcept;

  /// Advance exactly one day tick, ignoring pause/speed. Used for precise control and tests.
  void tick_one_day() noexcept;

  /// Apply pause/speed: if paused or speed==0, advance 0 days; otherwise advance `speed` days.
  /// Returns the number of day ticks that ran.
  std::uint32_t advance_step() noexcept;

  void set_state(CalendarDate current, std::uint64_t day_index, bool paused, std::uint32_t speed) noexcept;

  [[nodiscard]] friend bool operator==(const GameClock& a, const GameClock& b) noexcept {
    return a.start_ == b.start_ && a.current_ == b.current_ && a.day_index_ == b.day_index_ &&
           a.paused_ == b.paused_ && a.speed_ == b.speed_;
  }

private:
  CalendarDate start_{};
  CalendarDate current_{};
  std::uint64_t day_index_{0};
  bool paused_{false};
  std::uint32_t speed_{1};

  static constexpr std::uint32_t k_max_speed = 365u;
};

} // namespace gsg
