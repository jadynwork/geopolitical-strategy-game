// Benchmark for KI-006: cost of WorldState::apply_international_trade_day on the
// real roster world. Measurement only: it never changes simulation code or behaviour.
//
// Two passes over the same seed and world:
//   1. reference: Simulation::tick_one_day(), timed per day (the real day step).
//   2. phases:    the same day replayed phase by phase through WorldState's public
//                 apply_*_day functions, in advance_day's order, each phase timed.
//                 apply_resources_day is split: its steps 1-2 and 4 are mirrored
//                 here so the real apply_international_trade_day (step 3) can be
//                 called and timed alone, on the exact state it sees in the game.
// Both passes must end with the same fingerprint (FNV-1a 64 of serialize_simulation),
// which also proves the phase replay matches advance_day exactly.
//
// Usage: gsg_bench_trade [--days N] [--seed S] [--world DIR]

#include "gsg/data/loader.hpp"
#include "gsg/sim/save.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/sim/world_state.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

#ifndef GSG_BENCH_WORLD_DIR
#define GSG_BENCH_WORLD_DIR "data/world/roster"
#endif

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

namespace {

double ms_since(Clock::time_point t0) {
  return std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
}

std::uint64_t fnv1a64(std::string_view text) {
  std::uint64_t h = 0xcbf29ce484222325ULL;
  for (const unsigned char c : text) {
    h ^= c;
    h *= 0x100000001b3ULL;
  }
  return h;
}

std::string fingerprint(const gsg::Simulation& sim) {
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%016llx",
                static_cast<unsigned long long>(fnv1a64(gsg::serialize_simulation(sim))));
  return buf;
}

double clamp01(double v) { return v < 0.0 ? 0.0 : (v > 1.0 ? 1.0 : v); }

struct Stats {
  double mean{0.0};
  double median{0.0};
  double max{0.0};
  double sum{0.0};
};

Stats stats_of(std::vector<double> v) {
  Stats s;
  if (v.empty()) {
    return s;
  }
  for (const double x : v) {
    s.sum += x;
  }
  s.mean = s.sum / static_cast<double>(v.size());
  std::sort(v.begin(), v.end());
  s.median = v[v.size() / 2];
  s.max = v.back();
  return s;
}

// Needy (region, resource) pairs as apply_international_trade_day defines them.
std::size_t count_needy(const gsg::WorldState& w) {
  using P = gsg::EconomyParams;
  std::size_t n = 0;
  for (const auto& r : w.regions()) {
    if (r.rebelling) {
      continue;
    }
    const double cover = P::k_resource_shortage_coverage_days;
    n += (r.population * P::k_food_consumption_per_population * cover - r.food > 0.0);
    n += (r.population * P::k_energy_consumption_per_population * cover - r.energy > 0.0);
    n += (r.population * P::k_materials_consumption_per_population * cover - r.materials >
          0.0);
  }
  return n;
}

double clamp_low_zero(double v) { return v < 0.0 ? 0.0 : v; }

// Copy of the file-local resource_input_coverage in src/sim/src/world_state.cpp.
double resource_input_coverage(const gsg::RegionState& region) {
  using P = gsg::EconomyParams;
  const auto cover = [](double stock, double use) {
    const double reserve = use * P::k_resource_shortage_coverage_days;
    if (!(reserve > 0.0)) {
      return 1.0;
    }
    const double held = stock > 0.0 ? stock : 0.0;
    double coverage = held / reserve;
    if (coverage > 1.0) {
      coverage = 1.0;
    }
    return coverage;
  };
  const double food = cover(region.food, region.population * P::k_food_consumption_per_population);
  const double energy =
      cover(region.energy, region.population * P::k_energy_consumption_per_population);
  const double materials =
      cover(region.materials, region.population * P::k_materials_consumption_per_population);
  return (food + energy + materials) / 3.0;
}

