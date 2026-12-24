// Unrest stages, rebellion, secession and breakaway countries.
#include "gsg/sim/politics.hpp"
#include "gsg/sim/settlement.hpp"
#include "gsg/sim/world_state.hpp"
#include "world_state_detail.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace gsg {
using namespace detail;

void WorldState::append_country_preserving_relations(CountryState country) {
  const std::size_t old_n = countries_.size();
  countries_.push_back(std::move(country));
  const std::size_t n = countries_.size();
  const std::size_t new_pairs = n < 2 ? 0 : (n * (n - 1)) / 2;
  std::vector<double> new_relations(new_pairs, EconomyParams::k_default_relation);
  std::vector<double> new_stances(n * n, EconomyParams::k_default_stance);
  std::vector<char> new_alliances(new_pairs, 0);
  std::vector<char> new_sanctions(n * n, 0);
  std::vector<char> new_wars(new_pairs, 0);
  std::vector<char> new_pacts(new_pairs, 0);
  for (std::size_t i = 0; i < old_n; ++i) {
    for (std::size_t j = i + 1; j < old_n; ++j) {
      const std::size_t old_idx = pair_index(i, j, old_n);
      const std::size_t new_idx = pair_index(i, j, n);
      if (old_idx < relations_.size() && new_idx < new_relations.size()) {
        new_relations[new_idx] = relations_[old_idx];
      }
      if (old_idx < alliances_.size() && new_idx < new_alliances.size()) {
        new_alliances[new_idx] = alliances_[old_idx];
      }
      if (old_idx < wars_.size() && new_idx < new_wars.size()) {
        new_wars[new_idx] = wars_[old_idx];
      }
      if (old_idx < trade_pacts_.size() && new_idx < new_pacts.size()) {
        new_pacts[new_idx] = trade_pacts_[old_idx];
      }
    }
  }
  if (stances_.size() == old_n * old_n) {
    for (std::size_t from = 0; from < old_n; ++from) {
      for (std::size_t toward = 0; toward < old_n; ++toward) {
        if (from == toward) {
          continue;
        }
        new_stances[from * n + toward] = stances_[from * old_n + toward];
      }
    }
  }
  if (sanctions_.size() == old_n * old_n) {
    for (std::size_t from = 0; from < old_n; ++from) {
      for (std::size_t toward = 0; toward < old_n; ++toward) {
        if (from == toward) {
          continue;
        }
        new_sanctions[from * n + toward] = sanctions_[from * old_n + toward];
      }
    }
  }
  relations_ = std::move(new_relations);
  stances_ = std::move(new_stances);
  alliances_ = std::move(new_alliances);
  sanctions_ = std::move(new_sanctions);
  wars_ = std::move(new_wars);
  trade_pacts_ = std::move(new_pacts);
}

std::string WorldState::make_breakaway_country_id(const RegionState& region) const {
  std::string id = "s_";
  id += region.id;
  if (find_country(id) == nullptr) {
    return id;
  }
  // Extremely unlikely collision: append a deterministic numeric suffix.
  for (std::uint32_t n = 2;; ++n) {
    const std::string candidate = id + "_" + std::to_string(n);
    if (find_country(candidate) == nullptr) {
      return candidate;
    }
  }
}

std::string WorldState::make_breakaway_iso2() const {
  // Prefer X0–X9, Y0–Y9, Z0–Z9 — not used by ISO alpha-2 in the roster.
  static constexpr char letters[] = {'X', 'Y', 'Z'};
  for (char letter : letters) {
    for (char digit = '0'; digit <= '9'; ++digit) {
      const std::string iso2{letter, digit};
      bool used = false;
      for (const auto& c : countries_) {
        if (c.iso2 == iso2) {
          used = true;
          break;
        }
      }
      if (!used) {
        return iso2;
      }
    }
  }
  // Fallback if somehow exhausted: grow longer codes (still deterministic).
  for (std::uint32_t n = 0;; ++n) {
    const std::string iso2 = "X" + std::to_string(n);
    bool used = false;
    for (const auto& c : countries_) {
      if (c.iso2 == iso2) {
        used = true;
        break;
      }
    }
    if (!used) {
      return iso2;
    }
  }
}

