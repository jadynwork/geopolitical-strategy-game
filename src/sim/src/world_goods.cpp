// Shortages and surpluses of food, energy and materials (goods.hpp, D-059).
#include "gsg/sim/goods.hpp"

#include "gsg/sim/forces.hpp"
#include "gsg/sim/sea.hpp"
#include "gsg/sim/world_state.hpp"
#include "world_state_detail.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace gsg {
using namespace detail;

namespace {

using PerGood = std::array<double, k_goods_count>;

constexpr std::array<double RegionState::*, k_goods_count> k_stock{
    &RegionState::food, &RegionState::energy, &RegionState::materials};

[[nodiscard]] PerGood use_per_person() noexcept {
  return {EconomyParams::k_food_consumption_per_population,
          EconomyParams::k_energy_consumption_per_population,
          EconomyParams::k_materials_consumption_per_population};
}

[[nodiscard]] double deposit(const RegionGeo& geo, ResourceKind kind) noexcept {
  return clamp01(geo.deposits[static_cast<std::size_t>(kind)]);
}

/// What the region's land offers each good, before area.
[[nodiscard]] PerGood richness(const RegionGeo& geo) noexcept {
  return {deposit(geo, ResourceKind::Farmland),
          deposit(geo, ResourceKind::Oil) + deposit(geo, ResourceKind::Gas),
          deposit(geo, ResourceKind::Minerals) +
              GoodsParams::k_timber_weight * deposit(geo, ResourceKind::Timber)};
}

/// Extra output from the resource sites built in a region.
[[nodiscard]] PerGood site_factor(const ForcesState& forces, const std::string& region) {
  PerGood out{1.0, 1.0, 1.0};
  const auto it = forces.sites().find(region);
  if (it == forces.sites().end()) {
    return out;
  }
  const auto level = [&](ResourceKind kind) {
    return static_cast<double>(it->second[static_cast<std::size_t>(kind)]);
  };
  const double per_level = GoodsParams::k_site_output;
  out[0] += per_level * level(ResourceKind::Farmland);
  out[1] += per_level * (level(ResourceKind::Oil) + level(ResourceKind::Gas));
  out[2] += per_level * (level(ResourceKind::Minerals) + level(ResourceKind::Timber));
  return out;
}

[[nodiscard]] double development(const RegionState& region, double research) noexcept {
  const double production =
      EconomyParams::k_placeholder_region_production > 0.0
          ? clamp_low_zero(region.production) / EconomyParams::k_placeholder_region_production
          : 0.0;
  return production * (0.5 + clamp01(region.infrastructure)) *
         (1.0 + EconomyParams::k_research_production_factor * clamp_low_zero(research));
}

[[nodiscard]] PerGood region_use(const RegionState& region) noexcept {
  PerGood out = use_per_person();
  for (double& use : out) {
    use *= clamp_low_zero(region.population);
  }
  return out;
}

/// What a region makes in a day at its owner's spending and its own stocks.
[[nodiscard]] PerGood region_output(const RegionState& region, const CountryState& owner,
                                    const ForcesState& forces) {
  PerGood out{};
  if (region.rebelling) {
    return out;
  }
  const double common =
      development(region, owner.research_level) *
      (1.0 - EconomyParams::k_shortage_output_cut * (1.0 - resource_input_coverage(region)));
  const PerGood use = region_use(region);
  const PerGood sites = site_factor(forces, region.id);
  const PerGood programs{service_running(owner, Service::Agriculture),
                         service_running(owner, Service::Energy),
                         service_running(owner, Service::Materials)};
  for (std::size_t g = 0; g < k_goods_count; ++g) {
    out[g] = use[g] * region.goods_yield[g] * common * sites[g] *
             (1.0 + GoodsParams::k_program_output * programs[g]);
  }
  return out;
}

constexpr std::size_t k_no_owner = static_cast<std::size_t>(-1);

/// Owner index of each region; k_no_owner for rebelling or unowned ones.
[[nodiscard]] std::vector<std::size_t> active_owners(const std::vector<CountryState>& countries,
                                                     const std::vector<RegionState>& regions) {
  std::unordered_map<std::string_view, std::size_t> index;
  index.reserve(countries.size());
  for (std::size_t i = 0; i < countries.size(); ++i) {
    index.emplace(countries[i].id, i);
  }
  std::vector<std::size_t> out(regions.size(), k_no_owner);
  for (std::size_t i = 0; i < regions.size(); ++i) {
    const auto it = index.find(regions[i].country);
    if (it != index.end() && !regions[i].rebelling) {
      out[i] = it->second;
    }
  }
  return out;
}

} // namespace

