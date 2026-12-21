#include "gsg/sim/laws.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace gsg {

namespace {

using L = PolicyLever;

// PLACEHOLDER values (docs/INERTIA_ARCHITECTURE.md 2.6).
constexpr std::array<LawDef, 9> k_laws{{
    {"industrial_policy_act", "Industrial Policy Act", 0, 3.0,
     {{{L::Energy, 0.40, 1.0}, {L::Materials, 0.40, 1.0}}}, 1.25, 1.0, -0.0003,
     ""},
    {"strategic_reserves_act", "Strategic Reserves Act", 0, 2.0,
     {{{L::Energy, 0.30, 1.0}, {L::Materials, 0.30, 1.0}}}, 1.10, 1.0, 0.0,
     "halves the first shock of a sanction"},
    {"export_promotion", "Export Promotion", 0, 2.0,
     {{{L::TaxRate, 0.0, 0.55}, {}}}, 1.10, 1.0, 0.0,
     "raises the goods export share"},
    {"fiscal_rule", "Fiscal Rule", 1, 3.0,
     {{{L::DebtRepayment, 0.10, 1.0}, {}}}, 1.15, 1.0, 0.0,
     "lowers the risk premium and replaces the automatic debt brake"},
    {"civil_service_reform", "Civil Service Reform", 1, 4.0,
     {{{L::AntiCorruption, 0.20, 1.0}, {}}}, 1.30, 0.85, 0.0, ""},
    {"universal_healthcare", "Universal Healthcare", 1, 3.0,
     {{{L::Healthcare, 0.40, 1.0}, {}}}, 1.10, 1.0, 0.0002,
     "wounded soldiers return faster"},
    {"professional_army", "Professional Army", 2, 3.0,
     {{{L::Military, 0.30, 1.0}, {}}}, 1.40, 1.0, 0.0,
     "army upkeep +10%"},
    {"conscription", "Conscription", 2, 2.0, {{{}, {}}}, 1.10, 1.0, -0.0005,
     "raises the army ceiling and draws on the labour force"},
    {"forward_basing", "Forward Basing", 2, 3.0,
     {{{L::Military, 0.35, 1.0}, {}}}, 1.15, 1.0, 0.0,
     "raises power projection; allies count its deterrence"},
}};

[[nodiscard]] double clamp01(double v) noexcept { return std::clamp(v, 0.0, 1.0); }

[[nodiscard]] std::size_t index_of(const GovernmentState& gov, std::string_view id) noexcept {
  for (std::size_t i = 0; i < gov.adopted.size(); ++i) {
    if (gov.adopted[i] == id) {
      return i;
    }
  }
  return gov.adopted.size();
}

void start_change(GovernmentState& gov, double mass, double trust) {
  gov.cooldown_days = law_cooldown_days(mass, trust);
  gov.days_since_change = 0;
}

} // namespace

std::span<const LawDef> law_catalogue() noexcept { return k_laws; }

const LawDef* find_law(std::string_view id) noexcept {
  for (const auto& law : k_laws) {
    if (law.id == id) {
      return &law;
    }
  }
  return nullptr;
}

bool is_adopted(const GovernmentState& gov, std::string_view id) noexcept {
  return index_of(gov, id) < gov.adopted.size();
}

std::string_view law_error_text(LawError error) noexcept {
  switch (error) {
  case LawError::None: return "ok";
  case LawError::UnknownCountry: return "unknown country";
  case LawError::UnknownLaw: return "unknown law";
  case LawError::AlreadyInForce: return "the law is already in force";
  case LawError::NotInForce: return "the law is not in force";
  case LawError::Cooldown: return "parliament is still busy with the last change";
  case LawError::NotEnoughCapital: return "not enough political capital";
  }
  return "unknown";
}

LawError can_enact(const GovernmentState& gov, const LawDef& law) noexcept {
  if (is_adopted(gov, law.id)) {
    return LawError::AlreadyInForce;
  }
  if (gov.cooldown_days > 0) {
    return LawError::Cooldown;
  }
  if (gov.political_capital < law.political_capital_cost) {
    return LawError::NotEnoughCapital;
  }
  return LawError::None;
}

LawError can_repeal(const GovernmentState& gov, const LawDef& law) noexcept {
  if (!is_adopted(gov, law.id)) {
    return LawError::NotInForce;
  }
  if (gov.cooldown_days > 0) {
    return LawError::Cooldown;
  }
  if (gov.political_capital < LawParams::k_repeal_cost_share * law.political_capital_cost) {
    return LawError::NotEnoughCapital;
  }
  return LawError::None;
}

std::uint32_t law_cooldown_days(double mass, double trust) noexcept {
  const double days = LawParams::k_cooldown_days * (0.6 + 0.8 * clamp01(mass)) *
                      (1.2 - 0.4 * clamp01(trust));
  return static_cast<std::uint32_t>(std::lround(days));
}

LawError enact_on(GovernmentState& gov, const LawDef& law, double mass, double trust) {
  const LawError why = can_enact(gov, law);
  if (why != LawError::None) {
    return why;
  }
  gov.political_capital -= law.political_capital_cost;
  gov.adopted.emplace_back(law.id);
  gov.days_in_force.push_back(0);
  start_change(gov, mass, trust);
  return LawError::None;
}

LawError repeal_on(GovernmentState& gov, const LawDef& law, double mass, double trust) {
  const LawError why = can_repeal(gov, law);
  if (why != LawError::None) {
    return why;
  }
  const std::size_t i = index_of(gov, law.id);
  gov.political_capital -= LawParams::k_repeal_cost_share * law.political_capital_cost;
  const std::uint32_t days = i < gov.days_in_force.size() ? gov.days_in_force[i] : 0;
  if (days < LawParams::k_early_repeal_days) {
    gov.pending_trust_hit += LawParams::k_early_repeal_trust;
  }
  gov.adopted.erase(gov.adopted.begin() + static_cast<std::ptrdiff_t>(i));
  if (i < gov.days_in_force.size()) {
    gov.days_in_force.erase(gov.days_in_force.begin() + static_cast<std::ptrdiff_t>(i));
  }
  start_change(gov, mass, trust);
  return LawError::None;
}

void add_political_capital(GovernmentState& gov, double amount, double cap) {
  gov.political_capital = std::clamp(gov.political_capital + amount, 0.0, cap);
}

LawTotals law_totals(const GovernmentState& gov) noexcept {
  LawTotals t;
  for (const auto& id : gov.adopted) {
    const LawDef* law = find_law(id);
    if (law == nullptr) {
      continue;
    }
    if (law->engine < t.gain.size()) {
      t.gain[law->engine] *= law->gain_multiplier;
    }
    t.lag *= law->lag_multiplier;
    t.approval_daily += law->approval_daily_delta;
  }
  return t;
}

} // namespace gsg
