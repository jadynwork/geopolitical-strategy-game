// Population, resource stocks and international goods trade.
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

void WorldState::apply_population_day() noexcept {
  for (auto& region : regions_) {
    const double unrest = clamp01(region.unrest);
    double growth =
        region.population * EconomyParams::k_population_growth_rate * (1.0 - unrest);
    if (region.healthcare < EconomyParams::k_healthcare_low_threshold) {
      growth *= EconomyParams::k_healthcare_low_growth_factor;
    }
    region.population = clamp_low_zero(region.population + growth);
  }
}

void WorldState::apply_resources_day() noexcept {
  // 1) Differentiated regional production (non-rebelling), then consumption.
  for (auto& region : regions_) {
    const auto* country = find_country(region.country);
    const double agri =
        country != nullptr ? clamp01(country->agriculture_spending) : 0.0;
    const double energy_spend =
        country != nullptr ? clamp01(country->energy_spending) : 0.0;
    const double materials_spend =
        country != nullptr ? clamp01(country->materials_spending) : 0.0;
    const double research_level =
        country != nullptr ? clamp_low_zero(country->research_level) : 0.0;

    const double food_use =
        region.population * EconomyParams::k_food_consumption_per_population;
    const double energy_use =
        region.population * EconomyParams::k_energy_consumption_per_population;
    const double materials_use =
        region.population * EconomyParams::k_materials_consumption_per_population;

    if (!region.rebelling) {
      const double infra = clamp01(region.infrastructure);
      const double prod_factor =
          (EconomyParams::k_placeholder_region_production > 0.0
               ? region.production / EconomyParams::k_placeholder_region_production
               : 0.0) *
          (0.5 + infra) *
          (1.0 + EconomyParams::k_research_production_factor * research_level);
      const double input_scale =
          1.0 - EconomyParams::k_shortage_output_cut * (1.0 - resource_input_coverage(region));
      const double food_out =
          food_use * prod_factor * input_scale *
          (1.0 + EconomyParams::k_resource_primary_boost * agri +
           EconomyParams::k_resource_secondary_boost * energy_spend +
           EconomyParams::k_resource_secondary_boost * materials_spend);
      const double energy_out =
          energy_use * prod_factor * input_scale *
          (1.0 + EconomyParams::k_resource_primary_boost * energy_spend +
           EconomyParams::k_resource_secondary_boost * agri +
           EconomyParams::k_resource_secondary_boost * materials_spend);
      const double materials_out =
          materials_use * prod_factor * input_scale *
          (1.0 + EconomyParams::k_resource_primary_boost * materials_spend +
           EconomyParams::k_resource_secondary_boost * agri +
           EconomyParams::k_resource_secondary_boost * energy_spend);
      region.food = clamp_low_zero(region.food + food_out);
      region.energy = clamp_low_zero(region.energy + energy_out);
      region.materials = clamp_low_zero(region.materials + materials_out);
    }

    region.food = clamp_low_zero(region.food - food_use);
    region.energy = clamp_low_zero(region.energy - energy_use);
    region.materials = clamp_low_zero(region.materials - materials_use);
  }

  // 2) Domestic sharing within each country (non-rebelling only).
  auto share_one = [this](double RegionState::*stock_member,
                          double (*use_of)(const RegionState&)) {
    for (const auto& country : countries_) {
      std::vector<std::size_t> idxs;
      idxs.reserve(regions_.size());
      for (std::size_t i = 0; i < regions_.size(); ++i) {
        if (regions_[i].country == country.id && !regions_[i].rebelling) {
          idxs.push_back(i);
        }
      }
      for (const std::size_t recv : idxs) {
        const double reserve =
            use_of(regions_[recv]) * EconomyParams::k_resource_shortage_coverage_days;
        double need = reserve - regions_[recv].*stock_member;
        if (need <= 0.0) {
          continue;
        }
        for (const std::size_t don : idxs) {
          if (don == recv) {
            continue;
          }
          const double don_reserve =
              use_of(regions_[don]) * EconomyParams::k_resource_shortage_coverage_days;
          const double surplus = regions_[don].*stock_member - don_reserve;
          if (surplus <= 0.0) {
            continue;
          }
          const double x = surplus < need ? surplus : need;
          regions_[don].*stock_member =
              clamp_low_zero(regions_[don].*stock_member - x);
          regions_[recv].*stock_member =
              clamp_low_zero(regions_[recv].*stock_member + x);
          need -= x;
          if (need <= 0.0) {
            break;
          }
        }
      }
    }
  };
  share_one(&RegionState::food, [](const RegionState& r) {
    return r.population * EconomyParams::k_food_consumption_per_population;
  });
  share_one(&RegionState::energy, [](const RegionState& r) {
    return r.population * EconomyParams::k_energy_consumption_per_population;
  });
  share_one(&RegionState::materials, [](const RegionState& r) {
    return r.population * EconomyParams::k_materials_consumption_per_population;
  });

  // 3) International trade for remaining shortages.
  apply_international_trade_day();

  // 4) Shortage / empty penalties after sharing + trade.
  for (auto& region : regions_) {
    const double food_use =
        region.population * EconomyParams::k_food_consumption_per_population;
    const double food_before = region.unrest;
    if (region.food == 0.0) {
      region.unrest = clamp01(region.unrest + EconomyParams::k_food_empty_unrest);
    } else {
      const double food_reserve =
          food_use * EconomyParams::k_resource_shortage_coverage_days;
      if (food_reserve > 0.0 && region.food < food_reserve) {
        const double severity = 1.0 - (region.food / food_reserve);
        region.unrest = clamp01(
            region.unrest + EconomyParams::k_food_shortage_unrest * severity);
      }
    }
    note_unrest(region, UnrestCause::FoodShortage, food_before);
  }
  apply_resource_gdp_penalties_day();
}

