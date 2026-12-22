// Laws in force (docs/INERTIA_ARCHITECTURE.md 2.6, phase P2c). The catalogue
// and rules are in laws.hpp; this file applies them to the world each day.
#include "gsg/sim/laws.hpp"
#include "gsg/sim/assessment.hpp"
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

/// The law each personality favours when nothing presses.
[[nodiscard]] std::string_view favourite_law(GovernmentPersonality p) noexcept {
  switch (p) {
  case GovernmentPersonality::growth: return "export_promotion";
  case GovernmentPersonality::austerity: return "fiscal_rule";
  case GovernmentPersonality::populist: return "universal_healthcare";
  case GovernmentPersonality::militarist: return "professional_army";
  }
  return {};
}

} // namespace

void WorldState::apply_ai_laws(const std::vector<std::vector<std::size_t>>& neighbours) {
  for (std::size_t i = 0; i < countries_.size(); ++i) {
    CountryState& c = countries_[i];
    if (!c.inertia.seeded || c.government.cooldown_days > 0 ||
        (!player_country_id_.empty() && c.id == player_country_id_) ||
        (!no_ai_laws_id_.empty() && c.id == no_ai_laws_id_)) {
      continue;
    }
    AiLawView view;
    view.favourite = favourite_law(
        country_personality(c));
    view.approval = c.approval;
    view.risk_premium = c.macro_explain.risk_premium;
    view.trade_shock = c.industry_explain.shock;
    for (const auto& other : countries_) {
      if (other.id != c.id && at_war(c.id, other.id)) {
        view.at_war = true;
        break;
      }
    }
    view.threatened = rising_power_military(*this, i, neighbours) > 0.0;
    if (const auto id = ai_law_to_repeal(c.government, view); !id.empty()) {
      (void)repeal_law(c.id, id);
    } else if (const auto next = ai_law_to_enact(c.government, view); !next.empty()) {
      (void)enact_law(c.id, next);
    }
  }
}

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
      // Fix log item 20: backed by the elites, a government builds capital
      // faster.
      const double elites =
          c.politics.seeded
              ? (PoliticsParams::k_capital_elite_floor + elite_support(c.politics)) *
                    (c.politics.opposition_days > 0 ? PoliticsParams::k_opposition_regen : 1.0)
              : 1.0;
      add_political_capital(g,
                            LawParams::k_capital_regen * (0.5 + clamp01(c.approval)) *
                                (0.5 + clamp01(c.inertia.institutional_trust)) * elites,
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