bool WorldState::goods_seeded() const noexcept {
  return std::any_of(regions_.begin(), regions_.end(),
                     [](const RegionState& r) { return r.goods_yield_set; });
}

std::size_t WorldState::seed_goods_output(const RegionMap& map) {
  struct Land {
    double population{0.0};
    double area{0.0};
    PerGood rich{};  // richness times area
  };
  std::unordered_map<std::string_view, Land> land;
  std::vector<const RegionGeo*> geo(regions_.size(), nullptr);
  std::size_t found = 0;
  for (std::size_t i = 0; i < regions_.size(); ++i) {
    Land& country = land[regions_[i].country];
    country.population += clamp_low_zero(regions_[i].population);
    geo[i] = map.find(regions_[i].id);
    if (geo[i] == nullptr) {
      continue;
    }
    ++found;
    const double area = clamp_low_zero(geo[i]->area_km2);
    country.area += area;
    const PerGood rich = richness(*geo[i]);
    for (std::size_t g = 0; g < k_goods_count; ++g) {
      country.rich[g] += rich[g] * area;
    }
  }

  const PerGood base{GoodsParams::k_food_base, GoodsParams::k_energy_base,
                     GoodsParams::k_materials_base};
  const PerGood gain{GoodsParams::k_food_gain, GoodsParams::k_energy_gain,
                     GoodsParams::k_materials_gain};
  const PerGood power{GoodsParams::k_food_power, GoodsParams::k_energy_power,
                      GoodsParams::k_materials_power};
  // The farmland deposit is twice the arable share (build_region_geo.py), and
  // a square kilometre is 100 hectares.
  constexpr double k_arable_ha_per_km2 = 50.0;

  for (std::size_t i = 0; i < regions_.size(); ++i) {
    RegionState& region = regions_[i];
    const Land& country = land[region.country];
    const CountryState* owner = find_country(region.country);
    const double now =
        development(region, owner != nullptr ? owner->research_level : 0.0);
    const PerGood rich = geo[i] != nullptr ? richness(*geo[i]) : PerGood{};
    for (std::size_t g = 0; g < k_goods_count; ++g) {
      double made = base[g];
      if (region.population > 0.0 && country.rich[g] > 0.0) {
        const double x = g == 0 ? country.rich[g] * k_arable_ha_per_km2 / country.population
                                : country.rich[g] / country.area;
        const double national = std::min(gain[g] * std::pow(x, power[g]),
                                         clamp_low_zero(GoodsParams::k_max_output - base[g]));
        const double share = rich[g] * clamp_low_zero(geo[i] != nullptr ? geo[i]->area_km2 : 0.0) /
                             country.rich[g];
        made += national * share * country.population / region.population;
      }
      // Real infrastructure differs a lot between countries. The figure above
      // is today's output, so today's development divides out.
      region.goods_yield[g] = now > 0.0 ? made / now : made;
    }
    region.goods_yield_set = true;
  }
  return found;
}

void WorldState::apply_goods_output_day() noexcept {
  const auto owner_of = active_owners(countries_, regions_);
  std::vector<PerGood> stock(countries_.size(), PerGood{});
  std::vector<PerGood> use(countries_.size(), PerGood{});
  std::vector<PerGood> output(countries_.size(), PerGood{});
  for (std::size_t i = 0; i < regions_.size(); ++i) {
    RegionState& region = regions_[i];
    const PerGood eaten = region_use(region);
    if (owner_of[i] == k_no_owner) {
      // Cut off: a region in revolt lives on what it holds.
      for (std::size_t g = 0; g < k_goods_count; ++g) {
        region.*k_stock[g] = clamp_low_zero(region.*k_stock[g] - eaten[g]);
      }
      continue;
    }
    const std::size_t c = owner_of[i];
    const PerGood made = region_output(region, countries_[c], forces_);
    for (std::size_t g = 0; g < k_goods_count; ++g) {
      stock[c][g] += clamp_low_zero(region.*k_stock[g]);
      use[c][g] += eaten[g];
      output[c][g] += made[g];
    }
  }
  // One national store, shared out by use. Full stores stop filling, but
  // stock bought or captured above the limit is not thrown away.
  for (std::size_t c = 0; c < countries_.size(); ++c) {
    for (std::size_t g = 0; g < k_goods_count; ++g) {
      const double full = std::max(use[c][g] * GoodsParams::k_storage_days, stock[c][g]);
      stock[c][g] = clamp_low_zero(std::min(stock[c][g] + output[c][g] - use[c][g], full));
    }
  }
  for (std::size_t i = 0; i < regions_.size(); ++i) {
    const std::size_t c = owner_of[i];
    if (c == k_no_owner) {
      continue;
    }
    const PerGood eaten = region_use(regions_[i]);
    for (std::size_t g = 0; g < k_goods_count; ++g) {
      if (use[c][g] > 0.0) {
        regions_[i].*k_stock[g] = stock[c][g] * eaten[g] / use[c][g];
      }
    }
  }
}

