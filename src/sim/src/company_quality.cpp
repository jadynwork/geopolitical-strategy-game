#include "gsg/sim/company_quality.hpp"

#include "forces_detail.hpp"
#include "gsg/sim/world_state.hpp"

#include <algorithm>
#include <cmath>

namespace gsg {

namespace {

[[nodiscard]] double clamp01(double v) noexcept { return std::clamp(v, 0.0, 1.0); }

} // namespace

std::string_view company_tier_name(CompanyTier tier) noexcept {
  switch (tier) {
  case CompanyTier::Militia: return "Militia";
  case CompanyTier::Regular: return "Regular";
  case CompanyTier::Veteran: return "Veteran";
  case CompanyTier::Elite: return "Elite";
  }
  return "Militia";
}

double tier_start(CompanyTier tier) noexcept {
  switch (tier) {
  case CompanyTier::Militia: return 0.0;
  case CompanyTier::Regular: return CompanyParams::k_regular;
  case CompanyTier::Veteran: return CompanyParams::k_veteran;
  case CompanyTier::Elite: return CompanyParams::k_elite;
  }
  return 0.0;
}

CompanyTier company_tier(double experience) noexcept {
  if (experience >= CompanyParams::k_elite) return CompanyTier::Elite;
  if (experience >= CompanyParams::k_veteran) return CompanyTier::Veteran;
  if (experience >= CompanyParams::k_regular) return CompanyTier::Regular;
  return CompanyTier::Militia;
}

double tier_progress(double experience) noexcept {
  const auto tier = company_tier(experience);
  if (tier == CompanyTier::Elite) return 1.0;
  const double from = tier_start(tier);
  const double to = tier_start(static_cast<CompanyTier>(static_cast<int>(tier) + 1));
  return to > from ? clamp01((experience - from) / (to - from)) : 1.0;
}

// --------------------------------------------------------------- training

TrainingOutlook training_outlook(const CountryState& c, double schooling) noexcept {
  using P = CompanyParams;
  TrainingOutlook o;
  o.schooling = clamp01(schooling);
  o.trust = clamp01(c.inertia.seeded ? c.inertia.institutional_trust : c.approval);
  // Doctrine passed down by earlier veterans is a floor for both (P2e).
  const double doctrine = veteran_experience_floor(c);
  o.recruit = std::max(P::k_recruit_schooling * o.schooling * (0.6 + 0.8 * o.trust), doctrine);
  o.ceiling = std::max(P::k_regular + P::k_ceiling_schooling * o.schooling, doctrine);
  // Neither schools nor doctrine make veterans: only battle does.
  o.ceiling = std::min(o.ceiling, P::k_veteran - 0.01);
  o.recruit = std::min(o.recruit, o.ceiling);
  o.per_day = P::k_training_per_day * (0.5 + o.schooling);
  return o;
}

TrainingOutlook training_outlook(const WorldState& world, std::string_view country) {
  const auto* c = world.find_country(country);
  if (!c) return {};
  double people = 0.0;
  double schooled = 0.0;
  for (const auto& r : world.regions()) {
    if (r.country != country || !(r.population > 0.0)) continue;
    people += r.population;
    schooled += r.population * clamp01(r.education);
  }
  return training_outlook(*c, people > 0.0 ? schooled / people : EconomyParams::k_default_education);
}

double training_share(bool is_favored, int companies, int favored) noexcept {
  if (companies <= 0) return 1.0;
  const double weight = std::max(1.0, CompanyParams::k_favored_weight);
  const double mean = (companies - favored + weight * favored) / companies;
  return std::max(CompanyParams::k_share_floor, (is_favored ? weight : 1.0) / mean);
}

double training_share(const WorldState& world, const Company& company) {
  int companies = 0;
  int favored = 0;
  for (const auto& c : world.forces().companies()) {
    if (c.owner != company.owner) continue;
    ++companies;
    if (c.favored) ++favored;
  }
  return training_share(company.favored, companies, favored);
}

double recruit_experience(const WorldState& world, const Company& company) {
  const auto o = training_outlook(world, company.owner);
  // The pick of the recruits: better than average for a favored company.
  return std::clamp(o.recruit * std::sqrt(training_share(world, company)), 0.0, o.ceiling);
}

bool set_favored(WorldState& world, std::uint32_t company, bool favored) {
  auto* c = world.forces().find_company(company);
  if (!c) return false;
  c->favored = favored;
  return true;
}

double train_to_regular(WorldState& world, std::uint32_t company, double amount) {
  auto* c = world.forces().find_company(company);
  if (!c || !(amount > 0.0)) return 0.0;
  const double gain = std::min(amount, std::max(0.0, CompanyParams::k_regular - c->experience));
  c->experience += gain;
  return gain;
}

// ----------------------------------------------------------------- refill

RefillQuote refill_quote(const WorldState& world, std::uint32_t company) {
  RefillQuote q;
  const auto* c = world.forces().find_company(company);
  if (q.error = detail::check_refit(world, c); q.error != ForcesError::None) return q;
  q.experience = c->experience;
  const int full = c->full_troops();
  // The wounded come back by themselves; recruits replace the dead.
  q.men = std::max(0, full - c->troops - c->wounded);
  if (q.men == 0) {
    q.error = ForcesError::FullStrength;
    return q;
  }
  q.cost_musd = q.men * CompanyParams::k_recruit_musd;
  const double veterans = c->troops + c->wounded;
  q.experience = (c->experience * veterans + recruit_experience(world, *c) * q.men) / (veterans + q.men);
  q.days = std::max(3, static_cast<int>(std::lround(CompanyParams::k_refill_days * q.men / full)));
  const auto* owner = world.find_country(c->owner);
  if (!owner || owner->treasury < q.cost_musd * money_per_musd(world, c->owner)) {
    q.error = ForcesError::NotEnoughMoney;
  }
  return q;
}

PurchaseResult refill_company(WorldState& world, std::uint32_t company) {
  PurchaseResult res;
  const auto q = refill_quote(world, company);
  res.error = q.error;
  auto* c = world.forces().find_company(company);
  if (!c) return res;
  res.cost_money = q.cost_musd * money_per_musd(world, c->owner);
  if (q.error != ForcesError::None) return res;
  world.find_country(c->owner)->treasury -= res.cost_money;
  c->troops += q.men;
  c->experience = q.experience;
  c->training_days = std::max(c->training_days, static_cast<std::uint32_t>(q.days));
  res.company = company;
  return res;
}

} // namespace gsg