namespace {

[[nodiscard]] double trade_prod_cap(const RegionState& region, double research) noexcept {
  const double output =
      (EconomyParams::k_placeholder_region_production > 0.0
           ? clamp_low_zero(region.production) /
                 EconomyParams::k_placeholder_region_production
           : 0.0) *
      (0.5 + clamp01(region.infrastructure)) *
      (1.0 + EconomyParams::k_research_production_factor * clamp_low_zero(research));
  return output > 1.0 ? 1.0 : output;
}

} // namespace

double domestic_price_factor(double stock, double reserve) noexcept {
  if (!(reserve > 0.0)) {
    return 1.0;
  }
  const double held = stock > 0.0 ? stock : 0.0;
  const double coverage = held / reserve;
  if (coverage < 1.0) {
    return 1.0 + EconomyParams::k_domestic_shortage_price * (1.0 - coverage);
  }
  const double extra = coverage - 1.0;
  const double glut = extra / (1.0 + extra);
  return 1.0 - EconomyParams::k_domestic_surplus_ease * glut;
}

double trade_unit_price(double base_price, double consumption_per_population,
                        const RegionState& buyer, double buyer_stock, double buyer_research,
                        const RegionState& seller, double seller_stock, double seller_research,
                        double relation) noexcept {
  if (base_price <= 0.0) {
    return 0.0;
  }
  const double buyer_reserve = clamp_low_zero(buyer.population) * consumption_per_population *
                               EconomyParams::k_resource_shortage_coverage_days;
  double severity = 1.0;
  if (buyer_reserve > 0.0) {
    double gap = buyer_reserve - clamp_low_zero(buyer_stock);
    if (gap < 0.0) {
      gap = 0.0;
    }
    severity = gap / buyer_reserve;
    if (severity > 1.0) {
      severity = 1.0;
    }
  }
  const double buyer_prod = trade_prod_cap(buyer, buyer_research);
  const double buyer_factor =
      1.0 + EconomyParams::k_trade_shortage_premium * severity *
                (1.0 + EconomyParams::k_trade_import_dependence * (1.0 - buyer_prod));

  const double seller_reserve = clamp_low_zero(seller.population) * consumption_per_population *
                                EconomyParams::k_resource_shortage_coverage_days;
  double glut = 0.0;
  if (seller_reserve > 0.0) {
    const double surplus = clamp_low_zero(seller_stock) - seller_reserve;
    if (surplus > 0.0) {
      const double abundance = surplus / seller_reserve;
      glut = abundance / (1.0 + abundance);
    }
  } else if (seller_stock > 0.0) {
    glut = 1.0;
  }
  const double seller_prod = trade_prod_cap(seller, seller_research);
  const double seller_factor =
      1.0 / (1.0 + EconomyParams::k_trade_surplus_discount * glut *
                       (1.0 + EconomyParams::k_trade_export_ease * seller_prod));

  const double relation_factor =
      1.0 - EconomyParams::k_trade_relation_discount * relation;
  double factor = buyer_factor * seller_factor * relation_factor;
  if (factor < EconomyParams::k_trade_price_min_factor) {
    factor = EconomyParams::k_trade_price_min_factor;
  }
  if (factor > EconomyParams::k_trade_price_max_factor) {
    factor = EconomyParams::k_trade_price_max_factor;
  }
  return base_price * factor;
}