// Mirror of WorldState::apply_resources_day steps 1-2 (production/consumption, domestic
// sharing). Kept line-for-line with src/sim/src/world_state.cpp so the real
// apply_international_trade_day can be called and timed alone at its true point in the
// day. The end-of-run fingerprint check proves the mirror is exact; if the sim changes,
// the check fails loudly instead of measuring a different state.
void resources_pre_trade(gsg::WorldState& w) {
  using P = gsg::EconomyParams;
  for (auto& region : w.regions()) {
    const auto* country = w.find_country(region.country);
    const double agri = country != nullptr ? clamp01(country->agriculture_spending) : 0.0;
    const double energy_spend = country != nullptr ? clamp01(country->energy_spending) : 0.0;
    const double materials_spend =
        country != nullptr ? clamp01(country->materials_spending) : 0.0;
    const double research_level =
        country != nullptr ? clamp_low_zero(country->research_level) : 0.0;
    const double food_use = region.population * P::k_food_consumption_per_population;
    const double energy_use = region.population * P::k_energy_consumption_per_population;
    const double materials_use = region.population * P::k_materials_consumption_per_population;
    if (!region.rebelling) {
      const double infra = clamp01(region.infrastructure);
      const double prod_factor =
          (P::k_placeholder_region_production > 0.0
               ? region.production / P::k_placeholder_region_production
               : 0.0) *
          (0.5 + infra) * (1.0 + P::k_research_production_factor * research_level);
      const double input_scale =
          1.0 - P::k_shortage_output_cut * (1.0 - resource_input_coverage(region));
      const double food_out =
          food_use * prod_factor * input_scale *
          (1.0 + P::k_resource_primary_boost * agri +
           P::k_resource_secondary_boost * energy_spend +
           P::k_resource_secondary_boost * materials_spend);
      const double energy_out =
          energy_use * prod_factor * input_scale *
          (1.0 + P::k_resource_primary_boost * energy_spend +
           P::k_resource_secondary_boost * agri +
           P::k_resource_secondary_boost * materials_spend);
      const double materials_out =
          materials_use * prod_factor * input_scale *
          (1.0 + P::k_resource_primary_boost * materials_spend +
           P::k_resource_secondary_boost * agri +
           P::k_resource_secondary_boost * energy_spend);
      region.food = clamp_low_zero(region.food + food_out);
      region.energy = clamp_low_zero(region.energy + energy_out);
      region.materials = clamp_low_zero(region.materials + materials_out);
    }
    region.food = clamp_low_zero(region.food - food_use);
    region.energy = clamp_low_zero(region.energy - energy_use);
    region.materials = clamp_low_zero(region.materials - materials_use);
  }

  auto& regions = w.regions();
  const auto share_one = [&](double gsg::RegionState::*stock_member,
                             double (*use_of)(const gsg::RegionState&)) {
    for (const auto& country : w.countries()) {
      std::vector<std::size_t> idxs;
      idxs.reserve(regions.size());
      for (std::size_t i = 0; i < regions.size(); ++i) {
        if (regions[i].country == country.id && !regions[i].rebelling) {
          idxs.push_back(i);
        }
      }
      for (const std::size_t recv : idxs) {
        const double reserve = use_of(regions[recv]) * P::k_resource_shortage_coverage_days;
        double need = reserve - regions[recv].*stock_member;
        if (need <= 0.0) {
          continue;
        }
        for (const std::size_t don : idxs) {
          if (don == recv) {
            continue;
          }
          const double don_reserve = use_of(regions[don]) * P::k_resource_shortage_coverage_days;
          const double surplus = regions[don].*stock_member - don_reserve;
          if (surplus <= 0.0) {
            continue;
          }
          const double x = surplus < need ? surplus : need;
          regions[don].*stock_member = clamp_low_zero(regions[don].*stock_member - x);
          regions[recv].*stock_member = clamp_low_zero(regions[recv].*stock_member + x);
          need -= x;
          if (need <= 0.0) {
            break;
          }
        }
      }
    }
  };
  share_one(&gsg::RegionState::food, [](const gsg::RegionState& r) {
    return r.population * P::k_food_consumption_per_population;
  });
  share_one(&gsg::RegionState::energy, [](const gsg::RegionState& r) {
    return r.population * P::k_energy_consumption_per_population;
  });
  share_one(&gsg::RegionState::materials, [](const gsg::RegionState& r) {
    return r.population * P::k_materials_consumption_per_population;
  });
}

