#include "gsg/sim/politics.hpp"

#include "gsg/sim/laws.hpp"
#include "gsg/sim/world_state.hpp"
#include "world_state_detail.hpp"

#include <algorithm>
#include <unordered_map>
#include <vector>
#include <cmath>
#include <cstdio>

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

std::uint32_t days_of(double v) noexcept { return v <= 0.0 ? 0u : static_cast<std::uint32_t>(v); }

/// Deterministic [0, 1) from a country and a day, so votes and coups do not
/// draw on the world RNG (saves and the proofs stay comparable).
double roll(std::string_view id, std::uint64_t day, std::uint32_t salt) noexcept {
  std::uint64_t h = 1469598103934665603ULL ^ salt;
  for (const char ch : id) {
    h ^= static_cast<unsigned char>(ch);
    h *= 1099511628211ULL;
  }
  h ^= day + 0x9E3779B97F4A7C15ULL + (h << 6) + (h >> 2);
  h ^= h >> 33;
  h *= 0xff51afd7ed558ccdULL;
  h ^= h >> 33;
  return static_cast<double>(h >> 11) * (1.0 / 9007199254740992.0);
}

void add_unrest_everywhere(WorldState& world, std::string_view country, double amount) {
  for (auto& r : world.regions()) {
    if (r.country != country) continue;
    const double before = r.unrest;
    r.unrest = clamp01(r.unrest + amount);
    detail::note_unrest(r, UnrestCause::GovernmentChange, before);
  }
}

/// The strongest faction's way of governing.
std::uint8_t personality_for(const PoliticsState& p) noexcept {
  std::size_t best = 0;
  for (std::size_t f = 1; f < k_faction_count; ++f) {
    if (p.support[f] > p.support[best]) best = f;
  }
  switch (static_cast<Faction>(best)) {
  case Faction::Business: return static_cast<std::uint8_t>(GovernmentPersonality::growth);
  case Faction::Labour: return static_cast<std::uint8_t>(GovernmentPersonality::populist);
  case Faction::Security: return static_cast<std::uint8_t>(GovernmentPersonality::militarist);
  case Faction::Rural: return static_cast<std::uint8_t>(GovernmentPersonality::austerity);
  case Faction::Count: break;
  }
  return PoliticsState::k_no_personality;
}

void hold_election(WorldState& world, CountryState& c, std::uint64_t today) {
  using P = PoliticsParams;
  auto& p = c.politics;
  const double swing = (roll(c.id, today, 1) * 2.0 - 1.0) * P::k_vote_noise;
  const double share = std::clamp(election_vote_share(c) + swing, 0.0, 1.0);
  p.next_election_day = today + days_of(P::k_election_interval_days);
  p.low_approval_days = 0;
  if (share >= P::k_win_share) {
    add_political_capital(c.government, P::k_win_capital, LawParams::k_capital_cap);
    c.approval = clamp01(c.approval + P::k_win_approval);
    world.push_politics_event({today, c.id, PoliticsEventKind::ElectionWon, share});
    return;
  }
  // Lost: a setback, not game over (D-040): the game goes on with a new
  // government. Capital to 0, the newest law
  // repealed, a fresh approval mandate and two years of slow capital.
  auto& g = c.government;
  g.political_capital = 0.0;
  if (!g.adopted.empty()) {
    g.adopted.pop_back();
    if (g.days_in_force.size() > g.adopted.size()) g.days_in_force.resize(g.adopted.size());
  }
  c.approval = P::k_loss_approval;
  p.opposition_days = days_of(P::k_opposition_days);
  p.personality = personality_for(p);
  const bool undone = undo_unpopular_budget(c);
  world.push_politics_event({today, c.id, PoliticsEventKind::ElectionLost, share, undone});
}

