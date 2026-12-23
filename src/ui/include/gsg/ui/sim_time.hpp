#pragma once

#include "gsg/sim/clock.hpp"

#include <cstddef>
#include <cstdint>
#include <string>

namespace gsg::ui {

/// Wall-clock driver around the existing discrete `gsg::GameClock`.
/// `GameClock::speed()` is interpreted as **simulation days per real second**.
class SimTimeController {
public:
  static constexpr std::uint32_t k_speed_day = 1;
  static constexpr std::uint32_t k_speed_week = 7;
  static constexpr std::uint32_t k_speed_month = 30;

  explicit SimTimeController(gsg::CalendarDate start = gsg::CalendarDate{});

  [[nodiscard]] gsg::GameClock& clock() noexcept { return clock_; }
  [[nodiscard]] const gsg::GameClock& clock() const noexcept { return clock_; }

  void pause() noexcept;
  void resume() noexcept;
  void toggle_pause() noexcept;

  /// Set days/sec to one of the presets (1, 7, or 30). Other values clamp to nearest.
  void set_speed_days_per_second(std::uint32_t days_per_second) noexcept;
  void cycle_speed_faster() noexcept;
  void cycle_speed_slower() noexcept;

  /// Advance the simulation from wall-clock `dt_seconds` (ignored while paused).
  /// Returns how many day ticks ran.
  std::uint32_t update(double dt_seconds) noexcept;

  /// For a caller that works each day out itself (DayRunner): adds wall-clock
  /// time and says whether a day is owed, without moving the clock. When days
  /// take longer than the chosen speed allows, the arrears are dropped and
  /// game time runs slower instead of piling up.
  [[nodiscard]] bool day_due(double dt_seconds) noexcept;
  /// The owed day is done: moves the clock on by it.
  void finish_day() noexcept;

  /// e.g. "2000-01-01  PAUSED  1d/s" or "2000-01-15  PLAY  7d/s"
  [[nodiscard]] std::string status_line() const;

private:
  [[nodiscard]] static std::size_t preset_index(std::uint32_t speed) noexcept;

  gsg::GameClock clock_;
  double day_accum_ = 0.0;
};

}  // namespace gsg::ui
