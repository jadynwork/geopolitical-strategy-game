// Laws in force (docs/INERTIA_ARCHITECTURE.md 2.6, phase P2c). The catalogue
// and rules are in laws.hpp; this file applies them to the world each day.
#include "gsg/sim/laws.hpp"
#include "gsg/sim/world_state.hpp"
#include "world_state_detail.hpp"

#include <algorithm>

namespace gsg {
using namespace detail;

namespace {

[[nodiscard]] double* lever_slot(CountryState& c, PolicyLever lever) noexcept {
  switch (lever) {
  case PolicyLever::None: return nullptr;
  case PolicyLever::TaxRate: return &c.tax_rate;
  case PolicyLever::Military: return &c.military_spending;
  case PolicyLever::AntiCorruption: return &c.anti_corruption_spending;
  case PolicyLever::Healthcare: return &c.healthcare_investment;
  case PolicyLever::Energy: return &c.energy_spending;
  case PolicyLever::Materials: return &c.materials_spending;
  case PolicyLever::DebtRepayment: return &c.debt_repayment;
  }
  return nullptr;
}

void hold_bands(CountryState& c) noexcept {
  for (const auto& id : c.government.adopted) {
    const LawDef* law = find_law(id);
    if (law == nullptr) {
      continue;
    }
    for (const auto& band : law->bands) {
      if (double* slot = lever_slot(c, band.lever)) {
        *slot = std::clamp(*slot, band.min, band.max);
      }
    }
  }
}

} // namespace

LawError WorldState::enact_law(std::string_view country_id, std::string_view law_id) {
  CountryState* c = find_country(country_id);
  if (c == nullptr) {
    return LawError::UnknownCountry;
  }
  const LawDef* law = find_law(law_id);
  if (law == nullptr) {
    return LawError::UnknownLaw;
  }
  const LawError why =
      enact_on(c->government, *law, c->inertia.mass, c->inertia.institutional_trust);
  if (why == LawError::None) {
    hold_bands(*c);
  }
  return why;
}

LawError WorldState::repeal_law(std::string_view country_id, std::string_view law_id) {
  CountryState* c = find_country(country_id);
  if (c == nullptr) {
    return LawError::UnknownCountry;
  }
  const LawDef* law = find_law(law_id);
  if (law == nullptr) {
    return LawError::UnknownLaw;
  }
  return repeal_on(c->government, *law, c->inertia.mass, c->inertia.institutional_trust);
}

void WorldState::apply_laws_day() noexcept {
  for (auto& c : countries_) {
    GovernmentState& g = c.government;
    if (g.cooldown_days > 0) {
      --g.cooldown_days;
    }
    g.days_in_force.resize(g.adopted.size(), 0);
    for (auto& d : g.days_in_force) {
      if (d < GovernmentState::k_no_change) {
        ++d;
      }
    }
    if (c.inertia.seeded) {
      add_political_capital(g,
                            LawParams::k_capital_regen * (0.5 + clamp01(c.approval)) *
                                (0.5 + clamp01(c.inertia.institutional_trust)),
                            LawParams::k_capital_cap);
    }
    if (g.adopted.empty() && g.days_since_change == GovernmentState::k_no_change) {
      continue;
    }
    hold_bands(c);
    const LawTotals totals = law_totals(g);
    if (totals.approval_daily != 0.0) {
      c.approval = clamp01(c.approval + totals.approval_daily);
    }
    if (g.days_since_change < LawParams::k_change_unrest_days) {
      const double push = LawParams::k_change_unrest *
                          (1.0 - clamp01(c.inertia.institutional_trust)) /
                          static_cast<double>(LawParams::k_change_unrest_days);
      for (auto& r : regions_) {
        if (r.country != c.id) {
          continue;
        }
        const double before = r.unrest;
        r.unrest = clamp01(r.unrest + push);
        note_unrest(r, UnrestCause::LawChange, before);
      }
    }
    if (g.days_since_change < GovernmentState::k_no_change) {
      ++g.days_since_change;
    }
  }
}

} // namespace gsg