void WorldState::secede_region_at(std::size_t region_index) {
  if (region_index >= regions_.size()) {
    return;
  }
  auto& region = regions_[region_index];
  const std::string parent_id = region.country;
  auto* parent = find_country(parent_id);
  if (parent == nullptr) {
    return;
  }

  double parent_gdp_sum = 0.0;
  std::size_t owned = 0;
  for (const auto& r : regions_) {
    if (r.country != parent_id) {
      continue;
    }
    ++owned;
    parent_gdp_sum += clamp_low_zero(r.gdp);
  }
  double share = 0.0;
  if (parent_gdp_sum > 0.0) {
    share = clamp_low_zero(region.gdp) / parent_gdp_sum;
  } else if (owned > 0) {
    share = 1.0 / static_cast<double>(owned);
  }
  if (share > 1.0) {
    share = 1.0;
  }

  const double move_treasury = parent->treasury * share;
  const double move_debt = parent->debt * share;
  const double move_army = clamp_low_zero(parent->army_strength) * share;
  parent->treasury = clamp_low_zero(parent->treasury - move_treasury);
  parent->debt = clamp_low_zero(parent->debt - move_debt);
  parent->army_strength = clamp_low_zero(parent->army_strength - move_army);

  CountryState brk;
  brk.id = make_breakaway_country_id(region);
  brk.name = region.name + " Free State";
  brk.iso2 = make_breakaway_iso2();
  brk.capital_region = region.id;
  brk.treasury = move_treasury;
  brk.debt = move_debt;
  // Army is the GDP share plus the region's own rebel force — do not also
  // grant the default starting army.
  brk.army_strength = move_army + clamp_low_zero(region.rebel_strength);
  region.rebel_strength = 0.0;
  brk.readiness = parent->readiness;
  brk.seceded_from = parent_id;
  // Same currency as the parent at the split.
  brk.usd_per_unit = parent->usd_per_unit;
  // Spending / tax use CountryState defaults (placeholder).
  append_country_preserving_relations(std::move(brk));

  region.country = countries_.back().id;
  note_secession(*this, region.id, parent_id);
  region.rebelling = false;
  region.rebelling_days = 0;
  region.high_unrest_days = 0;

  set_relation(parent_id, countries_.back().id,
               EconomyParams::k_relation_hostile_threshold);
}

std::string_view unrest_cause_name(UnrestCause cause) noexcept {
  switch (cause) {
  case UnrestCause::Noise:
    return "Day-to-day noise";
  case UnrestCause::Tax:
    return "Tax";
  case UnrestCause::PublicSpending:
    return "Public spending";
  case UnrestCause::StabilitySpending:
    return "Stability programme";
  case UnrestCause::Policing:
    return "Policing";
  case UnrestCause::Military:
    return "Military strength";
  case UnrestCause::FiscalStress:
    return "Debt and fiscal stress";
  case UnrestCause::Recovery:
    return "Settling toward normal";
  case UnrestCause::LongStanding:
    return "Long-standing conditions";
  case UnrestCause::Unemployment:
    return "Unemployment";
  case UnrestCause::Education:
    return "Low education";
  case UnrestCause::Healthcare:
    return "Low healthcare";
  case UnrestCause::Corruption:
    return "Corruption";
  case UnrestCause::Approval:
    return "Low approval";
  case UnrestCause::Inflation:
    return "High inflation";
  case UnrestCause::Crime:
    return "Crime";
  case UnrestCause::FoodShortage:
    return "Food shortage";
  case UnrestCause::Spread:
    return "Unrest in other regions";
  case UnrestCause::GovernmentChange:
    return "Change of government";
  case UnrestCause::LawChange:
    return "New or repealed law";
  case UnrestCause::Count:
    break;
  }
  return "Other";
}

std::string_view unrest_stage_name(UnrestStage stage) noexcept {
  switch (stage) {
  case UnrestStage::Calm:
    return "calm";
  case UnrestStage::Grumbling:
    return "grumbling";
  case UnrestStage::Protests:
    return "protests";
  case UnrestStage::StrikesRiots:
    return "strikes and riots";
  case UnrestStage::Insurgency:
    return "insurgency";
  case UnrestStage::CivilWar:
    return "civil war";
  }
  return "calm";
}

