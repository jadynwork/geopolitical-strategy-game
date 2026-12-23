#include "gsg/ui/sim_time.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <sstream>

namespace gsg::ui {
namespace {

constexpr std::array<std::uint32_t, 3> k_presets = {
    SimTimeController::k_speed_day, SimTimeController::k_speed_week,
    SimTimeController::k_speed_month};

}  // namespace

SimTimeController::SimTimeController(gsg::CalendarDate start) : clock_(start) {
  clock_.pause();
  clock_.set_speed(k_speed_day);
}

void SimTimeController::pause() noexcept { clock_.pause(); }

void SimTimeController::resume() noexcept { clock_.resume(); }

void SimTimeController::toggle_pause() noexcept {
  if (clock_.paused()) {
    clock_.resume();
  } else {
    clock_.pause();
  }
}

std::size_t SimTimeController::preset_index(std::uint32_t speed) noexcept {
  std::size_t best = 0;
  std::uint32_t best_dist = (speed > k_presets[0]) ? (speed - k_presets[0])
                                                   : (k_presets[0] - speed);
  for (std::size_t i = 1; i < k_presets.size(); ++i) {
    const std::uint32_t dist = (speed > k_presets[i]) ? (speed - k_presets[i])
                                                      : (k_presets[i] - speed);
    if (dist < best_dist) {
      best_dist = dist;
      best = i;
    }
  }
  return best;
}

void SimTimeController::set_speed_days_per_second(
    std::uint32_t days_per_second) noexcept {
  const auto idx = preset_index(days_per_second);
  clock_.set_speed(k_presets[idx]);
}

void SimTimeController::cycle_speed_faster() noexcept {
  auto idx = preset_index(clock_.speed());
  if (idx + 1 < k_presets.size()) {
    ++idx;
  }
  clock_.set_speed(k_presets[idx]);
}

void SimTimeController::cycle_speed_slower() noexcept {
  auto idx = preset_index(clock_.speed());
  if (idx > 0) {
    --idx;
  }
  clock_.set_speed(k_presets[idx]);
}

std::uint32_t SimTimeController::update(double dt_seconds) noexcept {
  if (clock_.paused() || clock_.speed() == 0 || !(dt_seconds > 0.0) ||
      !std::isfinite(dt_seconds)) {
    return 0;
  }

  // Cap a single update so a long hitch cannot jump years; allow up to 1s
  // so tests and slow frames still advance a full second of sim time.
  constexpr double k_max_dt = 1.0;
  if (dt_seconds > k_max_dt) {
    dt_seconds = k_max_dt;
  }

  day_accum_ += dt_seconds * static_cast<double>(clock_.speed());
  std::uint32_t ticks = 0;
  constexpr std::uint32_t k_max_ticks_per_frame = 120;
  while (day_accum_ >= 1.0 && ticks < k_max_ticks_per_frame) {
    clock_.tick_one_day();
    day_accum_ -= 1.0;
    ++ticks;
  }
  if (ticks == k_max_ticks_per_frame && day_accum_ >= 1.0) {
    day_accum_ = std::fmod(day_accum_, 1.0);
  }
  return ticks;
}

bool SimTimeController::day_due(double dt_seconds) noexcept {
  if (clock_.paused()) {
    return false;
  }
  if (dt_seconds > 0.0 && std::isfinite(dt_seconds)) {
    // Up to two days owed smooths over an uneven frame.
    constexpr double k_max_owed_days = 2.0;
    day_accum_ = std::min(k_max_owed_days,
                          day_accum_ + dt_seconds * static_cast<double>(clock_.speed()));
  }
  return day_accum_ >= 1.0;
}

void SimTimeController::finish_day() noexcept {
  clock_.tick_one_day();
  day_accum_ = std::max(0.0, day_accum_ - 1.0);
}

std::string SimTimeController::status_line() const {
  std::ostringstream out;
  out << clock_.current_date().to_string();
  out << (clock_.paused() ? "  PAUSED  " : "  PLAY  ");
  out << clock_.speed() << "d/s";
  return out.str();
}

}  // namespace gsg::ui
