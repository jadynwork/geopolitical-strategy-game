#include "gsg/sim/inertia.hpp"

#include <algorithm>
#include <cmath>

namespace gsg {

namespace {

[[nodiscard]] double clamp01(double v) noexcept { return std::clamp(v, 0.0, 1.0); }

} // namespace

double mass_from_gdp_usd(double gdp_usd) noexcept {
  if (!(gdp_usd > 0.0) || !std::isfinite(gdp_usd)) {
    return InertiaParams::k_mass_default;
  }
  return clamp01(std::log10(gdp_usd / InertiaParams::k_mass_gdp_floor_usd) /
                 InertiaParams::k_mass_log_span);
}

double build_lag_days(Engine engine, double mass) noexcept {
  double base = InertiaParams::k_lag_economy_days;
  if (engine == Engine::Legitimacy) {
    base = InertiaParams::k_lag_legitimacy_days;
  } else if (engine == Engine::Military) {
    base = InertiaParams::k_lag_military_days;
  }
  return base * (InertiaParams::k_lag_mass_base + InertiaParams::k_lag_mass_slope * clamp01(mass));
}

double pipeline_step(double effort, double input, double dt_days, double lag_days) noexcept {
  if (!(lag_days > 0.0)) {
    return input;
  }
  const double k = std::min(1.0, std::max(0.0, dt_days) / lag_days);
  return effort + (input - effort) * k;
}

double stock_step(double stock, double effort, double efficiency, double gain, double decay,
                  double floor, double dt_years) noexcept {
  const double s = clamp01(stock);
  const double grow = gain * effort * efficiency * (1.0 - s) * dt_years;
  const double above = s > floor ? s - floor : 0.0;
  const double wear = decay * above * dt_years;
  return clamp01(s + grow - wear);
}

std::uint8_t ratchet_step(std::uint8_t tier, double value, const RatchetBand* bands,
                          std::size_t band_count) noexcept {
  if (bands == nullptr || band_count == 0) {
    return 0;
  }
  if (tier > band_count) {
    tier = static_cast<std::uint8_t>(band_count);
  }
  if (tier < band_count && value >= bands[tier].up) {
    return static_cast<std::uint8_t>(tier + 1);
  }
  if (tier > 0 && value < bands[tier - 1].down) {
    return static_cast<std::uint8_t>(tier - 1);
  }
  return tier;
}

double bandwidth_capacity(double mass, double trust) noexcept {
  return (InertiaParams::k_capacity_base + InertiaParams::k_capacity_mass_slope * clamp01(mass)) *
         (InertiaParams::k_capacity_trust_base +
          InertiaParams::k_capacity_trust_slope * clamp01(trust));
}

double bandwidth_efficiency(double load, double capacity) noexcept {
  if (!(load > 0.0)) {
    return 1.0;
  }
  if (!(capacity > 0.0)) {
    return 0.0;
  }
  return std::min(1.0, capacity / load);
}

} // namespace gsg