UnrestStage unrest_stage(const RegionState& region) noexcept {
  if (region.rebelling) {
    return region.rebelling_days >= EconomyParams::k_civil_war_rebelling_days
               ? UnrestStage::CivilWar
               : UnrestStage::Insurgency;
  }
  const double unrest = clamp01(region.unrest);
  if (unrest >= EconomyParams::k_rebellion_unrest_threshold) {
    return UnrestStage::StrikesRiots;
  }
  if (unrest >= EconomyParams::k_protest_unrest_threshold) {
    return UnrestStage::Protests;
  }
  if (unrest >= EconomyParams::k_grumbling_unrest_threshold) {
    return UnrestStage::Grumbling;
  }
  return UnrestStage::Calm;
}

void WorldState::apply_rebellion_day() noexcept {
  for (auto& region : regions_) {
    const double unrest = clamp01(region.unrest);
    const bool was_rebelling = region.rebelling;
    // Durable institutions: people give the state more rope (D-048).
    double limit = EconomyParams::k_rebellion_unrest_threshold;
    if (const auto* state = find_country(region.country);
        state != nullptr && ratchet_tier(*state, Ratchet::DurableInstitutions) > 0) {
      limit += InertiaParams::k_durable_unrest_tolerance;
    }
    if (unrest >= limit) {
      ++region.high_unrest_days;
    } else {
      region.high_unrest_days = 0;
    }
    if (region.high_unrest_days >= EconomyParams::k_rebellion_days_required) {
      region.rebelling = true;
    }
    if (unrest < EconomyParams::k_rebellion_end_unrest) {
      region.rebelling = false;
      region.rebelling_days = 0;
      // The rebellion is over: whatever is left of its force disbands.
      region.rebel_strength = 0.0;
    } else if (region.rebelling) {
      ++region.rebelling_days;
    }
    if (region.rebelling && !was_rebelling) {
      // The region's share of the army goes over to the rebels.
      if (CountryState* owner = find_country(region.country)) {
        double people = 0.0;
        std::size_t owned = 0;
        for (const auto& r : regions_) {
          if (r.country == region.country) {
            people += clamp_low_zero(r.population);
            ++owned;
          }
        }
        const double share =
            people > 0.0 ? clamp_low_zero(region.population) / people
                         : (owned > 0 ? 1.0 / static_cast<double>(owned) : 0.0);
        const double defect = clamp_low_zero(owner->army_strength) *
                              EconomyParams::k_rebel_army_share * (share > 1.0 ? 1.0 : share);
        owner->army_strength = clamp_low_zero(owner->army_strength - defect);
        region.rebel_strength += defect;
      }
    }
  }

  // Today's stage of every region, read once after the flags update so the
  // spread below cannot move a region into a new stage on the same day.
  std::vector<UnrestStage> stages(regions_.size(), UnrestStage::Calm);
  for (std::size_t i = 0; i < regions_.size(); ++i) {
    stages[i] = unrest_stage(regions_[i]);
  }
  const OwnedRegions owned_regions(countries_, regions_);

  // Rebellion effects scale with the share of the owner's population that is
  // rebelling, not with how many regions the map happens to split it into.
  // Equal shares by region count when the country has no population. The
  // protest, strike/riot and civil-war stages use their own shares the same
  // way; a region counts in exactly one of protests / strikes-riots, and in
  // civil war it also counts as rebelling.
  for (auto& country : countries_) {
    double population = 0.0;
    double rebel_population = 0.0;
    double protest_population = 0.0;
    double riot_population = 0.0;
    double civil_war_population = 0.0;
    std::size_t owned = 0;
    std::size_t rebelling = 0;
    std::size_t protesting = 0;
    std::size_t rioting = 0;
    std::size_t civil_war = 0;
    for (const std::size_t i : owned_regions.indices(country)) {
      const auto& region = regions_[i];
      ++owned;
      const double people = clamp_low_zero(region.population);
      population += people;
      if (region.rebelling) {
        ++rebelling;
        rebel_population += people;
      }
      switch (stages[i]) {
      case UnrestStage::Protests:
        ++protesting;
        protest_population += people;
        break;
      case UnrestStage::StrikesRiots:
        ++rioting;
        riot_population += people;
        break;
      case UnrestStage::CivilWar:
        ++civil_war;
        civil_war_population += people;
        break;
      default:
        break;
      }
    }
    const auto share_of = [&](double people, std::size_t count) {
      if (population > 0.0) {
        return people / population;
      }
      if (owned > 0) {
        return static_cast<double>(count) / static_cast<double>(owned);
      }
      return 0.0;
    };
    const double share = share_of(rebel_population, rebelling);
    const double protest_share = share_of(protest_population, protesting);
    const double riot_share = share_of(riot_population, rioting);
    const double civil_war_share = share_of(civil_war_population, civil_war);

    // Same-country spread to every owned region that is not itself the
    // source; a source region does not spread onto itself, so it only takes
    // the other sources' share (deterministic; no cross-country effect).
    // Rebels spread; rioters and civil war add their own smaller/extra push.
    if (rebelling > 0 || rioting > 0) {
      for (const std::size_t i : owned_regions.indices(country)) {
        auto& region = regions_[i];
        const double own = population > 0.0
                               ? clamp_low_zero(region.population) / population
                               : 1.0 / static_cast<double>(owned);
        double rebel_part = share - (region.rebelling ? own : 0.0);
        double riot_part =
            riot_share - (stages[i] == UnrestStage::StrikesRiots ? own : 0.0);
        double civil_part =
            civil_war_share - (stages[i] == UnrestStage::CivilWar ? own : 0.0);
        double add = 0.0;
        if (rebel_part > 0.0) {
          add += EconomyParams::k_rebellion_spread_unrest_share * rebel_part;
        }
        if (riot_part > 0.0) {
          add += EconomyParams::k_riot_spread_unrest_share * riot_part;
        }
        if (civil_part > 0.0) {
          add += EconomyParams::k_civil_war_spread_unrest_share * civil_part;
        }
        if (add > 0.0) {
          const double before = region.unrest;
          region.unrest = clamp01(region.unrest + add);
          note_unrest(region, UnrestCause::Spread, before);
        }
      }
    }

    // Strikes and riots stop part of the region's output each day.
    if (rioting > 0) {
      for (const std::size_t i : owned_regions.indices(country)) {
        if (stages[i] == UnrestStage::StrikesRiots) {
          regions_[i].gdp =
              clamp_low_zero(regions_[i].gdp * (1.0 - EconomyParams::k_riot_gdp_loss_rate));
        }
      }
    }

    // Approval hit + army tied down (before same-day secession). Civil war
    // ties down extra army on top of insurgency.
    const double tied = EconomyParams::k_rebellion_army_tie_down_share * share +
                        EconomyParams::k_civil_war_army_tie_down_share * civil_war_share;
    country.last_army_tied_down = tied;
    if (tied > 0.0) {
      country.army_strength = clamp_low_zero(country.army_strength - tied);
    }
    const double penalty = EconomyParams::k_rebellion_approval_penalty_share * share +
                           EconomyParams::k_protest_approval_penalty_share * protest_share +
                           EconomyParams::k_riot_approval_penalty_share * riot_share;
    if (penalty > 0.0) {
      country.approval = clamp01(country.approval - penalty);
    }
  }

  // Secession after sustained rebellion (deterministic region order). Collect
  // indices first so newly appended countries do not shift the scan.
  std::vector<std::size_t> seceding;
  for (std::size_t i = 0; i < regions_.size(); ++i) {
    if (regions_[i].rebelling &&
        regions_[i].rebelling_days >=
            EconomyParams::k_secession_rebelling_days_required &&
        // Not while the government still holds a town there (D-056).
        rebels_hold_region(forces_, regions_[i].id)) {
      seceding.push_back(i);
    }
  }
  // Regions of one parent that secede on the same day form one breakaway
  // state, founded by the most populous of them (tie: lower index). With real
  // first-level regions a collapsing country otherwise splits into dozens of
  // one-province states.
  std::vector<std::string> parents;
  for (const std::size_t idx : seceding) {
    const auto& c = regions_[idx].country;
    if (std::find(parents.begin(), parents.end(), c) == parents.end()) {
      parents.push_back(c);
    }
  }
  for (const auto& parent_id : parents) {
    std::vector<std::size_t> group;
    for (const std::size_t idx : seceding) {
      if (regions_[idx].country == parent_id) {
        group.push_back(idx);
      }
    }
    // A country cannot secede from itself (D-012): when every region it still
    // owns is ready to secede, there is no parent left to break away from.
    // Before this, the last regions of a collapsed country formed a new
    // country, which then did the same, over and over (Venezuela's 25 regions
    // became 85 countries in three years). Such a country in full rebellion
    // gets a change of government instead of dissolving (gameplay call): the
    // new government takes a default approval mandate and the revolt ends.
    // Falling to rebels costs what a lost election does (D-040): political
    // capital and two years of slow capital. Without that, losing the whole
    // country was a free way back to a decent approval.
    std::size_t owned = 0;
    for (const auto& r : regions_) {
      if (r.country == parent_id) {
        ++owned;
      }
    }
    if (group.size() >= owned) {
      CountryState* ruler = find_country(parent_id);
      if (ruler != nullptr) {
        ruler->approval = EconomyParams::k_default_approval;
        ruler->government.political_capital = 0.0;
        ruler->politics.opposition_days =
            static_cast<std::uint32_t>(std::lround(PoliticsParams::k_opposition_days));
      }
      note_overthrow(*this, parent_id);
      for (auto& r : regions_) {
        if (r.country != parent_id) {
          continue;
        }
        // The rebels are the new government: their force rejoins the army.
        if (ruler != nullptr) {
          ruler->army_strength += clamp_low_zero(r.rebel_strength);
        }
        r.rebel_strength = 0.0;
        r.rebelling = false;
        r.rebelling_days = 0;
        r.high_unrest_days = 0;
        if (r.unrest > EconomyParams::k_rebellion_end_unrest) {
          const double before = r.unrest;
          r.unrest = EconomyParams::k_rebellion_end_unrest;
          note_unrest(r, UnrestCause::GovernmentChange, before);
        }
      }
      continue;
    }
    std::stable_sort(group.begin(), group.end(), [&](std::size_t a, std::size_t b) {
      return regions_[a].population > regions_[b].population;
    });
    std::string breakaway_id;
    for (const std::size_t idx : group) {
      // Re-check: guard if unrest ended somehow.
      if (!(regions_[idx].rebelling &&
            regions_[idx].rebelling_days >=
                EconomyParams::k_secession_rebelling_days_required)) {
        continue;
      }
      // Occupied land that throws its occupier out goes home (D-046).
      const std::string occupier = regions_[idx].country;
      if (restore_region(*this, regions_[idx])) {
        note_secession(*this, regions_[idx].id, occupier);
        continue;
      }
      if (breakaway_id.empty()) {
        secede_region_at(idx);
        breakaway_id = regions_[idx].country;
      } else {
        join_breakaway_at(idx, breakaway_id);
      }
    }
  }
}

