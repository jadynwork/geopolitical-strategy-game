#include "gsg/sim/fiscal.hpp"

#include "gsg/sim/laws.hpp"
#include "gsg/sim/world_state.hpp"

#include <algorithm>
#include <cmath>

namespace gsg {

namespace {

using P = FiscalParams;

constexpr double k_day = 1.0 / 365.0;

[[nodiscard]] double clamp01(double v) noexcept { return std::clamp(v, 0.0, 1.0); }

[[nodiscard]] double* slider_of(CountryState& c, Service s) noexcept {
  switch (s) {
  case Service::PublicSpending: return &c.spending_level;
  case Service::Infrastructure: return &c.infrastructure_investment;
  case Service::Education: return &c.education_investment;
  case Service::Healthcare: return &c.healthcare_investment;
  case Service::Research: return &c.research_spending;
  case Service::Agriculture: return &c.agriculture_spending;
  case Service::Energy: return &c.energy_spending;
  case Service::Materials: return &c.materials_spending;
  case Service::Welfare: return &c.welfare_spending;
  case Service::Stability: return &c.stability_spending;
  case Service::Policing: return &c.policing_spending;
  case Service::AntiCorruption: return &c.anti_corruption_spending;
  case Service::Count: break;
  }
  return nullptr;
}

/// One day of a memory moving toward `now`.
[[nodiscard]] double settle(double memory, double now, double years_up, double years_down) noexcept {
  const double years = now > memory ? years_up : years_down;
  return years > 0.0 ? memory + (now - memory) * std::min(1.0, k_day / years) : now;
}

template <class Level>
[[nodiscard]] double felt(Level level) noexcept {
  const double programs = (level(Service::Infrastructure) + level(Service::Education) +
                           level(Service::Healthcare) + level(Service::Welfare)) /
                          4.0;
  return P::k_services_spending_weight * level(Service::PublicSpending) +
         (1.0 - P::k_services_spending_weight) * programs;
}

} // namespace

double service_slider(const CountryState& country, Service service) noexcept {
  const double* slot = slider_of(const_cast<CountryState&>(country), service);
  return slot != nullptr ? clamp01(*slot) : 0.0;
}

double lender_share(const CountryState& country) noexcept {
  const FiscalMemory& m = country.fiscal;
  if (!m.active || m.cost_base <= 0.0) {
    return 1.0;
  }
  return clamp01(country.macro.cost_scale / m.cost_base);
}

double service_running(const CountryState& country, Service service) noexcept {
  const double slider = service_slider(country, service);
  if (!country.fiscal.active) {
    return slider;
  }
  return std::min(slider, country.fiscal.running[static_cast<std::size_t>(service)]) *
         lender_share(country);
}

double lender_limit(const CountryState& country) noexcept {
  const double limit = std::max(P::k_lender_min_ratio,
                                P::k_lender_start_factor * country.macro.start_debt_ratio);
  return is_adopted(country.government, "fiscal_rule") ? limit + P::k_lender_fiscal_rule : limit;
}

double services_felt(const CountryState& country) noexcept {
  return felt([&](Service s) { return service_running(country, s); });
}

double services_used_to(const CountryState& country) noexcept {
  if (!country.fiscal.active) {
    return services_felt(country);
  }
  return felt([&](Service s) { return country.fiscal.used_to[static_cast<std::size_t>(s)]; });
}

double tax_shock(const CountryState& country) noexcept {
  return country.fiscal.active ? std::max(0.0, clamp01(country.tax_rate) - country.fiscal.tax)
                               : 0.0;
}

double service_cut(const CountryState& country) noexcept {
  return country.fiscal.active
             ? std::max(0.0, services_used_to(country) - services_felt(country))
             : 0.0;
}

double spending_rush(const CountryState& country) noexcept {
  if (!country.fiscal.active) {
    return 0.0;
  }
  double rush = 0.0;
  for (std::size_t i = 0; i < k_service_count; ++i) {
    rush += std::max(0.0, service_slider(country, static_cast<Service>(i)) -
                              country.fiscal.running[i]);
  }
  return rush / static_cast<double>(k_service_count);
}

double tax_burden(const CountryState& country) noexcept {
  return country.fiscal.active
             ? std::max(0.0, clamp01(country.tax_rate) - EconomyParams::k_default_tax_rate)
             : 0.0;
}

double effective_tax_rate(const CountryState& country) noexcept {
  const double slider = clamp01(country.tax_rate);
  if (!country.fiscal.active) {
    return slider;
  }
  const double rate = std::min(slider, country.fiscal.collected);
  const double above = std::max(0.0, rate - EconomyParams::k_default_tax_rate);
  return rate * std::max(0.0, 1.0 - P::k_tax_leak * above);
}

void start_fiscal_memory(CountryState& country) noexcept {
  FiscalMemory& m = country.fiscal;
  m = {};
  m.active = true;
  m.tax = m.collected = clamp01(country.tax_rate);
  m.cost_base = country.macro.fiscal_calibrated() ? country.macro.cost_scale : 0.0;
  for (std::size_t i = 0; i < k_service_count; ++i) {
    m.used_to[i] = m.running[i] = service_slider(country, static_cast<Service>(i));
  }
}

void advance_fiscal_memory(CountryState& country) noexcept {
  FiscalMemory& m = country.fiscal;
  if (!m.active) {
    return;
  }
  const double tax = clamp01(country.tax_rate);
  m.collected = std::min(tax, m.collected + P::k_collect_per_year * k_day);
  m.tax = settle(m.tax, tax, P::k_years_accept_tax_rise, P::k_years_accept_tax_cut);
  for (std::size_t i = 0; i < k_service_count; ++i) {
    const auto service = static_cast<Service>(i);
    m.running[i] = std::min(service_slider(country, service),
                            m.running[i] + P::k_build_per_year * k_day);
    m.used_to[i] = settle(m.used_to[i], service_running(country, service),
                          P::k_years_accept_better, P::k_years_accept_worse);
  }
}

bool undo_unpopular_budget(CountryState& country) noexcept {
  FiscalMemory& m = country.fiscal;
  if (!m.active) {
    return false;
  }
  // Small differences are not what the vote was about.
  constexpr double k_noticeable = 0.01;
  bool changed = false;
  if (country.tax_rate > m.tax + k_noticeable) {
    country.tax_rate = m.tax;
    changed = true;
  }
  for (const Service s : {Service::PublicSpending, Service::Infrastructure, Service::Education,
                          Service::Healthcare, Service::Welfare}) {
    double* slider = slider_of(country, s);
    const double before = m.used_to[static_cast<std::size_t>(s)];
    if (*slider < before - k_noticeable) {
      *slider = before;
      changed = true;
    }
  }
  return changed;
}

} // namespace gsg
