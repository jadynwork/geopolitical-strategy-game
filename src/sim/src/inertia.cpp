#include "gsg/sim/inertia.hpp"
#include "gsg/sim/macro.hpp"

#include <algorithm>
#include <cmath>

namespace gsg {

namespace {

[[nodiscard]] double clamp01(double v) noexcept { return std::clamp(v, 0.0, 1.0); }

} // namespace

std::string_view ratchet_name(Ratchet ratchet) noexcept {
  switch (ratchet) {
  case Ratchet::SanctionResistant: return "Sanction-resistant economy";
  case Ratchet::IndispensableSupplier: return "Indispensable supplier";
  case Ratchet::TrustedBorrower: return "Trusted borrower";
  case Ratchet::DurableInstitutions: return "Durable institutions";
  case Ratchet::VeteranDoctrine: return "Veteran doctrine";
  case Ratchet::CredibleDeterrent: return "Credible deterrent";
  case Ratchet::Count: break;
  }
  return "Ratchet";
}

std::string_view stock_cause_name(StockCause cause) noexcept {
  switch (cause) {
  case StockCause::Programs: return "Government programs";
  case StockCause::Laws: return "Laws";
  case StockCause::Overload: return "Too many programs at once";
  case StockCause::Labour: return "Workers available";
  case StockCause::Sites: return "Oil, gas and mines";
  case StockCause::Veterans: return "Veteran companies";
  case StockCause::Fading: return "Fading without spending";
  case StockCause::Neglect: return "Crowded out";
  case StockCause::Unrest: return "Unrest";
  case StockCause::WarExhaustion: return "War exhaustion";
  case StockCause::HarshPolicy: return "Harsh taxes or cuts";
  case StockCause::WarDamage: return "War damage";
  case StockCause::BlockedTrade: return "Trade cut off";
  case StockCause::BrokenLaw: return "Law dropped too soon";
  case StockCause::Count: break;
  }
  return "Other";
}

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

double stock_target(double anchor, double effort, double start, double slope,
                    double slope_down, double floor) noexcept {
  const double dev = effort - start;
  const double target = anchor + (dev >= 0.0 ? slope : slope_down) * dev;
  return std::clamp(target, std::clamp(floor, 0.0, 1.0), 1.0);
}

double stock_approach(double stock, double target, double rate_up, double rate_down,
                      double dt_years) noexcept {
  const double s = clamp01(stock);
  const double gap = target - s;
  const double rate = gap > 0.0 ? rate_up : rate_down;
  const double k = std::min(1.0, std::max(0.0, rate * dt_years));
  return clamp01(s + gap * k);
}

double inertia_level_factor(const InertiaState& state) noexcept {
  if (!state.seeded) {
    return 1.0;
  }
  const double d = state.industrial_depth - state.anchor[0];
  const double t = state.institutional_trust - state.anchor[1];
  double labour = 1.0;
  if (state.army_labour > 0.0) {
    labour = std::pow(1.0 - std::min(0.5, state.army_labour), 1.0 - MacroParams::k_capital_share);
  }
  if (d == 0.0 && t == 0.0) {
    return labour;
  }
  return labour * std::exp(InertiaParams::k_level_industrial_depth * d +
                           InertiaParams::k_level_trust * t);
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
