#include "gsg/sim/clock.hpp"

namespace gsg {

GameClock::GameClock(CalendarDate start) : start_(start), current_(start) {
  if (!start_.is_valid()) {
    start_ = CalendarDate{2000, 1, 1};
    current_ = start_;
  }
}

void GameClock::set_speed(std::uint32_t speed) noexcept {
  if (speed > k_max_speed) {
    speed = k_max_speed;
  }
  speed_ = speed;
}

void GameClock::tick_one_day() noexcept {
  advance_one_day(current_);
  ++day_index_;
}

std::uint32_t GameClock::advance_step() noexcept {
  if (paused_ || speed_ == 0) {
    return 0;
  }
  for (std::uint32_t i = 0; i < speed_; ++i) {
    tick_one_day();
  }
  return speed_;
}

void GameClock::set_state(CalendarDate current, std::uint64_t day_index, bool paused,
                          std::uint32_t speed) noexcept {
  if (!current.is_valid()) {
    current = start_;
    day_index = 0;
  }
  current_ = current;
  day_index_ = day_index;
  paused_ = paused;
  set_speed(speed);
}

} // namespace gsg
