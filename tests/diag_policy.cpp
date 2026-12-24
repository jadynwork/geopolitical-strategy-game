// Plays fixed budget strategies on a real new game and prints how each one
// leaves the country, next to a government that changes nothing. Measurement
// only: it answers "is this strategy a free win?" (DECISIONS.md D-073).
//
// Usage: gsg_diag_policy [--years N] [--only strategy] [ISO...]

#include "gsg/data/loader.hpp"
#include "gsg/data/statistics.hpp"
#include "gsg/sim/forces.hpp"
#include "gsg/sim/politics.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/sim/world_state.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#ifndef GSG_BENCH_WORLD_DIR
#define GSG_BENCH_WORLD_DIR "data/world/roster"
#endif

namespace fs = std::filesystem;

namespace {

struct Pack {
  gsg::data::WorldData world;
  std::vector<gsg::data::StatRow> rows;
  std::shared_ptr<const gsg::RegionMap> map;
};

using Play = std::function<void(gsg::WorldState&, const std::string&, int day)>;

struct Strategy {
  const char* name;
  Play play;
};

void programs(gsg::WorldState& w, const std::string& id, double level) {
  w.set_education_investment(id, level);
  w.set_healthcare_investment(id, level);
  w.set_infrastructure_investment(id, level);
  w.set_research_spending(id, level);
  w.set_agriculture_spending(id, level);
  w.set_energy_spending(id, level);
  w.set_materials_spending(id, level);
}

/// Three lean years that pay the debt, then high taxes and heavy spending.
Play squeeze_then_boom(double lean_tax, double lean_spend, double boom_tax) {
  return [=](gsg::WorldState& w, const std::string& id, int day) {
    if (day == 0) {
      w.set_debt_repayment(id, 1.0);
      w.set_tax_rate(id, lean_tax);
      w.set_spending_level(id, lean_spend);
      programs(w, id, 0.0);
    } else if (day == 3 * 365) {
      w.set_debt_repayment(id, 0.0);
      w.set_tax_rate(id, boom_tax);
      w.set_spending_level(id, 0.7);
      programs(w, id, 0.6);
    }
  };
}

const std::vector<Strategy> k_strategies{
    {"nothing", [](gsg::WorldState&, const std::string&, int) {}},
    {"squeeze", squeeze_then_boom(0.5, 0.3, 0.7)},
    {"squeeze+tax", squeeze_then_boom(0.7, 0.3, 0.7)},
    {"extreme", squeeze_then_boom(0.8, 0.15, 0.8)},
    {"tax only", [](gsg::WorldState& w, const std::string& id, int day) {
       if (day == 0) w.set_tax_rate(id, 0.7);
     }},
    {"careful", [](gsg::WorldState& w, const std::string& id, int day) {
       // A step a quarter, up to a moderate surplus, programs kept.
       if (day % 91 == 0 && day <= 364) {
         w.set_tax_rate(id, 0.5 + 0.02 * (1 + day / 91));
         w.set_spending_level(id, 0.5 - 0.01 * (1 + day / 91));
       }
     }},
};

std::string run(const Pack& pack, const std::string& id, const Strategy& s, int years) {
  auto sim = std::make_unique<gsg::Simulation>(gsg::SimulationConfig{});
  sim->load_world_data(pack.world);
  auto& w = sim->world();
  (void)w.seed_external_sector(pack.rows);
  (void)w.seed_starting_programs(pack.rows);
  if (!w.set_player_country(id)) return "unknown country " + id + "\n";
  w.forces().set_map(pack.map);
  (void)w.seed_goods_output(*pack.map);
  gsg::seed_starting_forces(w);
  char line[256];
  std::string out;
  double gdp0 = 0;
  int lost = 0, coups = 0;
  std::uint64_t seen = 0;
  for (int day = 0; day <= years * 365; ++day) {
    const auto* c = w.find_country(id);
    if (day % 365 == 0) {
      double gdp = 0, unrest = 0, top = 0;
      int n = 0, rebels = 0;
      for (const auto& r : w.regions()) {
        if (r.country != id) continue;
        if (!r.rebelling) gdp += r.gdp;
        rebels += r.rebelling;
        unrest += r.unrest;
        top = std::max(top, r.unrest);
        ++n;
      }
      if (day == 0) gdp0 = gdp;
      std::snprintf(line, sizeof line,
                    "%s %-11s y%-2d gdp %5.1f%% debt %5.1f%% cash %5.1f%% balance %+5.1f%% rate %4.1f%% "
                    "appr %.2f unrest %.2f/%.2f trust %.2f ind %.2f regions %d rebel %d voted_out %d coups %d\n",
                    id.c_str(), s.name, day / 365, 100 * gdp / gdp0, 100 * c->debt / gdp,
                    100 * c->treasury / gdp, 100 * c->period.budget_balance * 365 / gdp,
                    100 * c->interest_rate, c->approval, n ? unrest / n : 0, top,
                    c->inertia.institutional_trust, c->inertia.industrial_depth, n, rebels, lost, coups);
      out += line;
    }
    s.play(w, id, day);
    sim->tick_one_day();
    for (const auto& e : w.politics_events()) {
      if (e.country != id || e.day <= seen) continue;
      lost += e.kind == gsg::PoliticsEventKind::ElectionLost;
      coups += e.kind == gsg::PoliticsEventKind::Coup;
    }
    for (const auto& e : w.politics_events()) seen = std::max(seen, e.day);
  }
  return out;
}

} // namespace

int main(int argc, char** argv) {
  int years = 6;
  std::string only;
  std::vector<std::string> ids;
  for (int i = 1; i < argc; ++i) {
    if (!std::strcmp(argv[i], "--years") && i + 1 < argc) years = std::atoi(argv[++i]);
    else if (!std::strcmp(argv[i], "--only") && i + 1 < argc) only = argv[++i];
    else ids.emplace_back(argv[i]);
  }
  if (ids.empty()) ids = {"CUB", "FRA"};
  const fs::path root = GSG_BENCH_WORLD_DIR;
  const auto loaded = gsg::data::load_world((root / "countries.gsd").string(),
                                            (root / "regions.gsd").string());
  if (!loaded.ok()) { std::fprintf(stderr, "load failed\n"); return 2; }
  Pack pack;
  pack.world = *loaded.world;
  std::string error;
  pack.rows = gsg::data::load_statistics_file(
      (root.parent_path() / "statistics" / "indicators.csv").string(), error);
  pack.map = gsg::load_region_map((root / "region_geo.csv").string());
  std::vector<std::string> results(ids.size() * k_strategies.size());
  std::vector<std::thread> pool;
  for (std::size_t i = 0; i < ids.size(); ++i)
    for (std::size_t k = 0; k < k_strategies.size(); ++k)
      if (only.empty() || only == k_strategies[k].name) pool.emplace_back([&, i, k] {
        results[i * k_strategies.size() + k] = run(pack, ids[i], k_strategies[k], years);
      });
  for (auto& t : pool) t.join();
  for (const auto& r : results) if (!r.empty()) std::printf("%s\n", r.c_str());
  return 0;
}
