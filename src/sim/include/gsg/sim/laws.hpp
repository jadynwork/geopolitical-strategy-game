#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gsg {

/// Daily changes a law makes to the player's levers. Rates are fractions and
/// are added to the matching slider while the law is in force.
/// PLACEHOLDER: the numbers below are for mechanism tests, not balance.
struct LawEffects {
  double tax_rate_delta{0.0};
  double social_spending_delta{0.0};
  double security_spending_delta{0.0};
  /// Approval change per day while the law is in force.
  double approval_daily_delta{0.0};
};

/// A law in the catalogue. Adopting it costs political capital up front.
struct LawDef {
  std::string_view id;
  std::string_view name;
  double political_capital_cost{0.0};
  LawEffects effects{};
};

/// A country's government state for laws. Saved on CountryState from format
/// v51 (docs/INERTIA_ARCHITECTURE.md, section 2.6). The daily simulation does
/// not regenerate capital or run cooldowns yet: that is RFC phase P2c.
struct GovernmentState {
  double political_capital{0.0};
  std::vector<std::string> adopted;
  /// Days left before the next enactment or repeal is allowed.
  std::uint32_t cooldown_days{0};

  [[nodiscard]] friend bool operator==(const GovernmentState&, const GovernmentState&) = default;
};

/// PLACEHOLDER catalogue for mechanism work. Replace with the agreed laws.
[[nodiscard]] std::span<const LawDef> placeholder_laws() noexcept;

/// Returns the catalogue entry for `id`, or nullptr if there is none.
[[nodiscard]] const LawDef* find_law(std::string_view id) noexcept;

[[nodiscard]] bool is_adopted(const GovernmentState& gov,
                              std::string_view id) noexcept;

/// True when the law is not adopted yet and the capital covers its cost.
[[nodiscard]] bool can_adopt(const GovernmentState& gov,
                             const LawDef& law) noexcept;

/// Adopts the law and spends its capital. Returns false and changes nothing
/// if it cannot be adopted.
[[nodiscard]] bool adopt_law(GovernmentState& gov, const LawDef& law);

/// Repeals an adopted law. Returns false if it is not adopted. Capital is not
/// refunded.
[[nodiscard]] bool repeal_law(GovernmentState& gov, std::string_view id);

/// Adds capital, clamped to [0, cap]. Regeneration rules are left to the caller.
void add_political_capital(GovernmentState& gov, double amount, double cap);

/// Sum of the effects of every adopted law. Unknown ids contribute nothing.
[[nodiscard]] LawEffects total_effects(const GovernmentState& gov) noexcept;

}  // namespace gsg
