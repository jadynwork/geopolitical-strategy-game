#pragma once

#include <cstdint>
#include <string>

namespace gsg {

/// Simple Gregorian calendar date used as the simulation start / current day.
/// Days are discrete ticks; this type is only a human-readable labeling of those ticks.
struct CalendarDate {
  std::int32_t year{2026};
  std::uint8_t month{1}; // 1–12
  std::uint8_t day{1};   // 1–31

  [[nodiscard]] bool is_valid() const noexcept;
  [[nodiscard]] std::string to_string() const;

  [[nodiscard]] friend bool operator==(const CalendarDate& a, const CalendarDate& b) noexcept {
    return a.year == b.year && a.month == b.month && a.day == b.day;
  }

  [[nodiscard]] friend bool operator!=(const CalendarDate& a, const CalendarDate& b) noexcept {
    return !(a == b);
  }
};

[[nodiscard]] bool is_leap_year(std::int32_t year) noexcept;
[[nodiscard]] std::uint8_t days_in_month(std::int32_t year, std::uint8_t month) noexcept;

/// Advance a valid date by one calendar day.
void advance_one_day(CalendarDate& date) noexcept;

} // namespace gsg