void WorldState::apply_international_trade_day() noexcept {
  for (auto& country : countries_) {
    country.last_trade_balance = 0.0;
    country.period.trade = 0.0;
    country.period.deals = 0.0;
    country.period.trade_borrowing = 0.0;
    country.last_food_exported = 0.0;
    country.last_food_imported = 0.0;
    country.last_energy_exported = 0.0;
    country.last_energy_imported = 0.0;
    country.last_materials_exported = 0.0;
    country.last_materials_imported = 0.0;
  }

  auto pay = [](CountryState& buyer, CountryState& seller, double payment) {
    if (payment <= 0.0) {
      return;
    }
    // Stage 3: once a country keeps its budget in GDP units, resource trade
    // is settled by its private sector, not its treasury. The trade still
    // shows in the external balance and in GDP (net exports, prices).
    buyer.last_trade_balance -= payment;
    seller.last_trade_balance += payment;
    if (!seller.macro.fiscal_calibrated()) {
      seller.treasury = clamp_low_zero(seller.treasury + payment);
      seller.period.trade += payment;
    }
    if (buyer.macro.fiscal_calibrated()) {
      return;
    }
    if (buyer.treasury >= payment) {
      buyer.treasury -= payment;
      buyer.period.trade -= payment;
    } else {
      const double unpaid = payment - buyer.treasury;
      buyer.period.trade -= buyer.treasury;
      buyer.period.trade_borrowing += unpaid;
      buyer.debt = clamp_low_zero(buyer.debt + unpaid);
      buyer.treasury = 0.0;
    }
  };

  auto trade_one = [this, &pay](double RegionState::*stock_member, double consumption,
                                double base_price, double CountryState::*exported_member,
                                double CountryState::*imported_member) {
    const auto use_of = [consumption](const RegionState& region) {
      return region.population * consumption;
    };
    for (std::size_t bi = 0; bi < countries_.size(); ++bi) {
      for (std::size_t ri = 0; ri < regions_.size(); ++ri) {
        if (regions_[ri].country != countries_[bi].id || regions_[ri].rebelling) {
          continue;
        }
        const double reserve =
            use_of(regions_[ri]) * EconomyParams::k_resource_shortage_coverage_days;
        double need = reserve - regions_[ri].*stock_member;
        if (need <= 0.0) {
          continue;
        }
        for (std::size_t si = 0; si < countries_.size(); ++si) {
          if (si == bi) {
            continue;
          }
          if (trade_blocked_between(bi, si)) {
            continue;
          }
          for (std::size_t di = 0; di < regions_.size(); ++di) {
            if (regions_[di].country != countries_[si].id ||
                regions_[di].rebelling) {
              continue;
            }
            const double don_reserve =
                use_of(regions_[di]) * EconomyParams::k_resource_shortage_coverage_days;
            const double surplus = regions_[di].*stock_member - don_reserve;
            if (surplus <= 0.0) {
              continue;
            }
            const double x = surplus < need ? surplus : need;
            const std::size_t pair = pair_index(bi, si, countries_.size());
            double relation =
                pair < relations_.size() ? relations_[pair] : EconomyParams::k_default_relation;
            if (pair < trade_pacts_.size() && trade_pacts_[pair] != 0) {
              relation += EconomyParams::k_pact_price_bonus;
            }
            const double price = trade_unit_price(
                base_price, consumption, regions_[ri], regions_[ri].*stock_member,
                countries_[bi].research_level, regions_[di], regions_[di].*stock_member,
                countries_[si].research_level, relation);
            const double payment = x * price;
            regions_[di].*stock_member =
                clamp_low_zero(regions_[di].*stock_member - x);
            regions_[ri].*stock_member =
                clamp_low_zero(regions_[ri].*stock_member + x);
            pay(countries_[bi], countries_[si], payment);
            countries_[si].*exported_member =
                clamp_low_zero(countries_[si].*exported_member + x);
            countries_[bi].*imported_member =
                clamp_low_zero(countries_[bi].*imported_member + x);
            need -= x;
            if (need <= 0.0) {
              break;
            }
          }
          if (need <= 0.0) {
            break;
          }
        }
      }
    }
  };

  trade_one(&RegionState::food, EconomyParams::k_food_consumption_per_population,
            EconomyParams::k_trade_food_price, &CountryState::last_food_exported,
            &CountryState::last_food_imported);
  trade_one(&RegionState::energy, EconomyParams::k_energy_consumption_per_population,
            EconomyParams::k_trade_energy_price, &CountryState::last_energy_exported,
            &CountryState::last_energy_imported);
  trade_one(&RegionState::materials, EconomyParams::k_materials_consumption_per_population,
            EconomyParams::k_trade_materials_price, &CountryState::last_materials_exported,
            &CountryState::last_materials_imported);
  apply_trade_pacts_day();
}