void stage_coup(WorldState& world, CountryState& c, std::uint64_t today) {
  using P = PoliticsParams;
  auto& p = c.politics;
  c.government.political_capital = 0.0;
  c.approval = clamp01(c.approval - P::k_coup_approval);
  p.support[static_cast<std::size_t>(Faction::Security)] =
      std::max(p.support[static_cast<std::size_t>(Faction::Security)], P::k_coup_security_after);
  if (p.regime == Regime::Hybrid) p.regime = Regime::Autocracy;
  p.personality = static_cast<std::uint8_t>(GovernmentPersonality::militarist);
  p.coup_risk_days = 0;
  add_unrest_everywhere(world, c.id, P::k_coup_unrest);
  world.push_politics_event({today, c.id, PoliticsEventKind::Coup, 0.0});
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

namespace {

void apply_votes_and_coups_day(WorldState& world, CountryState& c) {
  using P = PoliticsParams;
  auto& p = c.politics;
  const std::uint64_t today = world.forces().day();
  if (p.opposition_days > 0) --p.opposition_days;
  if (p.crackdown_cooldown > 0) --p.crackdown_cooldown;
  if (!world.scripted_laws_country().empty() && world.scripted_laws_country() == c.id) {
    return;  // a scripted run decides this government (set_scripted_laws)
  }
  if (p.regime == Regime::Democracy) {
    p.coup_risk_days = 0;
    if (p.next_election_day == 0) {
      // Staggered so the world does not vote on one day.
      const auto interval = days_of(P::k_election_interval_days);
      p.next_election_day =
          today + 1 + static_cast<std::uint64_t>(roll(c.id, 0, 7) * static_cast<double>(interval));
    }
    p.low_approval_days = c.approval < P::k_snap_approval ? p.low_approval_days + 1 : 0;
    const auto notice = days_of(P::k_election_notice_days);
    if (p.low_approval_days >= days_of(P::k_snap_days) && p.next_election_day > today + notice) {
      p.next_election_day = today + notice;
      p.low_approval_days = 0;
      world.push_politics_event({today, c.id, PoliticsEventKind::SnapElection, 0.0});
    } else if (p.next_election_day == today + notice) {
      world.push_politics_event({today, c.id, PoliticsEventKind::ElectionAhead, 0.0});
    }
    if (today >= p.next_election_day) {
      hold_election(world, c, today);
    }
    return;
  }
  p.next_election_day = 0;
  p.low_approval_days = 0;
  const bool shaky = elite_support(p) < P::k_coup_elite &&
                     p.support[static_cast<std::size_t>(Faction::Security)] < P::k_coup_security;
  if (!shaky) {
    p.coup_risk_days = 0;
    return;
  }
  ++p.coup_risk_days;
  const auto opens = days_of(P::k_coup_days);
  if (p.coup_risk_days == opens) {
    world.push_politics_event({today, c.id, PoliticsEventKind::CoupRisk, 0.0});
  }
  if (p.coup_risk_days >= opens && (p.coup_risk_days - opens) % 30 == 29 &&
      roll(c.id, today, 3) < P::k_coup_monthly_chance) {
    stage_coup(world, c, today);
  }
}

} // namespace

double election_vote_share(const CountryState& c) noexcept {
  using P = PoliticsParams;
  const auto& s = c.politics.support;
  return std::clamp(clamp01(c.approval) +
                        P::k_vote_labour * (s[static_cast<std::size_t>(Faction::Labour)] - 0.5) +
                        P::k_vote_rural * (s[static_cast<std::size_t>(Faction::Rural)] - 0.5),
                    0.0, 1.0);
}

long long days_to_election(const WorldState& world, const CountryState& c) noexcept {
  if (!c.politics.seeded || c.politics.regime != Regime::Democracy ||
      c.politics.next_election_day == 0) {
    return -1;
  }
  const auto today = world.forces().day();
  return c.politics.next_election_day > today
             ? static_cast<long long>(c.politics.next_election_day - today)
             : 0;
}

bool coup_risk(const PoliticsState& p) noexcept {
  return p.regime != Regime::Democracy &&
         p.coup_risk_days >= days_of(PoliticsParams::k_coup_days);
}

CrackdownError order_crackdown(WorldState& world, std::string_view country_id) {
  using P = PoliticsParams;
  CountryState* c = world.find_country(country_id);
  if (c == nullptr) return CrackdownError::UnknownCountry;
  auto& p = c->politics;
  if (p.regime == Regime::Democracy) return CrackdownError::Democracy;
  if (p.crackdown_cooldown > 0) return CrackdownError::Cooldown;
  c->policing_spending = clamp01(c->policing_spending + P::k_crackdown_policing);
  auto& labour = p.support[static_cast<std::size_t>(Faction::Labour)];
  labour = clamp01(labour - P::k_crackdown_labour);
  p.coup_risk_days = 0;
  p.crackdown_cooldown = days_of(P::k_crackdown_cooldown);
  add_unrest_everywhere(world, c->id, P::k_crackdown_unrest);
  world.push_politics_event({world.forces().day(), c->id, PoliticsEventKind::Crackdown, 0.0});
  return CrackdownError::None;
}

std::string politics_event_text(const WorldState& world, const PoliticsEvent& e) {
  const CountryState* c = world.find_country(e.country);
  const std::string name = c != nullptr && !c->name.empty() ? c->name : e.country;
  char pct[16];
  std::snprintf(pct, sizeof pct, "%.0f%%", e.vote_share * 100.0);
  switch (e.kind) {
  case PoliticsEventKind::ElectionAhead: return name + ": election in 60 days";
  case PoliticsEventKind::SnapElection: return name + ": snap election called";
  case PoliticsEventKind::ElectionWon: return name + ": government re-elected (" + pct + ")";
  case PoliticsEventKind::ElectionLost: return name + ": government voted out (" + pct + ")";
  case PoliticsEventKind::CoupRisk: return name + ": coup risk";
  case PoliticsEventKind::Coup: return name + ": military coup";
  case PoliticsEventKind::Crackdown: return name + ": crackdown";
  }
  return name;
}

void WorldState::push_politics_event(PoliticsEvent event) {
  politics_events_.push_back(std::move(event));
  if (politics_events_.size() > k_milestone_keep) {
    politics_events_.erase(politics_events_.begin());
  }
}

void apply_politics_day(WorldState& world) {
  constexpr double dt = 1.0 / 365.0;
  // Population-weighted means for every country in one pass over the regions.
  auto& countries = world.countries();
  std::unordered_map<std::string_view, std::size_t> index;
  index.reserve(countries.size());
  for (std::size_t i = 0; i < countries.size(); ++i) index.emplace(countries[i].id, i);
  std::vector<RegionMeans> means(countries.size());
  std::vector<double> pop(countries.size(), 0.0);
  for (const auto& r : world.regions()) {
    const auto it = index.find(r.country);
    if (it == index.end()) continue;
    const double p = r.population > 0.0 ? r.population : 0.0;
    means[it->second].unemployment += p * r.unemployment;
    means[it->second].unrest += p * r.unrest;
    pop[it->second] += p;
  }
  for (std::size_t i = 0; i < countries.size(); ++i) {
    if (pop[i] > 0.0) {
      means[i].unemployment /= pop[i];
      means[i].unrest /= pop[i];
    }
  }
  for (std::size_t ci = 0; ci < countries.size(); ++ci) {
    auto& c = countries[ci];
    if (!c.politics.seeded) continue;
    const RegionMeans& m = means[ci];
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
    apply_votes_and_coups_day(world, c);
  }
}

} // namespace gsg
