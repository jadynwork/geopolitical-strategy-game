// Effort pipelines and national stocks (docs/INERTIA_ARCHITECTURE.md, phase
// P2a). The maths is in inertia.hpp; this file applies it to every seeded
// country once a day, and seeds new games from the statistics pack.
#include "gsg/sim/inertia.hpp"
#include "gsg/sim/assessment.hpp"
#include "gsg/sim/world_state.hpp"
#include "world_state_detail.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <unordered_map>
#include <vector>

namespace gsg {
using namespace detail;

std::array<double, 7> inertia_start_sliders(const CountryState& c) noexcept {
  return {clamp01(c.infrastructure_investment), clamp01(c.education_investment),
          clamp01(c.healthcare_investment),     clamp01(c.research_spending),
          clamp01(c.agriculture_spending),      clamp01(c.energy_spending),
          clamp01(c.materials_spending)};
}

namespace {

constexpr std::array<RatchetBand, 1> k_bands_resistant{
    {{InertiaParams::k_sanction_resistant_up, InertiaParams::k_sanction_resistant_down}}};
constexpr std::array<RatchetBand, 1> k_bands_indispensable{
    {{InertiaParams::k_indispensable_up, InertiaParams::k_indispensable_down}}};
constexpr std::array<RatchetBand, 1> k_bands_trusted{
    {{InertiaParams::k_trusted_borrower_up, InertiaParams::k_trusted_borrower_down}}};
constexpr std::array<RatchetBand, 1> k_bands_durable{
    {{InertiaParams::k_durable_institutions_up, InertiaParams::k_durable_institutions_down}}};
constexpr std::array<RatchetBand, 2> k_bands_veteran{
    {{InertiaParams::k_veteran_doctrine_up_1, InertiaParams::k_veteran_doctrine_down_1},
     {InertiaParams::k_veteran_doctrine_up_2, InertiaParams::k_veteran_doctrine_down_2}}};

[[nodiscard]] std::uint8_t tier_of(const InertiaState& n, Ratchet r) noexcept {
  return n.ratchet_tier[static_cast<std::size_t>(r)];
}

/// A stock's floor: the lower threshold of the highest tier it holds.
[[nodiscard]] double floor_for(std::uint8_t tier, const RatchetBand* bands) noexcept {
  return tier == 0 ? 0.0 : bands[tier - 1].down;
}

} // namespace

std::uint8_t ratchet_tier(const CountryState& c, Ratchet r) noexcept {
  return c.inertia.seeded ? tier_of(c.inertia, r) : 0;
}

double immediate_diversion(const CountryState& c) noexcept {
  double diversion = ratchet_tier(c, Ratchet::SanctionResistant) > 0
                         ? InertiaParams::k_resistant_diversion
                         : IndustryParams::k_immediate_diversion;
  if (is_adopted(c.government, "strategic_reserves_act")) {
    diversion = std::min(1.0, diversion + LawParams::k_reserves_diversion);
  }
  return diversion;
}

std::string milestone_text(const WorldState& world, const MilestoneEvent& e) {
  const auto* c = world.find_country(e.country);
  const std::string name = c ? c->name : e.country;
  if (e.up) {
    switch (e.ratchet) {
    case Ratchet::SanctionResistant: return name + " built a sanction-resistant economy";
    case Ratchet::IndispensableSupplier: return name + " became an indispensable supplier";
    case Ratchet::TrustedBorrower: return name + " became a trusted borrower";
    case Ratchet::DurableInstitutions: return name + " built durable institutions";
    case Ratchet::VeteranDoctrine:
      return name + (e.tier >= 2 ? " reached elite veteran doctrine" : " gained veteran doctrine");
    case Ratchet::CredibleDeterrent: return name + " built a credible deterrent";
    case Ratchet::Count: break;
    }
    return name + " crossed a milestone";
  }
  switch (e.ratchet) {
  case Ratchet::SanctionResistant: return name + " lost its sanction-resistant economy";
  case Ratchet::IndispensableSupplier: return name + " is no longer an indispensable supplier";
  case Ratchet::TrustedBorrower: return name + " is no longer a trusted borrower";
  case Ratchet::DurableInstitutions: return name + " lost its durable institutions";
  case Ratchet::VeteranDoctrine:
    return name + (e.tier >= 1 ? " fell back to veteran doctrine" : " lost its veteran doctrine");
  case Ratchet::CredibleDeterrent: return name + " lost its credible deterrent";
  case Ratchet::Count: break;
  }
  return name + " fell back below a milestone";
}

double veteran_experience_floor(const CountryState& c) noexcept {
  switch (ratchet_tier(c, Ratchet::VeteranDoctrine)) {
  case 0: return 0.0;
  case 1: return InertiaParams::k_veteran_floor_1;
  default: return InertiaParams::k_veteran_floor_2;
  }
}

EngineArray inertia_engine_inputs(const CountryState& c) noexcept {
  EngineArray in{};
  in[static_cast<std::size_t>(Engine::Economy)] =
      (clamp01(c.energy_spending) + clamp01(c.materials_spending) +
       clamp01(c.agriculture_spending) + clamp01(c.infrastructure_investment) +
       clamp01(c.research_spending)) /
      5.0;
  in[static_cast<std::size_t>(Engine::Legitimacy)] =
      (clamp01(c.stability_spending) + clamp01(c.education_investment) +
       clamp01(c.healthcare_investment) + clamp01(c.anti_corruption_spending) +
       clamp01(c.welfare_spending)) /
      5.0;
  in[static_cast<std::size_t>(Engine::Military)] = clamp01(c.military_spending);
  return in;
}

void WorldState::apply_inertia_day() noexcept {
  constexpr double dt_days = 1.0;
  constexpr double dt_years = dt_days / InertiaParams::k_days_per_year;
  const std::size_t count = countries_.size();
  // Who is at war with anyone today.
  std::vector<char> at_war_any(count, 0);
  if (count >= 2 && wars_.size() == count * (count - 1) / 2) {
    for (std::size_t i = 0; i < count; ++i) {
      for (std::size_t j = i + 1; j < count; ++j) {
        if (wars_[pair_index(i, j, count)] != 0) {
          at_war_any[i] = 1;
          at_war_any[j] = 1;
        }
      }
    }
  }
  // Veteran experience of each army, troop-weighted (P2d: doctrine follows
  // the companies' experience, a mean, so a small army of veterans counts as
  // much as a large one).
  std::unordered_map<std::string, std::pair<double, double>> veterans;
  for (const auto& co : forces_.companies()) {
    if (co.troops <= 0) {
      continue;
    }
    auto& v = veterans[co.owner];
    v.first += clamp01(co.experience) * co.troops;
    v.second += co.troops;
  }
  // Credible deterrent (P2e): deterrence above the world's median.
  std::vector<double> deterrence;
  deterrence.reserve(count);
  for (const auto& c : countries_) {
    deterrence.push_back(military_deterrence(c));
  }
  double median_deterrence = 0.0;
  if (!deterrence.empty()) {
    auto sorted = deterrence;
    std::nth_element(sorted.begin(), sorted.begin() + static_cast<std::ptrdiff_t>(sorted.size() / 2),
                     sorted.end());
    median_deterrence = sorted[sorted.size() / 2];
  }
  const std::uint64_t today = forces_.day();
  for (std::size_t ci = 0; ci < count; ++ci) {
    CountryState& country = countries_[ci];
    InertiaState& n = country.inertia;
    InertiaExplain e;
    if (!n.seeded) {
      country.inertia_explain = e;
      continue;
    }
    const double before = inertia_level_factor(n);
    const LawTotals laws = law_totals(country.government);
    e.input = inertia_engine_inputs(country);
    // Shared bandwidth (P2e): effort above the start, with a big country's
    // friction, against what mass and trust can carry.
    for (std::size_t k = 0; k < k_engine_count; ++k) {
      e.load += std::max(0.0, e.input[k] - n.input_start[k]);
    }
    e.load *= 1.0 + InertiaParams::k_friction_mass * n.mass;
    e.capacity = bandwidth_capacity(n.mass, n.institutional_trust);
    e.efficiency = bandwidth_efficiency(e.load, e.capacity);
    if (e.load > e.capacity) {
      add_political_capital(country.government,
                            -InertiaParams::k_capital_overload * (e.load - e.capacity),
                            LawParams::k_capital_cap);
    }
    const double agility =
        InertiaParams::k_agility_base - InertiaParams::k_agility_slope * n.mass;
    const double build = e.efficiency * agility;
    for (std::size_t k = 0; k < k_engine_count; ++k) {
      n.effort[k] = pipeline_step(n.effort[k], e.input[k], dt_days,
                                  build_lag_days(static_cast<Engine>(k), n.mass) * laws.lag);
    }
    const auto eco = static_cast<std::size_t>(Engine::Economy);
    const auto leg = static_cast<std::size_t>(Engine::Legitimacy);
    const auto mil = static_cast<std::size_t>(Engine::Military);
    // A crossed ratchet raises the stock's floor (P2e).
    const double depth_floor =
        floor_for(tier_of(n, Ratchet::SanctionResistant), k_bands_resistant.data());
    const double trust_floor = std::max(
        floor_for(tier_of(n, Ratchet::TrustedBorrower), k_bands_trusted.data()),
        floor_for(tier_of(n, Ratchet::DurableInstitutions), k_bands_durable.data()));
    const double doctrine_floor =
        floor_for(tier_of(n, Ratchet::VeteranDoctrine), k_bands_veteran.data());
    e.depth_target = stock_target(n.anchor[0], n.effort[eco], n.input_start[eco],
                                  InertiaParams::k_target_slope,
                                  InertiaParams::k_target_slope_down, depth_floor);
    e.trust_target = stock_target(n.anchor[1], n.effort[leg], n.input_start[leg],
                                  InertiaParams::k_target_slope,
                                  InertiaParams::k_target_slope_down, trust_floor);
    e.doctrine_target = stock_target(n.anchor[2], n.effort[mil], n.input_start[mil],
                                     InertiaParams::k_target_slope,
                                     InertiaParams::k_target_slope_down, doctrine_floor);
    if (const auto v = veterans.find(country.id); v != veterans.end() && v->second.second > 0.0) {
      e.doctrine_target = std::max(e.doctrine_target, v->second.first / v->second.second);
    }
    n.industrial_depth = stock_approach(
        n.industrial_depth, e.depth_target,
        InertiaParams::k_rate_up_industrial_depth * laws.gain[eco] * build,
        InertiaParams::k_rate_down,
        dt_years);
    n.institutional_trust = stock_approach(
        n.institutional_trust, e.trust_target,
        InertiaParams::k_rate_up_trust * laws.gain[leg] * build, InertiaParams::k_rate_down,
        dt_years);
    // Blind spots (P2e): over capacity, the engines nobody pushes wear down.
    if (e.load > e.capacity && e.capacity > 0.0) {
      const double wear = InertiaParams::k_overload_decay * (e.load / e.capacity - 1.0) * dt_years;
      const auto neglect = [&](std::size_t engine, double& stock, double floor) {
        if (e.input[engine] <= n.input_start[engine] && stock > floor) {
          stock = std::max(floor, stock - wear * (stock - floor));
        }
      };
      neglect(eco, n.industrial_depth, depth_floor);
      neglect(leg, n.institutional_trust, trust_floor);
      neglect(mil, n.doctrine, doctrine_floor);
    }
    if (country.government.pending_trust_hit > 0.0) {
      // An early repeal (laws.hpp): broken commitments cost trust at once.
      n.institutional_trust = clamp01(n.institutional_trust - country.government.pending_trust_hit);
      country.government.pending_trust_hit = 0.0;
    }
    n.doctrine = stock_approach(n.doctrine, e.doctrine_target,
                                InertiaParams::k_rate_up_doctrine * laws.gain[mil] * build,
                                InertiaParams::k_rate_down, dt_years);
    if (at_war_any[ci] != 0) {
      // War weariness (P2d); trust absorbs some of it.
      n.war_exhaustion = clamp01(n.war_exhaustion + ForcesParams::k_exhaustion_per_war_day *
                                                        (1.0 - 0.5 * n.institutional_trust));
    } else {
      n.war_exhaustion = clamp01(n.war_exhaustion *
                                 (1.0 - InertiaParams::k_decay_war_exhaustion * dt_years));
    }
    if (n.war_exhaustion > 0.0) {
      country.approval =
          clamp01(country.approval - InertiaParams::k_exhaustion_approval * n.war_exhaustion);
    }
    // Structural ratchets (P2e): up at a threshold, down only well below it.
    const auto step_ratchet = [&](Ratchet r, double value, const RatchetBand* bands,
                                  std::size_t band_count) {
      auto& tier = n.ratchet_tier[static_cast<std::size_t>(r)];
      const std::uint8_t next = ratchet_step(tier, value, bands, band_count);
      if (next != tier) {
        milestones_.push_back({today, country.id, r, next, next > tier});
        if (milestones_.size() > k_milestone_keep) {
          milestones_.erase(milestones_.begin());
        }
        tier = next;
        n.ratchet_day[static_cast<std::size_t>(r)] = today;
      }
    };
    step_ratchet(Ratchet::SanctionResistant, n.industrial_depth, k_bands_resistant.data(),
                 k_bands_resistant.size());
    step_ratchet(Ratchet::IndispensableSupplier, n.industrial_depth,
                 k_bands_indispensable.data(), k_bands_indispensable.size());
    step_ratchet(Ratchet::TrustedBorrower, n.institutional_trust, k_bands_trusted.data(),
                 k_bands_trusted.size());
    step_ratchet(Ratchet::DurableInstitutions, n.institutional_trust, k_bands_durable.data(),
                 k_bands_durable.size());
    step_ratchet(Ratchet::VeteranDoctrine, n.doctrine, k_bands_veteran.data(),
                 k_bands_veteran.size());
    {
      // Credible deterrent: veteran doctrine and deterrence above the median.
      auto& tier = n.ratchet_tier[static_cast<std::size_t>(Ratchet::CredibleDeterrent)];
      const bool holds = tier_of(n, Ratchet::VeteranDoctrine) >= 1 &&
                         deterrence[ci] > median_deterrence;
      const std::uint8_t next = holds ? 1 : 0;
      if (next != tier) {
        milestones_.push_back({today, country.id, Ratchet::CredibleDeterrent, next, next > tier});
        if (milestones_.size() > k_milestone_keep) {
          milestones_.erase(milestones_.begin());
        }
        tier = next;
        n.ratchet_day[static_cast<std::size_t>(Ratchet::CredibleDeterrent)] = today;
      }
    }
    // A veteran army does not forget how to be ready (P2e).
    if (tier_of(n, Ratchet::VeteranDoctrine) >= 1) {
      country.readiness =
          std::max(clamp01(country.readiness), InertiaParams::k_readiness_doctrine * n.doctrine);
    }
    // Gravity's one-year average (P2f); a save from before P2f starts it here.
    {
      const double g = national_gravity(n);
      if (!(n.gravity_slow > 0.0)) {
        n.gravity_slow = g;
        if (!(n.gravity_start > 0.0)) {
          n.gravity_start = g;
        }
      } else {
        n.gravity_slow += (g - n.gravity_slow) * dt_days / AssessmentParams::k_gravity_slow_days;
      }
    }
    e.level_factor = inertia_level_factor(n);
    e.level_change = before > 0.0 ? e.level_factor / before - 1.0 : 0.0;
    country.inertia_explain = e;
  }
  // Rebuilding war damage with the region's Materials (P2d): faster with a
  // higher Materials slider, slower or stalled when the stock runs short.
  for (auto& r : regions_) {
    if (!(r.war_damage > 0.0)) {
      continue;
    }
    const CountryState* owner = find_country(r.country);
    const double slider = owner ? clamp01(owner->materials_spending) : 0.0;
    double repair = std::min(r.war_damage, ForcesParams::k_repair_per_day * (0.5 + slider));
    const double cost = repair * ForcesParams::k_repair_materials;
    if (cost > r.materials) {
      repair = r.materials > 0.0 ? r.materials / ForcesParams::k_repair_materials : 0.0;
    }
    if (!(repair > 0.0)) {
      continue;
    }
    r.materials = std::max(0.0, r.materials - repair * ForcesParams::k_repair_materials);
    r.war_damage = clamp01(r.war_damage - repair);
    const double back = ForcesParams::k_war_damage_output * repair;
    r.gdp = back < 1.0 ? r.gdp / (1.0 - back) : r.gdp;
  }
}

void WorldState::seed_inertia(const std::vector<data::StatRow>& rows) {
  std::unordered_map<std::string, double> gdp_usd;
  std::unordered_map<std::string, double> manufacturing;
  std::unordered_map<std::string, double> capital_formation;
  for (const auto& row : rows) {
    if (!row.value.has_value() || row.status == data::StatStatus::Missing ||
        row.status == data::StatStatus::Unknown || !std::isfinite(*row.value) ||
        *row.value < 0.0) {
      continue;
    }
    if (row.indicator == "gdp_usd") {
      gdp_usd[row.iso3] = *row.value;
    } else if (row.indicator == "gdp_usd_imf" && gdp_usd.find(row.iso3) == gdp_usd.end()) {
      gdp_usd[row.iso3] = *row.value;
    } else if (row.indicator == "manufacturing_va_pct_gdp") {
      manufacturing[row.iso3] = *row.value;
    } else if (row.indicator == "gross_capital_formation_pct_gdp") {
      capital_formation[row.iso3] = *row.value;
    }
  }
  const auto find = [](const std::unordered_map<std::string, double>& m, const std::string& id) {
    const auto it = m.find(id);
    return it == m.end() ? -1.0 : it->second;
  };
  const auto bounded = [](double v) {
    return std::clamp(v, InertiaParams::k_seed_stock_min, InertiaParams::k_seed_stock_max);
  };
  for (auto& country : countries_) {
    InertiaState n;
    n.seeded = true;
    n.mass = mass_from_gdp_usd(find(gdp_usd, country.id));
    const double manu = find(manufacturing, country.id);
    const double capital = find(capital_formation, country.id);
    if (manu >= 0.0 || capital >= 0.0) {
      n.industrial_depth = bounded(
          ((manu >= 0.0 ? manu : 0.0) +
           InertiaParams::k_seed_capital_formation_share * (capital >= 0.0 ? capital : 0.0)) /
          InertiaParams::k_seed_depth_divisor);
    } else {
      n.industrial_depth = InertiaParams::k_seed_depth_default;
    }
    // No sourced governance index exists in the pack: trust starts from the
    // roster's approval and corruption.
    n.institutional_trust =
        bounded(0.5 * clamp01(country.approval) + 0.5 * (1.0 - clamp01(country.corruption)));
    n.doctrine = InertiaParams::k_default_doctrine;
    n.war_exhaustion = 0.0;
    n.input_start = inertia_engine_inputs(country);
    n.start_sliders = inertia_start_sliders(country);
    n.effort = n.input_start;
    n.anchor = {n.industrial_depth, n.institutional_trust, n.doctrine};
    // A country that already stands above a threshold starts with that tier,
    // quietly: a ratchet crossing is news only when it happens in play.
    const auto seed_tier = [&](Ratchet r, double value, const RatchetBand* bands,
                               std::size_t band_count) {
      std::uint8_t tier = 0;
      for (std::size_t k = 0; k < band_count; ++k) {
        tier = ratchet_step(tier, value, bands, band_count);
      }
      n.ratchet_tier[static_cast<std::size_t>(r)] = tier;
    };
    seed_tier(Ratchet::SanctionResistant, n.industrial_depth, k_bands_resistant.data(),
              k_bands_resistant.size());
    seed_tier(Ratchet::IndispensableSupplier, n.industrial_depth, k_bands_indispensable.data(),
              k_bands_indispensable.size());
    seed_tier(Ratchet::TrustedBorrower, n.institutional_trust, k_bands_trusted.data(),
              k_bands_trusted.size());
    seed_tier(Ratchet::DurableInstitutions, n.institutional_trust, k_bands_durable.data(),
              k_bands_durable.size());
    seed_tier(Ratchet::VeteranDoctrine, n.doctrine, k_bands_veteran.data(),
              k_bands_veteran.size());
    n.gravity_slow = national_gravity(n);
    n.gravity_start = n.gravity_slow;
    country.inertia = n;
    country.inertia_explain = InertiaExplain{};
    country.government.political_capital = LawParams::k_starting_capital;
  }
}

} // namespace gsg