void WorldState::apply_resource_gdp_penalties_day() noexcept {
  for (auto& country : countries_) {
    country.period.gdp_energy = 0.0;
    country.period.gdp_materials = 0.0;
    country.period.gdp_food_price = 0.0;
    country.period.gdp_energy_price = 0.0;
    country.period.gdp_materials_price = 0.0;
    country.period.gdp_net_exports = 0.0;
    country.period.net_exports = 0.0;
    country.period.net_exports_borrowing = 0.0;
    country.goods_exports = 0.0;
    country.goods_imports = 0.0;
    country.domestic_food_price = 0.0;
    country.domestic_energy_price = 0.0;
    country.domestic_materials_price = 0.0;
  }
  for (auto& region : regions_) {
    const double before = region.gdp;
    double energy_hit = 0.0;
    const double energy_consumed =
        region.population * EconomyParams::k_energy_consumption_per_population;
    const double energy_shortage_stock =
        energy_consumed * EconomyParams::k_resource_shortage_coverage_days;
    if (region.energy == 0.0) {
      energy_hit = before * EconomyParams::k_gdp_energy_empty_penalty_rate;
    } else if (energy_shortage_stock > 0.0 && region.energy < energy_shortage_stock) {
      const double severity = 1.0 - (region.energy / energy_shortage_stock);
      energy_hit = before * EconomyParams::k_gdp_energy_shortage_penalty_rate * severity;
    }
    double materials_hit = 0.0;
    const double materials_consumed =
        region.population * EconomyParams::k_materials_consumption_per_population;
    const double materials_shortage_stock =
        materials_consumed * EconomyParams::k_resource_shortage_coverage_days;
    if (region.materials == 0.0) {
      materials_hit = before * EconomyParams::k_gdp_materials_empty_penalty_rate;
    } else if (materials_shortage_stock > 0.0 &&
               region.materials < materials_shortage_stock) {
      const double severity = 1.0 - (region.materials / materials_shortage_stock);
      materials_hit =
          before * EconomyParams::k_gdp_materials_shortage_penalty_rate * severity;
    }
    const double next = clamp_low_zero(before - energy_hit - materials_hit);
    const double actual_loss = before - next;
    const double raw_loss = energy_hit + materials_hit;
    if (raw_loss > 0.0 && actual_loss != raw_loss) {
      const double scale = actual_loss / raw_loss;
      energy_hit *= scale;
      materials_hit *= scale;
    }
    region.gdp = next;
    if (auto* owner = find_country(region.country)) {
      owner->period.gdp_energy -= energy_hit;
      owner->period.gdp_materials -= materials_hit;
    }

    const double food_reserve =
        region.population * EconomyParams::k_food_consumption_per_population *
        EconomyParams::k_resource_shortage_coverage_days;
    const double food_price = domestic_price_factor(region.food, food_reserve);
    const double energy_price = domestic_price_factor(region.energy, energy_shortage_stock);
    const double materials_price =
        domestic_price_factor(region.materials, materials_shortage_stock);
    const auto price_delta = [](double gdp, double price) noexcept {
      if (price > 1.0) {
        return -gdp * EconomyParams::k_gdp_domestic_price_rate * (price - 1.0);
      }
      if (price < 1.0) {
        return gdp * EconomyParams::k_gdp_domestic_price_rate * (1.0 - price);
      }
      return 0.0;
    };
    double food_delta = price_delta(region.gdp, food_price);
    double energy_delta = price_delta(region.gdp, energy_price);
    double materials_delta = price_delta(region.gdp, materials_price);
    const double priced = clamp_low_zero(region.gdp + food_delta + energy_delta + materials_delta);
    const double raw_price = food_delta + energy_delta + materials_delta;
    const double actual_price = priced - region.gdp;
    if (raw_price < 0.0 && actual_price != raw_price) {
      const double scale = actual_price / raw_price;
      food_delta *= scale;
      energy_delta *= scale;
      materials_delta *= scale;
    }
    region.gdp = priced;

    CountryState* owner = find_country(region.country);
    const GoodsTrade trade = compute_goods_trade(region, owner);
    double trade_delta = EconomyParams::k_net_export_rate * trade.net();
    const double traded = clamp_low_zero(region.gdp + trade_delta);
    const double actual_trade = traded - region.gdp;
    if (actual_trade != trade_delta) {
      trade_delta = actual_trade;
    }
    region.gdp = traded;
    if (region.gdp_at_day_start > 0.0) {
      note_gdp_drop(region);
    }
    if (owner != nullptr) {
      owner->goods_exports += trade.exports;
      owner->goods_imports += trade.imports;
      owner->period.gdp_net_exports += trade_delta;
      owner->period.gdp_food_price += food_delta;
      owner->period.gdp_energy_price += energy_delta;
      owner->period.gdp_materials_price += materials_delta;
      const double weight = region.population > 0.0 ? region.population : 0.0;
      owner->domestic_food_price += food_price * weight;
      owner->domestic_energy_price += energy_price * weight;
      owner->domestic_materials_price += materials_price * weight;
    }
    write_sector_output(region, owner);
  }
  for (auto& country : countries_) {
    // Stage 3: goods trade is private once the budget is in GDP units; it
    // still moves GDP through the net_exports line above.
    if (country.macro.fiscal_calibrated()) {
      continue;
    }
    const double cash =
        EconomyParams::k_net_export_rate * (country.goods_exports - country.goods_imports);
    if (cash > 0.0) {
      country.treasury += cash;
      country.period.net_exports = cash;
    } else if (cash < 0.0) {
      const double bill = -cash;
      if (country.treasury >= bill) {
        country.treasury -= bill;
        country.period.net_exports = -bill;
      } else {
        const double paid = country.treasury > 0.0 ? country.treasury : 0.0;
        country.period.net_exports = -paid;
        country.period.net_exports_borrowing = bill - paid;
        country.debt = clamp_low_zero(country.debt + country.period.net_exports_borrowing);
        country.treasury = 0.0;
      }
    }
  }
  for (auto& country : countries_) {
    double weight = 0.0;
    for (const auto& region : regions_) {
      if (region.country == country.id && region.population > 0.0) {
        weight += region.population;
      }
    }
    if (weight > 0.0) {
      country.domestic_food_price /= weight;
      country.domestic_energy_price /= weight;
      country.domestic_materials_price /= weight;
    } else {
      country.domestic_food_price = 1.0;
      country.domestic_energy_price = 1.0;
      country.domestic_materials_price = 1.0;
    }
  }
}

} // namespace gsg
