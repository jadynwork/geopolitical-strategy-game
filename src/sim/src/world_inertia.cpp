// Effort pipelines and national stocks (docs/INERTIA_ARCHITECTURE.md, phase
// P2a). The maths is in inertia.hpp; this file applies it to every seeded
// country once a day, and seeds new games from the statistics pack.
#include "gsg/sim/company_quality.hpp"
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

/// What a country's regions say about its stocks today.
struct RegionReading {
  double unrest{0.0};      ///< mean unrest above protest level and above normal
  double population{0.0};
  double jobless{0.0};     ///< people out of work
  double damaged{0.0};     ///< people living with war damage, weighted by it
  std::size_t regions{0};
  double site_share{0.0};  ///< best world share of oil, gas or minerals
};

/// Takes today's army and military budget as the ones the country starts from.
void set_army_start(CountryState& c, double population) noexcept {
  InertiaState& n = c.inertia;
  n.army_start = population > 0.0 ? std::min(1.0, clamp_low_zero(c.army_strength) *
                                                      EconomyParams::k_personnel_per_strength /
                                                      population)
                                  : 0.0;
  n.army_start_budget = clamp01(c.military_spending);
}

/// One pass over the regions, in region order (deterministic sums).
[[nodiscard]] std::vector<RegionReading> read_regions(const std::vector<CountryState>& countries,
                                                      const std::vector<RegionState>& regions,
                                                      const ForcesState& forces) {
  // The resources the world can't do without; farmland and timber are common.
  constexpr std::array<ResourceKind, 3> k_critical{ResourceKind::Oil, ResourceKind::Gas,
                                                   ResourceKind::Minerals};
  std::unordered_map<std::string_view, std::size_t> index;
  for (std::size_t i = 0; i < countries.size(); ++i) {
    index.emplace(countries[i].id, i);
  }
  std::vector<RegionReading> out(countries.size());
  std::vector<std::array<double, 3>> made(countries.size());
  std::array<double, 3> world{};
  std::array<double, 3> potential{};
  const auto& map = forces.map();
  const bool sites = map && !forces.sites().empty();
  for (const auto& r : regions) {
    const auto it = index.find(r.country);
    if (it == index.end()) {
      continue;
    }
    RegionReading& c = out[it->second];
    ++c.regions;
    const double normal = std::max(EconomyParams::k_protest_unrest_threshold,
                                   clamp01(r.baseline_unrest));
    c.unrest += std::max(0.0, clamp01(r.unrest) - normal);
    const double people = std::max(0.0, r.population);
    c.population += people;
    c.jobless += people * clamp01(r.unemployment);
    c.damaged += people * clamp01(r.war_damage);
    if (!sites) {
      continue;
    }
    const auto* geo = map->find(r.id);
    if (geo == nullptr) {
      continue;
    }
    const auto site = forces.sites().find(r.id);
    for (std::size_t k = 0; k < k_critical.size(); ++k) {
      const auto kind = static_cast<std::size_t>(k_critical[k]);
      const double full = clamp01(geo->deposits[kind]) * region_output_scale(*geo);
      potential[k] += full * k_max_site_level;
      if (site != forces.sites().end() && !r.rebelling) {
        const double now = full * site->second[kind];
        made[it->second][k] += now;
        world[k] += now;
      }
    }
  }
  for (std::size_t i = 0; i < out.size(); ++i) {
    if (out[i].regions > 0) {
      out[i].unrest /= static_cast<double>(out[i].regions);
    }
    for (std::size_t k = 0; k < k_critical.size(); ++k) {
      const double total =
          std::max(world[k], InertiaParams::k_site_world_floor * potential[k]);
      if (total > 0.0) {
        out[i].site_share = std::max(out[i].site_share, made[i][k] / total);
      }
    }
  }
  return out;
}

/// A world resource share on the industrial depth scale of the Indispensable
/// supplier band, so one ratchet can read both.
[[nodiscard]] double as_supplier_depth(double share) noexcept {
  using P = InertiaParams;
  if (share >= P::k_site_share_up) {
    return P::k_indispensable_up;
  }
  return share >= P::k_site_share_down ? P::k_indispensable_down : 0.0;
}

/// A stock's floor: the lower threshold of the highest tier it holds.
[[nodiscard]] double floor_for(std::uint8_t tier, const RatchetBand* bands) noexcept {
  return tier == 0 ? 0.0 : bands[tier - 1].down;
}

} // namespace

std::uint8_t ratchet_tier(const CountryState& c, Ratchet r) noexcept {
  return c.inertia.seeded ? tier_of(c.inertia, r) : 0;
}