void WorldState::apply_private_trade_day() noexcept {
  const std::size_t n = countries_.size();
  const auto owner_of = active_owners(countries_, regions_);
  // The price rule reads two regions, so each country stands in as one.
  std::vector<RegionState> whole(n);
  for (auto& w : whole) {
    w.population = w.production = w.infrastructure = 0.0;
    w.food = w.energy = w.materials = 0.0;
  }
  for (std::size_t i = 0; i < regions_.size(); ++i) {
    if (owner_of[i] == k_no_owner) {
      continue;
    }
    const RegionState& r = regions_[i];
    RegionState& w = whole[owner_of[i]];
    const double people = clamp_low_zero(r.population);
    w.population += people;
    w.production += people * r.production;
    w.infrastructure += people * clamp01(r.infrastructure);
    w.food += r.food;
    w.energy += r.energy;
    w.materials += r.materials;
  }
  for (auto& w : whole) {
    if (w.population > 0.0) {
      w.production /= w.population;
      w.infrastructure /= w.population;
    }
  }

  const PerGood per_person = use_per_person();
  const PerGood base_price{EconomyParams::k_trade_food_price, EconomyParams::k_trade_energy_price,
                           EconomyParams::k_trade_materials_price};
  constexpr std::array<double CountryState::*, k_goods_count> k_exported{
      &CountryState::last_food_exported, &CountryState::last_energy_exported,
      &CountryState::last_materials_exported};
  constexpr std::array<double CountryState::*, k_goods_count> k_imported{
      &CountryState::last_food_imported, &CountryState::last_energy_imported,
      &CountryState::last_materials_imported};
  // Buyers order from every seller open to them, by what each has spare and
  // how friendly it is. A seller with too many orders fills the same share of
  // each, and what is still missing goes round again. A route made longer by a
  // closed strait carries only part of what the buyer needs (D-064): others
  // may fill the gap, a lone seller cannot.
  constexpr int k_rounds = 3;

  const SeaControl sea = sea_control(*this);
  std::vector<double> need(n);
  std::vector<double> spare(n);
  std::vector<double> orders(n);
  std::vector<double> want(n);  // one buyer's order from each seller
  std::vector<std::vector<double>> order_book;
  std::vector<double> room;  // what each route can still carry, buyer x seller
  std::vector<std::size_t> buyers;
  for (std::size_t g = 0; g < k_goods_count; ++g) {
    const auto stock = k_stock[g];
    buyers.clear();
    for (std::size_t c = 0; c < n; ++c) {
      const double use = whole[c].population * per_person[g];
      const double held = whole[c].*stock;
      need[c] = clamp_low_zero(use * GoodsParams::k_private_cover_days - held);
      spare[c] = clamp_low_zero(held - use * GoodsParams::k_export_keep_days);
      if (need[c] > 0.0) {
        buyers.push_back(c);
      }
    }
    if (buyers.empty()) {
      continue;
    }
    if (sea.any_closed) {
      room.resize(buyers.size() * n);
      for (std::size_t b = 0; b < buyers.size(); ++b) {
        for (std::size_t s = 0; s < n; ++s) {
          room[b * n + s] = need[buyers[b]] * (1.0 - sea.loss(buyers[b], s));
        }
      }
    }
    for (int round = 0; round < k_rounds; ++round) {
      std::fill(orders.begin(), orders.end(), 0.0);
      order_book.assign(buyers.size(), {});
      for (std::size_t b = 0; b < buyers.size(); ++b) {
        const std::size_t buyer = buyers[b];
        if (!(need[buyer] > 0.0)) {
          continue;
        }
        std::fill(want.begin(), want.end(), 0.0);
        double open = 0.0;
        for (std::size_t s = 0; s < n; ++s) {
          if (s == buyer || !(spare[s] > 0.0) || trade_blocked_between(buyer, s)) {
            continue;
          }
          const std::size_t pair = pair_index(buyer, s, n);
          const double relation = pair < relations_.size() ? relations_[pair] : 0.0;
          want[s] = spare[s] * std::max(0.0, 1.0 + GoodsParams::k_private_relation * relation);
          if (sea.any_closed) {
            want[s] *= room[b * n + s] > 0.0 ? 1.0 - sea.loss(buyer, s) : 0.0;
          }
          open += want[s];
        }
        if (!(open > 0.0)) {
          continue;
        }
        for (std::size_t s = 0; s < n; ++s) {
          want[s] *= need[buyer] / open;
          if (sea.any_closed) {
            want[s] = std::min(want[s], room[b * n + s]);
          }
          orders[s] += want[s];
        }
        order_book[b] = want;
      }
      bool traded = false;
      for (std::size_t b = 0; b < buyers.size(); ++b) {
        if (order_book[b].empty()) {
          continue;
        }
        const std::size_t buyer = buyers[b];
        for (std::size_t s = 0; s < n; ++s) {
          if (!(order_book[b][s] > 0.0)) {
            continue;
          }
          const double quantity =
              order_book[b][s] * (orders[s] > spare[s] ? spare[s] / orders[s] : 1.0);
          const std::size_t pair = pair_index(buyer, s, n);
          double relation = pair < relations_.size() ? relations_[pair] : 0.0;
          if (pair < trade_pacts_.size() && trade_pacts_[pair] != 0) {
            relation += EconomyParams::k_pact_price_bonus;
          }
          const double price = trade_unit_price(
              base_price[g], per_person[g], whole[buyer], whole[buyer].*stock,
              countries_[buyer].research_level, whole[s], whole[s].*stock,
              countries_[s].research_level, relation);
          whole[buyer].*stock += quantity;
          whole[s].*stock = clamp_low_zero(whole[s].*stock - quantity);
          need[buyer] = clamp_low_zero(need[buyer] - quantity);
          if (sea.any_closed) {
            room[b * n + s] = clamp_low_zero(room[b * n + s] - quantity);
          }
          settle_goods_payment(countries_[buyer], countries_[s], quantity * price);
          countries_[buyer].*k_imported[g] += quantity;
          countries_[s].*k_exported[g] += quantity;
          traded = true;
        }
      }
      if (!traded) {
        break;
      }
      for (std::size_t s = 0; s < n; ++s) {
        spare[s] = orders[s] >= spare[s] ? 0.0 : spare[s] - orders[s];
      }
    }
  }

  for (std::size_t i = 0; i < regions_.size(); ++i) {
    const std::size_t c = owner_of[i];
    if (c == k_no_owner || !(whole[c].population > 0.0)) {
      continue;
    }
    const double share = clamp_low_zero(regions_[i].population) / whole[c].population;
    for (std::size_t g = 0; g < k_goods_count; ++g) {
      regions_[i].*k_stock[g] = whole[c].*k_stock[g] * share;
    }
  }
}

GoodsPosition goods_position(const WorldState& world, std::string_view country,
                             std::size_t good) noexcept {
  GoodsPosition out;
  const CountryState* owner = world.find_country(country);
  if (owner == nullptr || good >= k_goods_count) {
    return out;
  }
  for (const auto& region : world.regions()) {
    if (region.country != owner->id || region.rebelling) {
      continue;
    }
    out.use += region_use(region)[good];
    out.stock += clamp_low_zero(region.*k_stock[good]);
    out.output += region_output(region, *owner, world.forces())[good];
  }
  return out;
}

double army_reference_stock(const RegionState& region, double RegionState::*stock) noexcept {
  if (!region.goods_yield_set) {
    return EconomyParams::k_default_resource_stock;
  }
  const PerGood use = region_use(region);
  for (std::size_t g = 0; g < k_goods_count; ++g) {
    if (stock == k_stock[g]) {
      return use[g];
    }
  }
  return EconomyParams::k_default_resource_stock;
}

} // namespace gsg
