// Saves from earlier builds: what the game has gained since, filled in the way
// a new game starts it (docs/decisions/2026-12-24-old-saves.md).
#include "gsg/sim/forces.hpp"
#include "gsg/sim/politics.hpp"
#include "gsg/sim/world_state.hpp"
#include "world_state_detail.hpp"

#include <algorithm>
#include <string_view>
#include <unordered_map>

namespace gsg {
using namespace detail;

OldSaveFill WorldState::fill_in_older_save(const data::WorldData& roster,
                                           const std::vector<data::StatRow>& rows,
                                           const RegionMap* map) {
  // Each part is filled only when no country (or region) has it. Breakaway
  // countries never get ratings or factions, so one of them without says
  // nothing about the age of the save.
  const auto none = [&](auto&& has) {
    return !countries_.empty() && std::none_of(countries_.begin(), countries_.end(), has);
  };
  std::unordered_map<std::string_view, const data::Country*> sourced;
  for (const auto& c : roster.countries) {
    sourced.emplace(c.id, &c);
  }
  OldSaveFill filled;

  // Before v45: trade, exchange rates and sectors. The tax share is a little
  // older (v44) and has the same source for every country.
  if (!rows.empty() &&
      none([](const CountryState& c) { return c.external.world_weight > 0.0; })) {
    filled.trade = seed_external_sector(rows) > 0;
    for (auto& c : countries_) {
      const auto it = sourced.find(c.id);
      if (!c.macro.fiscal_calibrated() && it != sourced.end() && it->second->tax_revenue_share) {
        c.tax_revenue_share = clamp01(*it->second->tax_revenue_share);
      }
    }
  }
  // Before v52: Industry, Trust and Doctrine, and the political capital that
  // laws cost. The sliders stay where the player left them and count as the
  // starting level, so nothing jumps.
  if (none([](const CountryState& c) { return c.inertia.seeded; })) {
    seed_inertia(rows);
    filled.ratings = true;
  } else if (none([](const CountryState& c) {
               return c.government.political_capital > 0.0 || !c.government.adopted.empty();
             })) {
    // v52 had the ratings, but nothing earned capital before laws did (v53).
    for (auto& c : countries_) {
      if (c.inertia.seeded) {
        c.government.political_capital = LawParams::k_starting_capital;
      }
    }
    filled.ratings = true;
  }
  if (none([](const CountryState& c) { return c.politics.seeded; })) {
    for (auto& c : countries_) {
      if (const auto it = sourced.find(c.id); it != sourced.end()) {
        c.politics.regime = regime_for_country(*it->second);
        c.politics.seeded = true;
        filled.politics = true;
      }
    }
  }
  // Before D-059 every region made about what it used. The
  // first worlds had fewer regions: they keep that, because farmland that is
  // on the map but not in their world would leave them starving.
  if (map != nullptr && !goods_seeded()) {
    const auto on_map = static_cast<std::size_t>(
        std::count_if(regions_.begin(), regions_.end(),
                      [&](const RegionState& r) { return map->find(r.id) != nullptr; }));
    if (10 * on_map > 9 * std::max(regions_.size(), map->regions.size())) {
      (void)seed_goods_output(*map);
      // The old output also piled up stores that would hide a shortage for
      // months. They shrink to what a new game starts with.
      for (auto& r : regions_) {
        const double most = EconomyParams::starting_resource_stock(clamp_low_zero(r.population));
        r.food = std::min(r.food, most);
        r.energy = std::min(r.energy, most);
        r.materials = std::min(r.materials, most);
      }
      filled.goods = true;
    }
  }
  // Before v47. A game played with companies has a region map set, and one that
  // lost them all has still counted them.
  if (forces_.map() && forces_.companies().empty() && forces_.next_company_id() <= 1) {
    seed_starting_forces(*this);
    filled.companies = !forces_.companies().empty();
  }
  return filled;
}

} // namespace gsg