bool projects_power(const CountryState& c) noexcept {
  return is_adopted(c.government, "forward_basing") ||
         ratchet_tier(c, Ratchet::CredibleDeterrent) > 0;
}

const CountryState* route_guardian(const WorldState& world, const CountryState& c) noexcept {
  if (projects_power(c)) {
    return &c;
  }
  for (const auto& other : world.countries()) {
    if (projects_power(other) && world.allied(c.id, other.id)) {
      return &other;
    }
  }
  return nullptr;
}

double immediate_diversion(const WorldState& world, const CountryState& c) noexcept {
  double diversion = ratchet_tier(c, Ratchet::SanctionResistant) > 0
                         ? InertiaParams::k_resistant_diversion
                         : IndustryParams::k_immediate_diversion;
  if (is_adopted(c.government, "strategic_reserves_act")) {
    diversion += LawParams::k_reserves_diversion;
  }
  if (route_guardian(world, c) != nullptr) {
    diversion += LawParams::k_corridor_diversion;
  }
  return std::min(1.0, diversion);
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
      (service_running(c, Service::Energy) + service_running(c, Service::Materials) +
       service_running(c, Service::Agriculture) + service_running(c, Service::Infrastructure) +
       service_running(c, Service::Research)) /
      5.0;
  in[static_cast<std::size_t>(Engine::Legitimacy)] =
      (service_running(c, Service::Stability) + service_running(c, Service::Education) +
       service_running(c, Service::Healthcare) + service_running(c, Service::AntiCorruption) +
       service_running(c, Service::Welfare)) /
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
    // D-055: drill isn't war. Peacetime training makes Regulars, but only
    // companies that have fought teach the army anything new.
    double lived = clamp01(co.experience);
    if (co.battles == 0 && company_tier(co) < CompanyTier::Veteran) {
      lived = std::min(lived, InertiaParams::k_default_doctrine);
    }
    v.first += lived * co.troops;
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
  const auto readings = read_regions(countries_, regions_, forces_);
  for (std::size_t ci = 0; ci < count; ++ci) {
    CountryState& country = countries_[ci];
    InertiaState& n = country.inertia;
    InertiaExplain e;
    if (!n.seeded) {
      country.inertia_explain = e;
      continue;
    }
    const double before = inertia_level_factor(n);
    const RegionReading& here = readings[ci];
    e.site_share = here.site_share;
    // Soldiers beyond the starting army are workers the economy goes without.
    // Saves from before D-058 start from the army they hold.
    if (n.army_start < 0.0) {
      set_army_start(country, here.population);
    }
    const double workers = here.population - here.jobless;
    const double extra = clamp_low_zero(country.army_strength) -
                         starting_army(country, here.population);
    n.army_labour = workers > 0.0
                        ? std::min(0.5, std::max(0.0, extra) *
                                            EconomyParams::k_personnel_per_strength / workers)
                        : 0.0;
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
    const double site_bonus = InertiaParams::k_site_depth * here.site_share;
    e.depth_target = std::min(1.0, e.depth_target + site_bonus);
    e.trust_target = stock_target(n.anchor[1], n.effort[leg], n.input_start[leg],
                                  InertiaParams::k_target_slope,
                                  InertiaParams::k_target_slope_down, trust_floor);
    e.doctrine_target = stock_target(n.anchor[2], n.effort[mil], n.input_start[mil],
                                     InertiaParams::k_target_slope,
                                     InertiaParams::k_target_slope_down, doctrine_floor);
    const double trained_target = e.doctrine_target;
    if (const auto v = veterans.find(country.id); v != veterans.end() && v->second.second > 0.0) {
      e.doctrine_target = std::max(e.doctrine_target, v->second.first / v->second.second);
    }
    const auto note = [&](std::size_t engine, StockCause cause, double amount) {
      e.causes[engine][static_cast<std::size_t>(cause)] += amount;
    };
    // Moves a stock toward its target and records why: programs at their
    // plain rate, then what laws, spare workers and overload add or take.
    // `special` is how much of the target comes from `special_cause`.
    const auto approach = [&](std::size_t engine, double& stock, double target, double rate,
                              double law, double labour, double special,
                              StockCause special_cause) {
      const double was = stock;
      stock = stock_approach(stock, target, rate * law * labour * build,
                             InertiaParams::k_rate_down, dt_years);
      const double moved = stock - was;
      if (moved < 0.0) {
        note(engine, StockCause::Fading, moved);
      } else if (moved > 0.0) {
        const double speed = law * labour * e.efficiency;
        const double plain = speed > 0.0 ? moved / speed : 0.0;
        const double part = std::clamp(special / std::max(1e-12, target - was), 0.0, 1.0);
        note(engine, special_cause, plain * part);
        note(engine, StockCause::Programs, plain * (1.0 - part));
        note(engine, StockCause::Laws, plain * (law - 1.0));
        note(engine, StockCause::Labour, plain * law * (labour - 1.0));
        note(engine, StockCause::Overload, plain * law * labour * (e.efficiency - 1.0));
      }
    };
    const double slack =
        country.macro.calibrated()
            ? std::clamp(-InertiaParams::k_labour_slack * country.macro.output_gap,
                         -InertiaParams::k_labour_slack_range, InertiaParams::k_labour_slack_range)
            : 0.0;
    approach(eco, n.industrial_depth, e.depth_target, InertiaParams::k_rate_up_industrial_depth,
             laws.gain[eco], 1.0 + slack, site_bonus, StockCause::Sites);
    approach(leg, n.institutional_trust, e.trust_target, InertiaParams::k_rate_up_trust,
             laws.gain[leg], 1.0, 0.0, StockCause::Programs);
    // Trouble wears a stock down whatever is spent on it, ratchet floor or
    // not (D-048).
    const auto wear_down = [&](std::size_t engine, double& stock, StockCause cause, double rate) {
      if (rate > 0.0 && stock > 0.0) {
        const double lost = std::min(stock, stock * rate * dt_years);
        stock -= lost;
        note(engine, cause, -lost);
      }
    };
    wear_down(leg, n.institutional_trust, StockCause::Unrest,
              InertiaParams::k_wear_trust_unrest * here.unrest);
    wear_down(leg, n.institutional_trust, StockCause::WarExhaustion,
              InertiaParams::k_wear_trust_exhaustion * n.war_exhaustion);
    wear_down(leg, n.institutional_trust, StockCause::HarshPolicy,
              InertiaParams::k_wear_trust_harsh *
                  (std::max(0.0, country.tax_rate - EconomyParams::k_harsh_tax_rate) +
                   std::max(0.0, EconomyParams::k_harsh_spending_level - country.spending_level) +
                   tax_shock(country) + service_cut(country)));
    wear_down(eco, n.industrial_depth, StockCause::WarDamage,
              here.population > 0.0
                  ? InertiaParams::k_wear_depth_damage * here.damaged / here.population
                  : 0.0);
    wear_down(eco, n.industrial_depth, StockCause::BlockedTrade,
              InertiaParams::k_wear_depth_blocked * country.industry_explain.missing);
    // Blind spots (P2e): over capacity, the engines nobody pushes wear down.
    if (e.load > e.capacity && e.capacity > 0.0) {
      const double wear = InertiaParams::k_overload_decay * (e.load / e.capacity - 1.0) * dt_years;
      const auto neglect = [&](std::size_t engine, double& stock, double floor) {
        if (e.input[engine] <= n.input_start[engine] && stock > floor) {
          const double was = stock;
          stock = std::max(floor, stock - wear * (stock - floor));
          note(engine, StockCause::Neglect, stock - was);
        }
      };
      neglect(eco, n.industrial_depth, depth_floor);
      neglect(leg, n.institutional_trust, trust_floor);
      neglect(mil, n.doctrine, doctrine_floor);
    }
    if (country.government.pending_trust_hit > 0.0) {
      // An early repeal (laws.hpp): broken commitments cost trust at once.
      const double was = n.institutional_trust;
      n.institutional_trust = clamp01(n.institutional_trust - country.government.pending_trust_hit);
      note(leg, StockCause::BrokenLaw, n.institutional_trust - was);
      country.government.pending_trust_hit = 0.0;
    }
    approach(mil, n.doctrine, e.doctrine_target, InertiaParams::k_rate_up_doctrine,
             laws.gain[mil], 1.0, e.doctrine_target - trained_target, StockCause::Veterans);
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
    // Indispensable by industry, or by the oil, gas or minerals the world
    // buys from it: whichever stands further along its band.
    step_ratchet(Ratchet::IndispensableSupplier,
                 std::max(n.industrial_depth, as_supplier_depth(here.site_share)),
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
  std::unordered_map<std::string, double> people;
  for (const auto& region : regions_) {
    people[region.country] += clamp_low_zero(region.population);
  }
  for (auto& country : countries_) {
    if (!country.seceded_from.empty()) {
      continue;
    }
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
    set_army_start(country, find(people, country.id));
    country.inertia_explain = InertiaExplain{};
    country.government.political_capital = LawParams::k_starting_capital;
  }
}

} // namespace gsg
