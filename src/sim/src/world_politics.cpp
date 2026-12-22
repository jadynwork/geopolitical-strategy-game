#include "gsg/sim/politics.hpp"

#include "gsg/sim/laws.hpp"
#include "gsg/sim/world_state.hpp"

#include <algorithm>

namespace gsg {

namespace {

double clamp01(double v) noexcept { return v < 0.0 ? 0.0 : (v > 1.0 ? 1.0 : v); }

struct RegionMeans {
  double unemployment{0.0};
  double unrest{0.0};
};

RegionMeans region_means(const WorldState& world, std::string_view country) {
  RegionMeans m;
  double pop = 0.0;
  for (const auto& r : world.regions()) {
    if (r.country != country) continue;
    const double p = r.population > 0.0 ? r.population : 0.0;
    m.unemployment += p * r.unemployment;
    m.unrest += p * r.unrest;
    pop += p;
  }
  if (pop > 0.0) {
    m.unemployment /= pop;
    m.unrest /= pop;
  }
  return m;
}

int laws_in_force(const CountryState& c, std::initializer_list<std::string_view> ids) {
  int n = 0;
  for (const auto id : ids) n += is_adopted(c.government, id) ? 1 : 0;
  return n;
}

double target_with(const WorldState& world, const CountryState& c, Faction f, const RegionMeans& m) {
  using P = PoliticsParams;
  double t = 0.5;
  // Joblessness counts above the natural rate (the default before the macro
  // model calibrates).
  const double natural = c.macro.natural_unemployment > 0.0 ? c.macro.natural_unemployment
                                                            : EconomyParams::k_default_unemployment;
  switch (f) {
  case Faction::Business:
    t += P::k_business_tax * (EconomyParams::k_default_tax_rate - c.tax_rate) +
         P::k_business_gap * c.macro.output_gap -
         P::k_business_inflation * std::max(0.0, c.inflation - 0.03) +
         P::k_business_law * laws_in_force(c, {"industrial_policy_act", "export_promotion", "fiscal_rule"});
    break;
  case Faction::Labour:
    t += P::k_labour_welfare * (c.welfare_spending - EconomyParams::k_default_welfare_spending) +
         P::k_labour_health * (c.healthcare_investment - EconomyParams::k_default_healthcare_investment) -
         P::k_labour_jobless * std::max(0.0, m.unemployment - natural) -
         P::k_labour_food * std::max(0.0, c.domestic_food_price - 1.0);
    break;
  case Faction::Security:
    t += P::k_security_military * (c.military_spending - EconomyParams::k_default_military_spending) +
         P::k_security_policing * (c.policing_spending - EconomyParams::k_default_policing_spending) -
         P::k_security_exhaustion * c.inertia.war_exhaustion +
         P::k_security_law * laws_in_force(c, {"professional_army", "conscription", "forward_basing"});
    break;
  case Faction::Rural:
    t += P::k_rural_agriculture * (c.agriculture_spending - EconomyParams::k_default_agriculture_spending) -
         P::k_rural_food * std::max(0.0, c.domestic_food_price - 1.0) -
         P::k_rural_energy * std::max(0.0, c.domestic_energy_price - 1.0) -
         P::k_rural_unrest * m.unrest;
    break;
  case Faction::Count:
    break;
  }
  (void)world;
  return std::clamp(t, P::k_target_min, 1.0 - P::k_target_min);
}

} // namespace

std::string_view regime_name(Regime regime) noexcept {
  switch (regime) {
  case Regime::Democracy: return "Democracy";
  case Regime::Hybrid: return "Hybrid regime";
  case Regime::Autocracy: return "Autocracy";
  case Regime::Count: break;
  }
  return "Hybrid regime";
}

std::string_view faction_name(Faction faction) noexcept {
  switch (faction) {
  case Faction::Business: return "Business";
  case Faction::Labour: return "Labour";
  case Faction::Security: return "Security";
  case Faction::Rural: return "Rural";
  case Faction::Count: break;
  }
  return "";
}

Regime regime_from_government(std::optional<data::GovernmentType> type) noexcept {
  if (!type) return Regime::Hybrid;
  switch (*type) {
  case data::GovernmentType::presidential_republic:
  case data::GovernmentType::parliamentary_republic:
  case data::GovernmentType::constitutional_monarchy:
    return Regime::Democracy;
  case data::GovernmentType::absolute_monarchy:
  case data::GovernmentType::one_party_state:
    return Regime::Autocracy;
  }
  return Regime::Hybrid;
}

Regime regime_for_country(const data::Country& country) noexcept {
  if (country.regime) {
    switch (*country.regime) {
    case data::RegimeType::democracy: return Regime::Democracy;
    case data::RegimeType::hybrid: return Regime::Hybrid;
    case data::RegimeType::autocracy: return Regime::Autocracy;
    }
  }
  return regime_from_government(country.government);
}

double elite_support(const PoliticsState& p) noexcept {
  const auto r = static_cast<std::size_t>(p.regime);
  const auto& w = PoliticsParams::k_influence[r < k_regime_count ? r : 1];
  double s = 0.0;
  for (std::size_t f = 0; f < k_faction_count; ++f) s += w[f] * clamp01(p.support[f]);
  return s;
}

double faction_target(const WorldState& world, const CountryState& country, Faction faction) {
  return target_with(world, country, faction, region_means(world, country.id));
}

void apply_politics_day(WorldState& world) {
  constexpr double dt = 1.0 / 365.0;
  for (auto& c : world.countries()) {
    if (!c.politics.seeded) continue;
    const RegionMeans m = region_means(world, c.id);
    for (std::size_t f = 0; f < k_faction_count; ++f) {
      const double t = target_with(world, c, static_cast<Faction>(f), m);
      auto& s = c.politics.support[f];
      s = clamp01(s + (t - s) * std::min(1.0, PoliticsParams::k_support_rate * dt));
    }
    const auto r = static_cast<std::size_t>(c.politics.regime);
    const double pull = PoliticsParams::k_approval_pull[r < k_regime_count ? r : 1];
    if (pull > 0.0) {
      c.approval = clamp01(c.approval + (elite_support(c.politics) - c.approval) * pull * dt);
    }
  }
}

} // namespace gsg