// Mirror of apply_resources_day step 4 (shortage unrest), then the real penalties call.
void resources_post_trade(gsg::WorldState& w) {
  using P = gsg::EconomyParams;
  for (auto& region : w.regions()) {
    const double food_use = region.population * P::k_food_consumption_per_population;
    if (region.food == 0.0) {
      region.unrest = clamp01(region.unrest + P::k_food_empty_unrest);
    } else {
      const double food_reserve = food_use * P::k_resource_shortage_coverage_days;
      if (food_reserve > 0.0 && region.food < food_reserve) {
        const double severity = 1.0 - (region.food / food_reserve);
        region.unrest = clamp01(region.unrest + P::k_food_shortage_unrest * severity);
      }
    }
  }
  w.apply_resource_gdp_penalties_day();
}

// Mirrors WorldState::advance_day (src/sim/src/world_state.cpp) phase by phase.
constexpr std::size_t k_phases = 18;
constexpr std::size_t k_trade_phase = 16;
constexpr std::array<const char*, k_phases> k_phase_names{
    "aid_reset+unrest_noise", "economy",   "stability",   "unemployment",
    "education",              "healthcare", "corruption", "approval",
    "inflation",              "interest_rate", "crime",   "gdp",
    "rebellion",              "population", "relations",  "resources:prod+share",
    "resources:TRADE",        "resources:unrest+penalty"};

void phased_day(gsg::Simulation& sim, std::array<double, k_phases>& t, double& trade_ms,
                std::size_t& needy) {
  auto& w = sim.world();
  auto& rng = sim.rng();
  sim.clock().tick_one_day();
  auto t0 = Clock::now();
  for (auto& c : w.countries()) {
    c.last_aid_sent = 0.0;
    c.last_aid_received = 0.0;
  }
  constexpr double k_span = 0.002;
  for (auto& r : w.regions()) {
    const double unit = static_cast<double>(rng.next_u32()) * (1.0 / 4294967296.0);
    r.unrest = clamp01(r.unrest + (unit - 0.5) * k_span);
  }
  t[0] += ms_since(t0);
  using F = void (gsg::WorldState::*)() noexcept;
  constexpr std::array<F, 14> fns{
      &gsg::WorldState::apply_economy_day,       &gsg::WorldState::apply_stability_day,
      &gsg::WorldState::apply_unemployment_day,  &gsg::WorldState::apply_education_day,
      &gsg::WorldState::apply_healthcare_day,    &gsg::WorldState::apply_corruption_day,
      &gsg::WorldState::apply_approval_day,      &gsg::WorldState::apply_inflation_day,
      &gsg::WorldState::apply_interest_rate_day, &gsg::WorldState::apply_crime_day,
      &gsg::WorldState::apply_gdp_day,           &gsg::WorldState::apply_rebellion_day,
      &gsg::WorldState::apply_population_day,    &gsg::WorldState::apply_relations_day};
  for (std::size_t i = 0; i < fns.size(); ++i) {
    t0 = Clock::now();
    (w.*fns[i])();
    t[i + 1] += ms_since(t0);
  }
  t0 = Clock::now();
  resources_pre_trade(w);
  t[15] += ms_since(t0);
  needy = count_needy(w);
  t0 = Clock::now();
  w.apply_international_trade_day();
  trade_ms = ms_since(t0);
  t[k_trade_phase] += trade_ms;
  t0 = Clock::now();
  resources_post_trade(w);
  t[17] += ms_since(t0);
}

} // namespace

