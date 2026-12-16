#include "gsg/sim/calendar.hpp"

#include <cstdio>

namespace gsg {

bool is_leap_year(std::int32_t year) noexcept {
  if (year % 400 == 0) {
    return true;
  }
  if (year % 100 == 0) {
    return false;
  }
  return year % 4 == 0;
}

std::uint8_t days_in_month(std::int32_t year, std::uint8_t month) noexcept {
  static constexpr std::uint8_t k_days[] = {0, 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  if (month < 1 || month > 12) {
    return 0;
  }
  if (month == 2 && is_leap_year(year)) {
    return 29;
  }
  return k_days[month];
}

bool CalendarDate::is_valid() const noexcept {
  if (month < 1 || month > 12) {
    return false;
  }
  const auto dim = days_in_month(year, month);
  return day >= 1 && day <= dim;
}

std::string CalendarDate::to_string() const {
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%04d-%02u-%02u", static_cast<int>(year),
                static_cast<unsigned>(month), static_cast<unsigned>(day));
  return std::string{buf};
}

void advance_one_day(CalendarDate& date) noexcept {
  const auto dim = days_in_month(date.year, date.month);
  if (date.day < dim) {
    ++date.day;
    return;
  }
  date.day = 1;
  if (date.month < 12) {
    ++date.month;
    return;
  }
  date.month = 1;
  ++date.year;
}

} // namespace gsg
