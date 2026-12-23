#include "proof.hpp"

#include "gsg/data/loader.hpp"
#include "gsg/data/statistics.hpp"
#include "gsg/sim/assessment.hpp"
#include "gsg/sim/forces.hpp"
#include "gsg/sim/inertia.hpp"
#include "gsg/sim/report.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/sim/world_state.hpp"

#include <algorithm>
#include <functional>
#include <array>
#include <cmath>
#include <cstdio>
#include <future>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace gsg::proof {
namespace {

// ---------------------------------------------------------------- switches
// Each group turns on when the RFC phase that makes it true has merged.
constexpr bool k_check_stocks = true;       // P2a stocks and pipelines
constexpr bool k_check_persistence = true;  // P2a level channel
constexpr bool k_check_flows = true;        // P2e smaller demand flows
constexpr bool k_check_mass = true;         // P2b mass and agility (with P2e)
constexpr bool k_check_bandwidth = true;    // P2e bandwidth and ratchets
constexpr bool k_check_ai = true;           // P2f AI gravity

constexpr int k_days = 1460;

// ---------------------------------------------------------------- levers

enum class Lever {
  Education,
  Healthcare,
  Research,
  Infrastructure,
  Stability,
  Agriculture,
  Energy,
  Materials,
  Military,
};

[[nodiscard]] double& lever_ref(CountryState& c, Lever lever) {
  switch (lever) {
  case Lever::Education: return c.education_investment;
  case Lever::Healthcare: return c.healthcare_investment;
  case Lever::Research: return c.research_spending;
  case Lever::Infrastructure: return c.infrastructure_investment;
  case Lever::Stability: return c.stability_spending;
  case Lever::Agriculture: return c.agriculture_spending;
  case Lever::Energy: return c.energy_spending;
  case Lever::Materials: return c.materials_spending;
  case Lever::Military: return c.military_spending;
  }
  return c.education_investment;
}

/// On `day`, set `lever` to `value`, or to its starting level plus `value`
/// when `relative`.
struct Step {
  int day = 0;
  Lever lever = Lever::Education;
  double value = 0.0;
  bool relative = false;
  bool back_to_start = false;
  /// When set, the step enacts this law instead, on its day or on the first
  /// later day the rules allow (capital and cooldown).
  std::string law;
};
using Plan = std::vector<Step>;

[[nodiscard]] Plan raise(int day, std::initializer_list<std::pair<Lever, double>> levers) {
  Plan plan;
  for (const auto& [lever, delta] : levers) {
    plan.push_back({day, lever, delta, true, false, {}});
  }
  return plan;
}

[[nodiscard]] Plan set_to(int day, std::initializer_list<std::pair<Lever, double>> levers) {
  Plan plan;
  for (const auto& [lever, value] : levers) {
    plan.push_back({day, lever, value, false, false, {}});
  }
  return plan;
}

[[nodiscard]] Plan back_to_start(int day, std::initializer_list<Lever> levers) {
  Plan plan;
  for (const auto lever : levers) {
    plan.push_back({day, lever, 0.0, false, true, {}});
  }
  return plan;
}

[[nodiscard]] Plan enact(int day, std::initializer_list<const char*> laws) {
  Plan plan;
  for (const char* law : laws) {
    Step step;
    step.day = day;
    step.law = law;
    plan.push_back(step);
  }
  return plan;
}

[[nodiscard]] Plan join(std::initializer_list<Plan> plans) {
  Plan all;
  for (const auto& p : plans) {
    all.insert(all.end(), p.begin(), p.end());
  }
  return all;
}

// ---------------------------------------------------------------- new game

struct Pack {
  data::WorldData world;
  std::vector<data::StatRow> rows;
  std::shared_ptr<const RegionMap> map;
};

[[nodiscard]] std::optional<Pack> load_pack(const fs::path& world_dir) {
  const auto loaded = data::load_world((world_dir / "countries.gsd").string(),
                                       (world_dir / "regions.gsd").string());
  if (!loaded.ok()) {
    std::cerr << "proof: world data not loaded from " << world_dir << '\n';
    return std::nullopt;
  }
  Pack pack;
  pack.world = *loaded.world;
  std::string error;
  pack.rows = data::load_statistics_file(
      (world_dir.parent_path() / "statistics" / "indicators.csv").string(), error);
  if (!error.empty()) {
    std::cerr << "proof: statistics not loaded: " << error << '\n';
    return std::nullopt;
  }
  try {
    pack.map = load_region_map((world_dir / "region_geo.csv").string());
  } catch (const std::exception& ex) {
    std::cerr << "proof: region map not loaded: " << ex.what() << '\n';
    return std::nullopt;
  }
  return pack;
}

/// A new game exactly as the game and gsg_headless --forces start one. No
/// country is the player: every country, the one under test included, keeps
/// its AI government and AI army, so the country under test defends itself
/// in AI wars (#90) the same way in the control and the plan run. A plan pins
/// only the sliders it names (see `play`).
[[nodiscard]] std::unique_ptr<Simulation> new_game(const Pack& pack, std::uint64_t seed) {
  SimulationConfig config{};
  config.rng_seed = seed;
  auto sim = std::make_unique<Simulation>(config);
  sim->load_world_data(pack.world);
  (void)sim->world().seed_external_sector(pack.rows);
  (void)sim->world().seed_starting_programs(pack.rows);
  sim->world().forces().set_map(pack.map);
  (void)sim->world().seed_goods_output(*pack.map);
  seed_starting_forces(sim->world());
  return sim;
}

// ---------------------------------------------------------------- samples

struct Sample {
  double gdp = 0.0;
  double debt = 0.0;
  /// The debt brake's spending scale (D-014): it falls when the brake cuts.
  double cost_scale = 0.0;
  double military_spending = 0.0;
  /// Stage 6a supply factor and the sovereign risk premium (P4 shocks).
  double supply_factor = 1.0;
  double risk_premium = 0.0;
  /// Experience a company raised today would start with (S3 density).
  double new_company_experience = 0.0;
  InertiaSnapshot inertia{};
};

/// Something that happens to the world on a given day (a sanction, a debt
/// shock), in the plan run and its control alike.
struct Event {
  int day = 0;
  std::function<void(WorldState&)> apply;
};
using Events = std::vector<Event>;

struct Run {
  std::map<int, Sample> at;  // day -> sample
  std::vector<double> stance_toward;  // every country's stance toward the one under test, at the end
  std::vector<gsg::StanceReason> reason_toward;  // and why, from the assessment at the end
  std::vector<double> military;  // every country's military slider at the end
  std::size_t ai_wars = 0;
  /// Land neighbours at the end, and how many of them an attack would not pay
  /// for (the pure war-readiness check, no dice), alone and with `ally`.
  int neighbours = 0;
  int deterred = 0;
  int deterred_with_ally = 0;
};

[[nodiscard]] double owned_gdp(const WorldState& world, const std::string& id) {
  double gdp = 0.0;
  for (const auto& r : world.regions()) {
    if (r.country == id && !r.rebelling) {
      gdp += r.gdp;
    }
  }
  return gdp;
}

[[nodiscard]] Sample sample(const WorldState& world, const std::string& id) {
  Sample s;
  const auto* c = world.find_country(id);
  if (c == nullptr) {
    return s;
  }
  s.gdp = owned_gdp(world, id);
  s.debt = c->debt;
  s.cost_scale = c->macro.cost_scale;
  s.military_spending = c->military_spending;
  s.supply_factor = c->industry.supply_factor;
  s.risk_premium = c->macro_explain.risk_premium;
  s.new_company_experience = veteran_experience_floor(*c);
  if (auto snap = make_inertia_snapshot(world, id)) {
    s.inertia = *snap;
  }
  return s;
}

/// Plays one country's plan. From each step's day on, the lever is pinned
/// there every day (the monthly AI government would otherwise move it); a
/// lever no step names stays with the AI government.
class Pins {
public:
  Pins(const Plan& plan, CountryState* country) : plan_(plan) {
    if (country != nullptr) {
      for (const auto& step : plan_) {
        if (step.law.empty()) {
          start_.emplace(step.lever, lever_ref(*country, step.lever));
        }
      }
    }
  }
  void apply(WorldState& world, const std::string& id, int day) {
    for (const auto& step : plan_) {
      if (!step.law.empty() && step.day == day) {
        laws_.push_back(step.law);
      }
    }
    for (auto it = laws_.begin(); it != laws_.end();) {
      it = world.enact_law(id, *it) == LawError::None ? laws_.erase(it) : it + 1;
    }
    apply(world.find_country(id), day);
  }
  void apply(CountryState* country, int day) {
    for (const auto& step : plan_) {
      if (step.law.empty() && step.day == day) {
        const double base = start_[step.lever];
        pinned_[step.lever] = std::clamp(
            step.back_to_start ? base : (step.relative ? base + step.value : step.value), 0.0, 1.0);
      }
    }
    if (country != nullptr) {
      for (const auto& [lever, value] : pinned_) {
        lever_ref(*country, lever) = value;
      }
    }
  }

private:
  const Plan& plan_;
  std::map<Lever, double> start_;
  std::map<Lever, double> pinned_;
  std::vector<std::string> laws_;
};

[[nodiscard]] Run play(const Pack& pack, std::uint64_t seed, const std::string& id,
                       const Plan& plan, std::vector<int> days, const Events& events = {},
                       const std::string& ally = {}) {
  auto sim = new_game(pack, seed);
  auto& world = sim->world();
  world.set_scripted_laws(id);
  Pins pins(plan, world.find_country(id));
  Run run;
  for (int day = 0; day <= k_days; ++day) {
    pins.apply(world, id, day);
    for (const auto& e : events) {
      if (e.day == day) {
        e.apply(world);
      }
    }
    if (std::find(days.begin(), days.end(), day) != days.end()) {
      run.at[day] = sample(world, id);
    }
    if (day < k_days) {
      sim->tick_one_day();
    }
  }
  for (const auto& c : world.countries()) {
    run.stance_toward.push_back(world.stance_toward(c.id, id));
    run.military.push_back(c.military_spending);
  }
  const auto neighbours = gsg::land_neighbours(world);
  double total = 0.0;
  for (const auto& c : world.countries()) total += std::max(0.0, c.external.world_weight);
  const auto* me = world.find_country(id);
  const auto& all = world.countries();
  const std::size_t mi = static_cast<std::size_t>(me - all.data());
  for (std::size_t k = 0; k < all.size(); ++k) {
    const bool next_door =
        std::binary_search(neighbours[k].begin(), neighbours[k].end(), mi);
    const double share = total > 0.0 ? std::max(0.0, me->external.world_weight) / total : 0.0;
    run.reason_toward.push_back(gsg::assess_pair(world, all[k], *me, next_door, share).reason);
  }
  run.ai_wars = world.forces().war_declarations().size();
  const auto count_deterred = [&] {
    int n = 0;
    for (const auto k : neighbours[mi]) {
      n += gsg::war_readiness(world, all[k], *me).deterred ? 1 : 0;
    }
    return n;
  };
  run.neighbours = static_cast<int>(neighbours[mi].size());
  run.deterred = count_deterred();
  if (!ally.empty()) {
    (void)world.set_alliance(id, ally, true);
    run.deterred_with_ally = count_deterred();
  }
  return run;
}

// ---------------------------------------------------------------- checks

struct Check {
  std::string name;
  bool enabled = false;
  bool ok = false;
  std::string measured;
};

[[nodiscard]] std::string fmt(const char* f, double a) {
  char buf[96];
  std::snprintf(buf, sizeof(buf), f, a);
  return buf;
}
[[nodiscard]] std::string fmt2(const char* f, double a, double b) {
  char buf[128];
  std::snprintf(buf, sizeof(buf), f, a, b);
  return buf;
}

[[nodiscard]] int report(std::string_view scenario, const std::vector<Check>& checks) {
  int failed = 0;
  std::cout << "== proof " << scenario << '\n';
  for (const auto& c : checks) {
    const char* state = !c.enabled ? "off " : (c.ok ? "PASS" : "FAIL");
    if (c.enabled && !c.ok) {
      ++failed;
    }
    std::cout << "  [" << state << "] " << c.name << ": " << c.measured << '\n';
  }
  std::cout << "  " << failed << " failed\n";
  return failed;
}

[[nodiscard]] double index_of(const Sample& s, Engine e) {
  return s.inertia.engine_index[static_cast<std::size_t>(e)];
}

[[nodiscard]] int first_ratchet_day(const Pack& pack, std::uint64_t seed, const std::string& id,
                                    const Plan& plan) {
  auto sim = new_game(pack, seed);
  auto& world = sim->world();
  world.set_scripted_laws(id);
  Pins pins(plan, world.find_country(id));
  std::array<std::uint8_t, k_ratchet_count> start_tiers{};
  for (int day = 0; day <= k_days; ++day) {
    pins.apply(world, id, day);
    if (const auto* me = world.find_country(id)) {
      if (day == 0) {
        start_tiers = me->inertia.ratchet_tier;
      }
      for (std::size_t k = 0; k < start_tiers.size(); ++k) {
        if (me->inertia.ratchet_tier[k] > start_tiers[k]) {
          return day;
        }
      }
    }
    sim->tick_one_day();
  }
  return -1;
}

// Runs independent plays side by side. Each builds its own Simulation from
// the shared, read-only pack, so the results match running them one after
// another; the scenarios just finish in a fraction of the time.
[[nodiscard]] std::vector<Run> play_parallel(const std::vector<std::function<Run()>>& jobs) {
  std::vector<std::future<Run>> pending;
  pending.reserve(jobs.size());
  for (const auto& job : jobs) {
    pending.push_back(std::async(std::launch::async, job));
  }
  std::vector<Run> out;
  out.reserve(jobs.size());
  for (auto& f : pending) {
    out.push_back(f.get());
  }
  return out;
}

// ---------------------------------------------------------------- S1

int tanker(const Pack& pack, std::uint64_t seed) {
  const std::string id = "USA";
  const auto boost = set_to(0, {{Lever::Education, 1.0}, {Lever::Healthcare, 1.0},
                                {Lever::Research, 1.0}, {Lever::Infrastructure, 1.0}});
  const auto cut = back_to_start(730, {Lever::Education, Lever::Healthcare, Lever::Research,
                                       Lever::Infrastructure});
  const auto days = {0, 90, 365, 730, 820, 1095};
  const auto runs = play_parallel({
      [&] { return play(pack, seed, id, {}, days); },
      [&] { return play(pack, seed, id, boost, days); },
      [&] { return play(pack, seed, id, join({boost, cut}), days); },
  });
  const Run& ctl = runs[0];
  const Run& keep = runs[1];
  const Run& cutr = runs[2];

  std::vector<Check> checks;
  const double lead730 = keep.at.at(730).gdp - ctl.at.at(730).gdp;
  const double lead1095 = cutr.at.at(1095).gdp - ctl.at.at(1095).gdp;
  const double kept = lead730 > 0.0 ? lead1095 / lead730 : 0.0;
  checks.push_back({"a year after the cut the GDP lead keeps >= 80%", k_check_persistence,
                    kept >= 0.80, fmt("%.0f%%", 100.0 * kept)});
  const double drop = cutr.at.at(820).gdp / cutr.at.at(730).gdp - 1.0;
  checks.push_back({"GDP falls <= 0.5% in the 90 days after the cut", k_check_flows,
                    drop >= -0.005, fmt("%+.2f%%", 100.0 * drop)});
  // The cost shows as debt, or as the debt brake cutting other spending
  // (D-014), which the brake does before debt can rise far.
  const double brake = keep.at.at(730).cost_scale / std::max(1e-12, ctl.at.at(730).cost_scale);
  checks.push_back({"no free lunch: by day 730 debt is higher or other spending was cut",
                    k_check_bandwidth,
                    keep.at.at(730).debt > ctl.at.at(730).debt || brake < 0.97,
                    fmt2("debt %.0f vs %.0f", keep.at.at(730).debt, ctl.at.at(730).debt) +
                        fmt(", spending scale %.3f of control", brake)});
  // The stocks this work adds: industrial depth and trust. Knowledge
  // (research_level) still grows without a pipeline and is judged with P2e.
  const auto engines = [](const Sample& s) {
    return s.inertia.industrial_depth + s.inertia.institutional_trust;
  };
  const double g90 = engines(keep.at.at(90)) - engines(keep.at.at(0));
  const double g730 = engines(keep.at.at(730)) - engines(keep.at.at(0));
  checks.push_back({"early friction: stock gain by day 90 < 10% of the two-year gain",
                    k_check_stocks, g730 > 0.0 && g90 < 0.10 * g730,
                    fmt2("%.4f of %.4f", g90, g730)});
  const double y1 = engines(keep.at.at(365)) - engines(keep.at.at(0));
  const double y2 = engines(keep.at.at(730)) - engines(keep.at.at(365));
  checks.push_back({"compounding: year-2 stock gain > year-1 gain", k_check_stocks,
                    y2 > y1 && y1 > 0.0, fmt2("%.4f vs %.4f", y2, y1)});
  return report("tanker (USA)", checks);
}

// ---------------------------------------------------------------- S2

int divergence(const Pack& pack, std::uint64_t seed) {
  struct Focus {
    std::string id;
    Engine engine;
    Plan plan;
    gsg::StanceReason reason;
  };
  const std::vector<Focus> focus{
      {"GBR", Engine::Legitimacy,
       join({raise(0, {{Lever::Stability, 0.6}, {Lever::Education, 0.6}, {Lever::Healthcare, 0.6}}),
             enact(0, {"fiscal_rule", "civil_service_reform"})}),
       gsg::StanceReason::Trust},
      {"USA", Engine::Military,
       join({raise(0, {{Lever::Military, 0.3}, {Lever::Research, 0.4}}),
             enact(0, {"professional_army", "forward_basing"})}),
       gsg::StanceReason::Security},
      {"CHN", Engine::Economy,
       join({raise(0, {{Lever::Energy, 0.6}, {Lever::Materials, 0.6}, {Lever::Agriculture, 0.6}}),
             enact(0, {"industrial_policy_act", "strategic_reserves_act"})}),
       gsg::StanceReason::Trade},
  };
  std::vector<std::function<Run()>> jobs;
  for (const auto& f : focus) {
    jobs.push_back([&] { return play(pack, seed, f.id, {}, {0, k_days}); });
    jobs.push_back([&] { return play(pack, seed, f.id, f.plan, {0, k_days}); });
  }
  const auto runs = play_parallel(jobs);
  std::vector<Run> ctl;
  std::vector<Run> run;
  for (std::size_t i = 0; i < focus.size(); ++i) {
    ctl.push_back(runs[2 * i]);
    run.push_back(runs[2 * i + 1]);
  }
  std::vector<Check> checks;
  int rising = 0;
  const auto gain = [&](std::size_t i, Engine e) {
    return index_of(run[i].at.at(k_days), e) - index_of(ctl[i].at.at(k_days), e);
  };
  for (std::size_t i = 0; i < focus.size(); ++i) {
    const Engine own = focus[i].engine;
    bool leads = gain(i, own) > 0.0;
    for (std::size_t j = 0; j < focus.size(); ++j) {
      if (j != i && gain(j, own) >= gain(i, own)) {
        leads = false;
      }
    }
    checks.push_back({focus[i].id + " leads the others on its own engine", k_check_stocks, leads,
                      fmt("gain %.4f", gain(i, own))});
    bool blind = false;
    for (std::size_t e = 0; e < k_engine_count; ++e) {
      if (static_cast<Engine>(e) != own && gain(i, static_cast<Engine>(e)) < 0.0) {
        blind = true;
      }
    }
    checks.push_back({focus[i].id + " ends another engine below its control (blind spot)",
                      k_check_bandwidth, blind,
                      fmt2("GDP %+.1f%%, debt %+.1f%%",
                           100.0 * (run[i].at.at(k_days).gdp / ctl[i].at.at(k_days).gdp - 1.0),
                           100.0 * (run[i].at.at(k_days).debt /
                                        std::max(1e-9, ctl[i].at.at(k_days).debt) -
                                    1.0))});
    int tiers = 0;
    for (std::size_t k = 0; k < k_ratchet_count; ++k) {
      tiers += run[i].at.at(k_days).inertia.ratchet_tier[k] -
               run[i].at.at(0).inertia.ratchet_tier[k];
    }
    checks.push_back({focus[i].id + " crosses at least one new ratchet", k_check_bandwidth,
                      tiers > 0, fmt("%.0f new tiers", static_cast<double>(tiers))});
    int moved = 0;
    for (std::size_t k = 0; k < run[i].stance_toward.size(); ++k) {
      if (std::fabs(run[i].stance_toward[k] - ctl[i].stance_toward[k]) > 0.05 &&
          run[i].reason_toward[k] == focus[i].reason) {
        ++moved;
      }
    }
    checks.push_back({"at least 3 AI countries change stance toward " + focus[i].id + " for " +
                          std::string(gsg::stance_reason_name(focus[i].reason)),
                      k_check_ai, moved >= 3, fmt("%.0f countries", static_cast<double>(moved))});
    for (std::size_t k = 0; k < run[i].reason_toward.size(); ++k) {
      if (run[i].reason_toward[k] == gsg::StanceReason::RisingPower &&
          run[i].military[k] > ctl[i].military[k]) {
        ++rising;
      }
    }
  }
  checks.push_back({"at least one AI neighbour of a rising power raises its military",
                    k_check_ai, rising >= 1, fmt("%.0f countries", static_cast<double>(rising))});
  return report("divergence (GBR, USA, CHN)", checks);
}

// ---------------------------------------------------------------- S3

int small(const Pack& pack, std::uint64_t seed) {
  const auto plan =
      join({raise(0, {{Lever::Stability, 0.4}, {Lever::Education, 0.4}, {Lever::Military, 0.3}}),
            enact(0, {"professional_army", "civil_service_reform"})});
  const Run est = play(pack, seed, "EST", plan, {0, 365, k_days}, {}, "USA");
  const Run est_ctl = play(pack, seed, "EST", {}, {});
  const Run usa = play(pack, seed, "USA", plan, {0, 365});
  const Sample& est_end = est.at.at(k_days);
  const auto trust_gain = [](const Run& r) {
    return r.at.at(365).inertia.institutional_trust - r.at.at(0).inertia.institutional_trust;
  };
  std::vector<Check> checks;
  const double e = trust_gain(est);
  const double u = trust_gain(usa);
  checks.push_back({"Estonia's year-1 trust gain is at least twice the USA's", k_check_mass,
                    u > 0.0 && e >= 2.0 * u, fmt2("%.4f vs %.4f", e, u)});
  checks.push_back({"Estonia is lighter than the USA", k_check_mass,
                    est.at.at(0).inertia.mass < usa.at.at(0).inertia.mass,
                    fmt2("mass %.2f vs %.2f", est.at.at(0).inertia.mass,
                         usa.at.at(0).inertia.mass)});
  // Density: a veteran army passes its experience to the companies it raises
  // (doctrine is a mean, so a small army of veterans counts in full).
  checks.push_back({"Estonia's new companies start at 20% experience or more by the end",
                    k_check_mass, est_end.new_company_experience >= 0.20,
                    fmt("%.2f", est_end.new_company_experience)});
  // Deterrence: with one strong ally, attacking the built-up Estonia pays for
  // no neighbour, while at least one could afford to attack it as it was.
  checks.push_back({"with one ally every neighbour is deterred from attacking Estonia", k_check_ai,
                    est.neighbours > 0 && est.deterred_with_ally == est.neighbours,
                    fmt2("%.0f of %.0f", est.deterred_with_ally, est.neighbours)});
  checks.push_back({"in the control at least one is not", k_check_ai,
                    est_ctl.deterred < est_ctl.neighbours,
                    fmt2("%.0f of %.0f deterred", est_ctl.deterred, est_ctl.neighbours)});
  // Mass costs: the USA carries more friction per unit of effort and waits
  // longer between laws.
  checks.push_back({"the USA's law cooldown is longer than Estonia's", k_check_mass,
                    usa.at.at(0).inertia.law_cooldown_days > est.at.at(0).inertia.law_cooldown_days,
                    fmt2("%.0f vs %.0f days", usa.at.at(0).inertia.law_cooldown_days,
                         est.at.at(0).inertia.law_cooldown_days)});
  if (k_check_bandwidth) {
    const int est_day = first_ratchet_day(pack, seed, "EST", plan);
    const int usa_day = first_ratchet_day(pack, seed, "USA", plan);
    checks.push_back({"Estonia crosses a new ratchet before day 730, the USA not before 1095", true,
                      est_day >= 0 && est_day < 730 && (usa_day < 0 || usa_day >= 1095),
                      fmt2("day %.0f vs %.0f", est_day, usa_day)});
  } else {
    checks.push_back({"Estonia crosses a ratchet before day 730, the USA not before 1095", false,
                      false, "waits for ratchets (P2e)"});
  }
  return report("small (EST vs USA)", checks);
}

// ---------------------------------------------------------------- P4 lock-in

/// S2's "ratchets do something" and "path dependence": the same shock hits a
/// focused country and its passive control, and a country that changes focus
/// keeps what it built first.
int lockin(const Pack& pack, std::uint64_t seed) {
  std::vector<Check> checks;
  constexpr int k_shock = 1095;
  // China: a mutual USA-China sanction. Its economy plan should leave it
  // missing far fewer inputs.
  const Plan china = join({raise(0, {{Lever::Energy, 0.6}, {Lever::Materials, 0.6},
                                     {Lever::Agriculture, 0.6}}),
                           enact(0, {"industrial_policy_act", "strategic_reserves_act"})});
  const Events sanction{{k_shock, [](WorldState& w) {
                           (void)w.set_sanction("USA", "CHN", true);
                           (void)w.set_sanction("CHN", "USA", true);
                         }}};
  std::vector<int> after;
  for (int d = k_shock; d <= k_shock + 180; d += 15) after.push_back(d);
  // The UK: the same debt shock after its legitimacy plan, taking debt to half
  // a year's GDP above the ratio it started at; a trusted borrower with a
  // fiscal rule pays far less for it.
  const Plan uk = join({raise(0, {{Lever::Stability, 0.6}, {Lever::Education, 0.6},
                                  {Lever::Healthcare, 0.6}}),
                        enact(0, {"fiscal_rule", "civil_service_reform"})});
  const Events debt{{k_shock, [](WorldState& w) {
                       if (auto* c = w.find_country("GBR")) {
                         const double ratio = c->macro_explain.debt_ratio;
                         if (ratio > 0.0) {
                           c->debt *= (c->macro.start_debt_ratio + 0.5) / ratio;
                         }
                       }
                     }}};
  const std::vector<int> around{k_shock - 1, k_shock + 180};
  // Path dependence: two years of legitimacy, then two of military, against
  // four of military.
  const Plan military = join({raise(0, {{Lever::Military, 0.3}}), enact(0, {"professional_army"})});
  const Plan path = join({raise(0, {{Lever::Stability, 0.6}, {Lever::Education, 0.6},
                                    {Lever::Healthcare, 0.6}}),
                          enact(0, {"civil_service_reform"}),
                          back_to_start(730, {Lever::Stability, Lever::Education,
                                              Lever::Healthcare}),
                          raise(730, {{Lever::Military, 0.3}}), enact(730, {"professional_army"})});

  const auto runs = play_parallel({
      [&] { return play(pack, seed, "CHN", china, after, sanction); },
      [&] { return play(pack, seed, "CHN", {}, after, sanction); },
      [&] { return play(pack, seed, "GBR", uk, around, debt); },
      [&] { return play(pack, seed, "GBR", {}, around, debt); },
      [&] { return play(pack, seed, "GBR", path, {k_days}); },
      [&] { return play(pack, seed, "GBR", military, {k_days}); },
  });
  const Run& chn = runs[0];
  const Run& chn_ctl = runs[1];
  const Run& gbr = runs[2];
  const Run& gbr_ctl = runs[3];
  const Run& switched = runs[4];
  const Run& soldier = runs[5];

  const auto worst_loss = [&](const Run& r) {
    double loss = 0.0;
    for (const int d : after) loss = std::max(loss, 1.0 - r.at.at(d).supply_factor);
    return loss;
  };
  const double lf = worst_loss(chn);
  const double lc = worst_loss(chn_ctl);
  checks.push_back({"China's supply loss from a US sanction is at least 40% smaller with its plan",
                    true, lc > 0.0 && lf <= 0.6 * lc, fmt2("%.4f vs %.4f", lf, lc)});
  const auto rise = [&](const Run& r) {
    return r.at.at(k_shock + 180).risk_premium - r.at.at(k_shock - 1).risk_premium;
  };
  const double rf = rise(gbr);
  const double rc = rise(gbr_ctl);
  checks.push_back({"the UK's risk premium rises at least 30% less after a debt shock with its plan",
                    true, rc > 0.0 && rf <= 0.7 * rc, fmt2("%+.4f vs %+.4f", rf, rc)});
  const auto& s = switched.at.at(k_days).inertia;
  const auto& m = soldier.at.at(k_days).inertia;
  checks.push_back({"a UK that switches from legitimacy to military keeps more trust", true,
                    s.institutional_trust > m.institutional_trust,
                    fmt2("trust %.3f vs %.3f", s.institutional_trust, m.institutional_trust)});
  checks.push_back({"and has less doctrine than a UK that built its army all along", true,
                    s.doctrine < m.doctrine, fmt2("doctrine %.3f vs %.3f", s.doctrine, m.doctrine)});
  return report("lock-in (shocks and path dependence)", checks);
}

} // namespace

int run(std::string_view name, std::uint64_t seed, const fs::path& world_dir) {
  const auto pack = load_pack(world_dir);
  if (!pack) {
    return 2;
  }
  int failed = 0;
  bool known = false;
  if (name == "tanker" || name == "all") {
    known = true;
    failed += tanker(*pack, seed);
  }
  if (name == "divergence" || name == "all") {
    known = true;
    failed += divergence(*pack, seed);
  }
  if (name == "small" || name == "all") {
    known = true;
    failed += small(*pack, seed);
  }
  if (name == "lockin" || name == "all") {
    known = true;
    failed += lockin(*pack, seed);
  }
  if (!known) {
    std::cerr << "proof: unknown scenario " << name << " (tanker, divergence, small, lockin, all)\n";
    return 2;
  }
  return failed > 0 ? 1 : 0;
}

} // namespace gsg::proof
