#include "gsg/sim/laws.hpp"

#include <algorithm>
#include <array>

namespace gsg {

namespace {

// PLACEHOLDER values. Only the mechanism is meant to be right here.
constexpr std::array<LawDef, 3> k_placeholder_laws{{
    {"universal_healthcare", "Universal healthcare", 3.0,
     {.tax_rate_delta = 0.01, .social_spending_delta = 0.02,
      .security_spending_delta = 0.0, .approval_daily_delta = 0.0}},
    {"defence_pact_reform", "Defence pact reform", 2.0,
     {.tax_rate_delta = 0.0, .social_spending_delta = 0.0,
      .security_spending_delta = 0.02, .approval_daily_delta = -0.0005}},
    {"public_sector_austerity", "Public sector austerity", 1.0,
     {.tax_rate_delta = -0.01, .social_spending_delta = -0.02,
      .security_spending_delta = 0.0, .approval_daily_delta = -0.001}},
}};

}  // namespace

std::span<const LawDef> placeholder_laws() noexcept {
  return k_placeholder_laws;
}

const LawDef* find_law(std::string_view id) noexcept {
  for (const auto& law : k_placeholder_laws) {
    if (law.id == id) {
      return &law;
    }
  }
  return nullptr;
}

bool is_adopted(const GovernmentState& gov, std::string_view id) noexcept {
  return std::find(gov.adopted.begin(), gov.adopted.end(), id) !=
         gov.adopted.end();
}

bool can_adopt(const GovernmentState& gov, const LawDef& law) noexcept {
  return !is_adopted(gov, law.id) &&
         gov.political_capital >= law.political_capital_cost;
}

bool adopt_law(GovernmentState& gov, const LawDef& law) {
  if (!can_adopt(gov, law)) {
    return false;
  }
  gov.political_capital -= law.political_capital_cost;
  gov.adopted.emplace_back(law.id);
  return true;
}

bool repeal_law(GovernmentState& gov, std::string_view id) {
  const auto it = std::find(gov.adopted.begin(), gov.adopted.end(), id);
  if (it == gov.adopted.end()) {
    return false;
  }
  gov.adopted.erase(it);
  return true;
}

void add_political_capital(GovernmentState& gov, double amount, double cap) {
  gov.political_capital = std::clamp(gov.political_capital + amount, 0.0, cap);
}

LawEffects total_effects(const GovernmentState& gov) noexcept {
  LawEffects sum{};
  for (const auto& id : gov.adopted) {
    const LawDef* law = find_law(id);
    if (!law) {
      continue;
    }
    sum.tax_rate_delta += law->effects.tax_rate_delta;
    sum.social_spending_delta += law->effects.social_spending_delta;
    sum.security_spending_delta += law->effects.security_spending_delta;
    sum.approval_daily_delta += law->effects.approval_daily_delta;
  }
  return sum;
}

}  // namespace gsg
