// World standing (reputation.hpp, D-051).
#include "gsg/sim/reputation.hpp"

#include "gsg/sim/forces.hpp"
#include "gsg/sim/settlement.hpp"
#include "gsg/sim/world_bodies.hpp"
#include "gsg/sim/world_state.hpp"

#include <algorithm>
#include <cmath>

namespace gsg {

namespace {
using RP = ReputationParams;
} // namespace

std::string_view deed_text(Deed deed) noexcept {
  switch (deed) {
    case Deed::BrokeAlliance: return "Walked out on an ally";
    case Deed::BrokeTradeDeal: return "Tore up a trade agreement";
    case Deed::AttackedPartner: return "Attacked a partner";
    case Deed::AttackedUnprovoked: return "Attacked without cause";
    case Deed::SpiesCaught: return "Spies were caught";
    case Deed::SabotageCaught: return "Saboteurs were caught";
    case Deed::SecretWeapons: return "Secret nuclear program";
    case Deed::BuiltWeapons: return "Built nuclear weapons";
    case Deed::NuclearThreat: return "Threatened nuclear war";
    case Deed::NuclearUse: return "Used nuclear weapons";
    case Deed::CutArsenal: return "Cut its nuclear arsenal";
    case Deed::Condemned: return "Condemned by the UN";
    case Deed::Vetoed: return "Used its veto";
    case Deed::DefiedCouncil: return "Ignored UN sanctions";
    case Deed::BrokeLoanTerms: return "Broke an IMF loan's terms";
    case Deed::KeptLoanTerms: return "Kept an IMF loan's terms";
    case Deed::BrokePeace: return "Broke a peace";
    case Deed::Count: break;
  }
  return "";
}

double deed_cost(Deed deed) noexcept {
  switch (deed) {
    case Deed::BrokeAlliance: return RP::k_broke_alliance;
    case Deed::BrokeTradeDeal: return RP::k_broke_trade;
    case Deed::AttackedPartner: return RP::k_attacked_partner;
    case Deed::AttackedUnprovoked: return RP::k_attacked_unprovoked;
    case Deed::SpiesCaught: return RP::k_spies_caught;
    case Deed::SabotageCaught: return RP::k_sabotage_caught;
    case Deed::SecretWeapons: return RP::k_secret_weapons;
    case Deed::BuiltWeapons: return RP::k_built_weapons;
    case Deed::NuclearThreat: return RP::k_nuclear_threat;
    case Deed::NuclearUse: return RP::k_nuclear_use;
    case Deed::CutArsenal: return RP::k_cut_arsenal;
    case Deed::Condemned: return RP::k_condemned;
    case Deed::Vetoed: return RP::k_vetoed;
    case Deed::DefiedCouncil: return RP::k_defied_council;
    case Deed::BrokeLoanTerms: return RP::k_broke_loan;
    case Deed::KeptLoanTerms: return RP::k_kept_loan;
    case Deed::BrokePeace: return RP::k_broke_peace;
    case Deed::Count: break;
  }
  return 0.0;
}

const StandingRecord* standing_record(const WorldState& world,
                                      std::string_view country) noexcept {
  for (const auto& r : world.reputation().records) {
    if (r.country == country) return &r;
  }
  return nullptr;
}

double standing_of(const WorldState& world, std::string_view country) noexcept {
  const auto* r = standing_record(world, country);
  return r ? r->standing : 0.0;
}

void record_deed(WorldState& world, std::string_view country, Deed deed,
                 std::string_view toward) {
  const double cost = deed_cost(deed);
  if (deed >= Deed::Count || !world.find_country(country)) return;
  auto& all = world.reputation().records;
  auto it = std::find_if(all.begin(), all.end(),
                         [&](const StandingRecord& r) { return r.country == country; });
  if (it == all.end()) {
    StandingRecord r;
    r.country = std::string(country);
    it = all.insert(all.end(), std::move(r));
  }
  it->standing = std::clamp(it->standing - cost, -1.0, 1.0);
  // A good deed doesn't make the world forget a bad one.
  if (cost < 0.0 && it->standing < 0.0) return;
  it->deed = deed;
  it->toward = std::string(toward);
  it->day = world.forces().day();
}

Deed judge_war(const WorldState& world, std::string_view from, std::string_view target) {
  // The UN authorised it.
  if (council_order(world, ResolutionKind::Authorise, target)) return Deed::Count;
  // A war leaves the two hostile, which is no cause to start the next one
  // while the peace holds, unless they threaten us again.
  const auto& crises = world.forces().crises();
  if (truce_between(world, from, target) > 0 &&
      std::none_of(crises.begin(), crises.end(), [&](const Crisis& c) {
        return c.aggressor == target && c.target == from;
      })) {
    return Deed::BrokePeace;
  }
  if (world.allied(from, target) || world.trade_pact(from, target)) return Deed::AttackedPartner;
  if (world.relation_between(from, target) <= EconomyParams::k_relation_hostile_threshold) {
    return Deed::Count;
  }
  const auto& f = world.forces();
  // They threaten us, or have a case against us, or the other way round.
  const auto between = [&](const auto& x) {
    return (x.aggressor == from && x.target == target) ||
           (x.aggressor == target && x.target == from);
  };
  if (std::any_of(f.crises().begin(), f.crises().end(), between) ||
      std::any_of(f.grievances().begin(), f.grievances().end(), between)) {
    return Deed::Count;
  }
  for (const auto& c : world.countries()) {
    if (c.id == from || c.id == target) continue;
    // An ally is under attack.
    if (world.allied(from, c.id) && world.at_war(c.id, target)) return Deed::Count;
  }
  const auto* t = world.find_country(target);
  if (t && t->seceded_from == from) return Deed::Count;
  return Deed::AttackedUnprovoked;
}

void apply_reputation_day(WorldState& world) noexcept {
  auto& all = world.reputation().records;
  const double step = std::max(0.0, RP::k_recover_per_year) / 365.0;
  for (auto& r : all) {
    r.standing = r.standing < 0.0 ? std::min(0.0, r.standing + step)
                                  : std::max(0.0, r.standing - step);
  }
  std::erase_if(all, [](const StandingRecord& r) { return r.standing == 0.0; });
}

} // namespace gsg
