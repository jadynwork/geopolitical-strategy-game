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
     "more blocked trade re-routed"},
    {"export_promotion", "Export Promotion", 0, 2.0,
     {{{L::TaxRate, 0.0, 0.55}, {}}}, 1.10, 1.0, 0.0,
     ""},
    {"fiscal_rule", "Fiscal Rule", 1, 3.0,
     {{{L::DebtRepayment, 0.10, 1.0}, {}}}, 1.15, 1.0, 0.0,
     "cheaper credit, no debt brake"},
    {"civil_service_reform", "Civil Service Reform", 1, 4.0,
     {{{L::AntiCorruption, 0.20, 1.0}, {}}}, 1.30, 0.85, 0.0, ""},
    {"universal_healthcare", "Universal Healthcare", 1, 3.0,
     {{{L::Healthcare, 0.40, 1.0}, {}}}, 1.10, 1.0, 0.0002,
     "wounded heal faster"},
    {"professional_army", "Professional Army", 2, 3.0,
     {{{L::Military, 0.30, 1.0}, {}}}, 1.40, 1.0, 0.0,
     "army upkeep +10%"},
    {"conscription", "Conscription", 2, 2.0, {{{}, {}}}, 1.10, 1.0, -0.0005,
     "bigger army possible"},
    {"forward_basing", "Forward Basing", 2, 3.0,
     {{{L::Military, 0.35, 1.0}, {}}}, 1.15, 1.0, 0.0,
     "power projection +30%"},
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

std::string law_effect_text(const LawDef& law) {
  const auto pct = [](double v) { return std::to_string(std::lround(100.0 * v)) + "%"; };
  const auto lever = [](PolicyLever l) -> std::string {
    switch (l) {
    case PolicyLever::TaxRate: return "tax";
    case PolicyLever::Military: return "military";
    case PolicyLever::AntiCorruption: return "anti-corruption";
    case PolicyLever::Healthcare: return "healthcare";
    case PolicyLever::Energy: return "energy";
    case PolicyLever::Materials: return "materials";
    case PolicyLever::DebtRepayment: return "debt repayment";
    case PolicyLever::None: break;
    }
    return "";
  };
  static constexpr std::array<std::string_view, 3> k_stock{"Industrial depth", "Trust",
                                                          "Doctrine"};
  std::string out(k_stock[law.engine < k_stock.size() ? law.engine : 0]);
  out += " builds " + pct(law.gain_multiplier - 1.0) + " faster";
  if (law.lag_multiplier < 1.0) {
    out += ", all programs " + pct(1.0 - law.lag_multiplier) + " sooner";
  }
  if (!law.effect.empty()) {
    out += ", " + std::string(law.effect);
  }
  for (const auto& band : law.bands) {
    if (band.lever == PolicyLever::None) {
      continue;
    }
    out += ", " + lever(band.lever) +
           (band.min > 0.0 ? " at least " + pct(band.min) : " at most " + pct(band.max));
  }
  if (law.approval_daily_delta != 0.0) {
    out += law.approval_daily_delta > 0.0 ? ", approval up" : ", approval down";
  }
  return out;
}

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

std::string_view ai_law_to_enact(const GovernmentState& gov, const AiLawView& view) noexcept {
  const auto ready = [&](std::string_view id, double reserve) {
    const LawDef* law = find_law(id);
    return law != nullptr && can_enact(gov, *law) == LawError::None &&
           gov.political_capital >= law->political_capital_cost + reserve;
  };
  const bool popular = view.approval >= LawParams::k_ai_law_min_approval;
  const bool solvent = view.risk_premium <= LawParams::k_ai_law_premium_ok;
  if (view.at_war && popular && ready("conscription", 0.0)) {
    return "conscription";
  }
  if ((view.at_war || view.threatened) && solvent && ready("professional_army", 0.0)) {
    return "professional_army";
  }
  if (view.trade_shock >= LawParams::k_ai_law_shock && ready("strategic_reserves_act", 0.0)) {
    return "strategic_reserves_act";
  }
  if (popular && solvent && ready(view.favourite, LawParams::k_ai_law_reserve)) {
    return view.favourite;
  }
  return {};
}

std::string_view ai_law_to_repeal(const GovernmentState& gov, const AiLawView& view) noexcept {
  for (std::size_t i = 0; i < gov.adopted.size(); ++i) {
    const LawDef* law = find_law(gov.adopted[i]);
    if (law == nullptr || i >= gov.days_in_force.size() ||
        gov.days_in_force[i] < LawParams::k_early_repeal_days ||
        can_repeal(gov, *law) != LawError::None) {
      continue;
    }
    const bool broke = view.risk_premium >= LawParams::k_ai_law_premium_bad;
    if (law->id == "conscription" && !view.at_war) {
      return law->id;
    }
    if (law->id == "strategic_reserves_act" &&
        view.trade_shock <= LawParams::k_ai_law_shock_over) {
      return law->id;
    }
    if (law->id == "professional_army" && !view.at_war && !view.threatened && broke) {
      return law->id;
    }
    if (law->id == "universal_healthcare" && broke) {
      return law->id;
    }
  }
  return {};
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