void WorldState::join_breakaway_at(std::size_t region_index,
                                   const std::string& breakaway_id) {
  if (region_index >= regions_.size()) {
    return;
  }
  auto& region = regions_[region_index];
  auto* parent = find_country(region.country);
  auto* breakaway = find_country(breakaway_id);
  if (parent == nullptr || breakaway == nullptr || parent == breakaway) {
    return;
  }
  double parent_gdp_sum = 0.0;
  std::size_t owned = 0;
  for (const auto& r : regions_) {
    if (r.country != region.country) {
      continue;
    }
    ++owned;
    parent_gdp_sum += clamp_low_zero(r.gdp);
  }
  double share = 0.0;
  if (parent_gdp_sum > 0.0) {
    share = clamp_low_zero(region.gdp) / parent_gdp_sum;
  } else if (owned > 0) {
    share = 1.0 / static_cast<double>(owned);
  }
  if (share > 1.0) {
    share = 1.0;
  }
  const double move_treasury = parent->treasury * share;
  const double move_debt = parent->debt * share;
  const double move_army = clamp_low_zero(parent->army_strength) * share;
  parent->treasury = clamp_low_zero(parent->treasury - move_treasury);
  parent->debt = clamp_low_zero(parent->debt - move_debt);
  parent->army_strength = clamp_low_zero(parent->army_strength - move_army);
  breakaway->treasury += move_treasury;
  breakaway->debt += move_debt;
  breakaway->army_strength += move_army + clamp_low_zero(region.rebel_strength);
  region.rebel_strength = 0.0;

  note_secession(*this, region.id, region.country);
  region.country = breakaway_id;
  region.rebelling = false;
  region.rebelling_days = 0;
  region.high_unrest_days = 0;
}

} // namespace gsg