int main(int argc, char** argv) {
  std::uint64_t days = 365;
  std::uint64_t seed = 0xC0FFEEULL;
  fs::path world_dir{GSG_BENCH_WORLD_DIR};
  for (int i = 1; i < argc; ++i) {
    const std::string_view a{argv[i]};
    if (a == "--days" && i + 1 < argc) {
      days = std::stoull(argv[++i]);
    } else if (a == "--seed" && i + 1 < argc) {
      seed = std::stoull(argv[++i]);
    } else if (a == "--world" && i + 1 < argc) {
      world_dir = argv[++i];
    } else {
      std::cerr << "Usage: " << argv[0] << " [--days N] [--seed S] [--world DIR]\n";
      return 2;
    }
  }

  const auto loaded = gsg::data::load_world((world_dir / "countries.gsd").string(),
                                            (world_dir / "regions.gsd").string());
  if (!loaded.ok()) {
    std::cerr << "Failed to load world from " << world_dir << '\n';
    for (const auto& err : loaded.errors) {
      std::cerr << "  " << gsg::data::format_error(err) << '\n';
    }
    return 1;
  }
  gsg::SimulationConfig config{};
  config.rng_seed = seed;

  const std::uint64_t checkpoint = days < 30 ? days : 30;

  // Pass 1: reference day step.
  gsg::Simulation ref{config};
  ref.load_world_data(*loaded.world);
  std::cout << "world=" << world_dir.string() << " countries=" << ref.world().country_count()
            << " regions=" << ref.world().region_count() << " seed=" << seed
            << " days=" << days << '\n';
  std::vector<double> day_ms;
  std::string ref_fp_cp;
  std::size_t countries_cp = 0;
  for (std::uint64_t d = 1; d <= days; ++d) {
    const auto t0 = Clock::now();
    ref.tick_one_day();
    day_ms.push_back(ms_since(t0));
    if (d == checkpoint) {
      ref_fp_cp = fingerprint(ref);
      countries_cp = ref.world().country_count();
    }
  }
  const std::string ref_fp = fingerprint(ref);

  // Pass 2: phase replay with the real trade call timed alone.
  gsg::Simulation ph{config};
  ph.load_world_data(*loaded.world);
  std::array<double, k_phases> phase_ms{};
  std::vector<double> trade_ms;
  std::size_t needy_sum = 0;
  std::size_t needy_max = 0;
  std::string ph_fp_cp;
  for (std::uint64_t d = 1; d <= days; ++d) {
    double tm = 0.0;
    std::size_t needy = 0;
    phased_day(ph, phase_ms, tm, needy);
    trade_ms.push_back(tm);
    needy_sum += needy;
    needy_max = std::max(needy_max, needy);
    if (d == checkpoint) {
      ph_fp_cp = fingerprint(ph);
    }
  }
  const std::string ph_fp = fingerprint(ph);

  const auto print_window = [&](std::uint64_t n) {
    const std::vector<double> dw(day_ms.begin(), day_ms.begin() + static_cast<long long>(n));
    const std::vector<double> tw(trade_ms.begin(),
                                 trade_ms.begin() + static_cast<long long>(n));
    const Stats ds = stats_of(dw);
    const Stats ts = stats_of(tw);
    std::printf("days 1-%llu: day_step ms/day mean=%.3f median=%.3f max=%.3f total=%.1f\n",
                static_cast<unsigned long long>(n), ds.mean, ds.median, ds.max, ds.sum);
    std::printf("days 1-%llu: trade_step ms/day mean=%.3f median=%.3f max=%.3f\n",
                static_cast<unsigned long long>(n), ts.mean, ts.median, ts.max);
  };
  print_window(checkpoint);
  if (days != checkpoint) {
    print_window(days);
  }

  double phase_total = 0.0;
  for (const double x : phase_ms) {
    phase_total += x;
  }
  std::printf("phase breakdown over %llu days (ms/day, share):\n",
              static_cast<unsigned long long>(days));
  for (std::size_t i = 0; i < phase_ms.size(); ++i) {
    std::printf("  %-24s %9.3f  %5.1f%%\n", k_phase_names[i],
                phase_ms[i] / static_cast<double>(days),
                phase_total > 0.0 ? 100.0 * phase_ms[i] / phase_total : 0.0);
  }
  std::printf("needy (region,resource) pairs entering trade: mean=%.1f max=%zu\n",
              static_cast<double>(needy_sum) / static_cast<double>(days), needy_max);

  std::cout << "countries day " << checkpoint << ": " << countries_cp << ", day " << days
            << ": " << ref.world().country_count() << '\n';
  std::cout << "fingerprint day " << checkpoint << ": " << ref_fp_cp << '\n';
  std::cout << "fingerprint day " << days << ": " << ref_fp << '\n';
  if (ref_fp != ph_fp || ref_fp_cp != ph_fp_cp) {
    std::cerr << "MISMATCH: phase replay fingerprint " << ph_fp_cp << " / " << ph_fp
              << " differs from reference\n";
    return 3;
  }
  std::cout << "phase replay fingerprint matches reference\n";
  return 0;
}
