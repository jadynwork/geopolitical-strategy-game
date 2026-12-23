#include "gsg/sim/explain.hpp"
#include "gsg/sim/inertia.hpp"
#include "gsg/sim/report.hpp"
#include "gsg/sim/save.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/sim/world_state.hpp"
#include "test_harness.hpp"

#include <array>
#include <cmath>

namespace {

[[nodiscard]] bool near(double a, double b, double tol = 1e-12) { return std::fabs(a - b) <= tol; }

gsg::WorldState make_small_world() {
  gsg::WorldState world;
  auto country = [](const char* id, const char* cap) {
    gsg::CountryState c;
    c.id = id;
    c.name = id;
    c.iso2 = std::string(id).substr(0, 2);
    c.capital_region = cap;
    return c;
  };
  auto region = [](const char* id, const char* owner) {
    gsg::RegionState r;
    r.id = id;
    r.country = owner;
    r.name = id;
    return r;
  };
  world.set_countries({country("aaa", "aaa_1"), country("bbb", "bbb_1")});
  world.set_regions({region("aaa_1", "aaa"), region("aaa_2", "aaa"), region("bbb_1", "bbb")});
  return world;
}

} // namespace

GSG_TEST(inertia_mass_follows_log_dollar_gdp) {
  GSG_EXPECT(near(gsg::mass_from_gdp_usd(1.0e9), 0.0));
  GSG_EXPECT(near(gsg::mass_from_gdp_usd(1.0e9 * std::pow(10.0, 4.5)), 1.0));
  GSG_EXPECT(near(gsg::mass_from_gdp_usd(1.0e12), 3.0 / 4.5));
  // Tiny and huge economies clamp; no data uses the default.
  GSG_EXPECT(near(gsg::mass_from_gdp_usd(1.0e6), 0.0));
  GSG_EXPECT(near(gsg::mass_from_gdp_usd(1.0e16), 1.0));
  GSG_EXPECT(near(gsg::mass_from_gdp_usd(0.0), gsg::InertiaParams::k_mass_default));
  GSG_EXPECT(near(gsg::mass_from_gdp_usd(-5.0), gsg::InertiaParams::k_mass_default));
}

GSG_TEST(inertia_big_countries_turn_slower) {
  const double small = gsg::build_lag_days(gsg::Engine::Legitimacy, 0.0);
  const double big = gsg::build_lag_days(gsg::Engine::Legitimacy, 1.0);
  GSG_EXPECT(near(small, 90.0));
  GSG_EXPECT(near(big, 360.0));
  GSG_EXPECT(near(big / small, 4.0));
  GSG_EXPECT(gsg::build_lag_days(gsg::Engine::Economy, 0.5) >
             gsg::build_lag_days(gsg::Engine::Legitimacy, 0.5));
}

GSG_TEST(inertia_pipeline_fills_and_drains_over_its_lag) {
  double effort = 0.0;
  for (int day = 0; day < 30; ++day) {
    effort = gsg::pipeline_step(effort, 1.0, 1.0, 180.0);
  }
  // Early friction: a month into a 180-day lag the pipeline is far from full.
  GSG_EXPECT(effort > 0.10 && effort < 0.20);
  const double full_month = effort;
  for (int day = 0; day < 30; ++day) {
    effort = gsg::pipeline_step(effort, 0.0, 1.0, 180.0);
  }
  // Cutting drains it slowly too.
  GSG_EXPECT(effort > 0.8 * full_month);
  GSG_EXPECT(near(gsg::pipeline_step(0.2, 0.9, 1.0, 0.0), 0.9));
  GSG_EXPECT(near(gsg::pipeline_step(0.2, 0.9, 500.0, 100.0), 0.9));
}

GSG_TEST(inertia_stock_builds_with_diminishing_returns_and_decays_to_its_floor) {
  const double low = gsg::stock_step(0.1, 1.0, 1.0, 0.3, 0.0, 0.0, 1.0);
  const double high = gsg::stock_step(0.8, 1.0, 1.0, 0.3, 0.0, 0.0, 1.0);
  GSG_EXPECT(low - 0.1 > high - 0.8);
  // Half efficiency builds half as fast.
  GSG_EXPECT(near(gsg::stock_step(0.1, 1.0, 0.5, 0.3, 0.0, 0.0, 1.0) - 0.1, 0.5 * (low - 0.1)));
  // With no effort it decays, but not below the ratchet floor.
  GSG_EXPECT(near(gsg::stock_step(0.6, 0.0, 1.0, 0.3, 0.1, 0.4, 1.0), 0.6 - 0.1 * 0.2));
  GSG_EXPECT(near(gsg::stock_step(0.3, 0.0, 1.0, 0.3, 0.1, 0.4, 1.0), 0.3));
  GSG_EXPECT(near(gsg::stock_step(1.5, 0.0, 1.0, 0.3, 0.0, 0.0, 1.0), 1.0));
}

GSG_TEST(inertia_ratchet_has_hysteresis) {
  constexpr std::array<gsg::RatchetBand, 2> bands{{{0.45, 0.35}, {0.70, 0.55}}};
  std::uint8_t tier = 0;
  tier = gsg::ratchet_step(tier, 0.44, bands.data(), bands.size());
  GSG_EXPECT(tier == 0);
  tier = gsg::ratchet_step(tier, 0.45, bands.data(), bands.size());
  GSG_EXPECT(tier == 1);
  // Falling back under the up threshold keeps the tier.
  tier = gsg::ratchet_step(tier, 0.40, bands.data(), bands.size());
  GSG_EXPECT(tier == 1);
  tier = gsg::ratchet_step(tier, 0.34, bands.data(), bands.size());
  GSG_EXPECT(tier == 0);
  tier = gsg::ratchet_step(1, 0.75, bands.data(), bands.size());
  GSG_EXPECT(tier == 2);
  GSG_EXPECT(gsg::ratchet_step(2, 0.99, bands.data(), bands.size()) == 2);
  GSG_EXPECT(gsg::ratchet_step(2, 0.60, bands.data(), bands.size()) == 2);
  GSG_EXPECT(gsg::ratchet_step(2, 0.50, bands.data(), bands.size()) == 1);
}

GSG_TEST(inertia_bandwidth_penalises_pushing_everything) {
  const double cap = gsg::bandwidth_capacity(0.5, 0.5);
  GSG_EXPECT(near(cap, (0.25 + 0.075) * (0.7 + 0.3)));
  GSG_EXPECT(near(gsg::bandwidth_efficiency(0.0, cap), 1.0));
  GSG_EXPECT(near(gsg::bandwidth_efficiency(0.5 * cap, cap), 1.0));
  GSG_EXPECT(near(gsg::bandwidth_efficiency(2.0 * cap, cap), 0.5));
  // Trust raises capacity; mass does too.
  GSG_EXPECT(gsg::bandwidth_capacity(0.5, 0.9) > gsg::bandwidth_capacity(0.5, 0.1));
  GSG_EXPECT(gsg::bandwidth_capacity(1.0, 0.5) > gsg::bandwidth_capacity(0.0, 0.5));
}

GSG_TEST(inertia_state_laws_and_war_damage_survive_save_and_load) {
  gsg::Simulation sim{};
  sim.world() = make_small_world();
  auto& w = sim.world();
  auto& a = w.countries()[0];
  a.inertia.seeded = true;
  a.inertia.mass = 0.42;
  a.inertia.effort = {0.1, 0.25, 0.5};
  a.inertia.input_start = {0.05, 0.2, 0.3};
  a.inertia.industrial_depth = 0.61;
  a.inertia.institutional_trust = 0.33;
  a.inertia.doctrine = 0.3;
  a.inertia.war_exhaustion = 0.07;
  a.inertia.ratchet_tier[static_cast<std::size_t>(gsg::Ratchet::VeteranDoctrine)] = 2;
  a.inertia.ratchet_day[static_cast<std::size_t>(gsg::Ratchet::VeteranDoctrine)] = 812;
  a.inertia.gravity_slow = 0.123;
  a.inertia.gravity_start = 0.1;
  a.government.political_capital = 4.5;
  a.government.cooldown_days = 37;
  a.government.adopted = {"universal_healthcare", "fiscal_rule"};
  a.government.days_in_force = {40, 3};
  a.government.days_since_change = 3;
  a.government.pending_trust_hit = 0.03;
  w.regions()[1].war_damage = 0.25;
  w.forces().grievances().push_back({"aaa", "bbb", gsg::WarReason::Opportunism, 0.4});
  w.forces().crises().push_back({3, "aaa", "bbb", gsg::WarReason::BorderHostility, 400, 460, 0.7});
  w.forces().war_goals().push_back(
      {"aaa", "bbb", gsg::WarReason::ReclaimBreakaway, 470, {"bbb_1", "aaa_2"}});
  w.forces().war_goals().push_back({"bbb", "aaa", gsg::WarReason::DefendAlly, 471, {}});

  const auto text = gsg::serialize_simulation(sim);
  GSG_EXPECT(text.find("version=54") != std::string::npos);
  gsg::Simulation loaded{};
  gsg::deserialize_simulation(loaded, text);
  GSG_EXPECT(loaded.world() == sim.world());
  GSG_EXPECT(loaded.world().countries()[0].government.adopted.size() == 2);
  GSG_EXPECT(loaded.world().forces().war_goals()[0].regions.size() == 2);
  GSG_EXPECT(loaded.world().forces().war_goals()[1].regions.empty());
  GSG_EXPECT(near(loaded.world().regions()[1].war_damage, 0.25, 0.0));
}

GSG_TEST(inertia_old_saves_load_with_no_inertia_state) {
  gsg::Simulation sim{};
  sim.world() = make_small_world();
  auto text = gsg::serialize_simulation(sim);
  // Turn it into a v50 save: drop the v51 lines and the version.
  std::string old;
  std::size_t start = 0;
  while (start < text.size()) {
    const auto end = text.find('\n', start);
    const std::string line = text.substr(start, end == std::string::npos ? std::string::npos
                                                                         : end - start);
    const bool v51 = line.rfind("inertia", 0) == 0 || line.rfind("government", 0) == 0 ||
                     line.find("_war_damage=") != std::string::npos ||
                     line.rfind("grievance", 0) == 0 || line.rfind("crisis", 0) == 0 ||
                     line.rfind("war_goal", 0) == 0;
    if (line == "version=54") {
      old += "version=50\n";
    } else if (!v51) {
      old += line + "\n";
    }
    if (end == std::string::npos) {
      break;
    }
    start = end + 1;
  }
  gsg::Simulation loaded{};
  gsg::deserialize_simulation(loaded, old);
  GSG_EXPECT(loaded.world() == sim.world());
  GSG_EXPECT(!loaded.world().countries()[0].inertia.seeded);
}

GSG_TEST(inertia_snapshot_reads_the_saved_state) {
  auto w = make_small_world();
  auto& a = w.countries()[0];
  a.inertia.seeded = true;
  a.inertia.industrial_depth = 0.6;
  a.research_level = 0.2;
  a.inertia.institutional_trust = 0.55;
  a.inertia.doctrine = 0.35;
  a.government.adopted = {"universal_healthcare"};
  const auto snap = gsg::make_inertia_snapshot(w, "aaa");
  GSG_EXPECT(snap.has_value());
  GSG_EXPECT(snap->seeded);
  GSG_EXPECT(near(snap->engine_index[0], 0.6));
  GSG_EXPECT(near(snap->engine_index[1], 0.55));
  GSG_EXPECT(near(snap->engine_index[2], 0.35));
  GSG_EXPECT(snap->laws.size() == 1);
  GSG_EXPECT(!gsg::make_inertia_snapshot(w, "zzz").has_value());
}

// ---------------------------------------------------------------- P2a

GSG_TEST(inertia_target_rises_with_effort_and_does_not_fall_below_its_anchor) {
  using P = gsg::InertiaParams;
  GSG_EXPECT(near(gsg::stock_target(0.4, 0.25, 0.25, P::k_target_slope, P::k_target_slope_down, 0.0),
                  0.4));
  GSG_EXPECT(near(gsg::stock_target(0.4, 0.45, 0.25, 0.5, 0.0, 0.0), 0.5));
  GSG_EXPECT(near(gsg::stock_target(0.4, 0.05, 0.25, 0.5, 0.0, 0.0), 0.4));
  GSG_EXPECT(near(gsg::stock_target(0.4, 0.05, 0.25, 0.5, 0.5, 0.0), 0.3));
  GSG_EXPECT(near(gsg::stock_target(0.4, 0.05, 0.25, 0.5, 0.5, 0.35), 0.35));
  GSG_EXPECT(near(gsg::stock_target(0.9, 1.0, 0.0, 0.5, 0.0, 0.0), 1.0));
}

GSG_TEST(inertia_stocks_build_faster_than_they_wear) {
  const double up = gsg::stock_approach(0.4, 0.6, 0.4, 0.06, 1.0);
  const double down = gsg::stock_approach(0.6, 0.4, 0.4, 0.06, 1.0);
  GSG_EXPECT(near(up, 0.48));
  GSG_EXPECT(near(down, 0.588));
  // Never past the target, even with a long step.
  GSG_EXPECT(near(gsg::stock_approach(0.4, 0.6, 5.0, 0.06, 1.0), 0.6));
}

GSG_TEST(inertia_level_factor_is_one_on_the_anchors) {
  gsg::InertiaState n;
  GSG_EXPECT(gsg::inertia_level_factor(n) == 1.0);
  n.seeded = true;
  n.industrial_depth = 0.4;
  n.institutional_trust = 0.5;
  n.anchor = {0.4, 0.5, 0.3};
  GSG_EXPECT(gsg::inertia_level_factor(n) == 1.0);
  n.industrial_depth = 0.5;
  GSG_EXPECT(near(gsg::inertia_level_factor(n),
                  std::exp(gsg::InertiaParams::k_level_industrial_depth * 0.1)));
}

namespace {

void run_days(gsg::WorldState& w, int days) {
  gsg::DeterministicRng rng(7);
  for (int d = 0; d < days; ++d) {
    w.advance_day(rng);
  }
}

} // namespace

GSG_TEST(inertia_new_game_seeds_every_country_on_its_own_anchors) {
  auto w = make_small_world();
  (void)w.seed_starting_programs({});
  for (const auto& c : w.countries()) {
    GSG_EXPECT(c.inertia.seeded);
    GSG_EXPECT(near(c.inertia.mass, gsg::InertiaParams::k_mass_default));
    GSG_EXPECT(near(c.inertia.industrial_depth, gsg::InertiaParams::k_seed_depth_default));
    GSG_EXPECT(near(c.inertia.doctrine, gsg::InertiaParams::k_default_doctrine));
    GSG_EXPECT(c.inertia.anchor[0] == c.inertia.industrial_depth);
    GSG_EXPECT(c.inertia.effort == c.inertia.input_start);
    GSG_EXPECT(gsg::inertia_level_factor(c.inertia) == 1.0);
  }
}

GSG_TEST(inertia_held_sliders_keep_the_stocks_still) {
  auto w = make_small_world();
  (void)w.seed_starting_programs({});
  const auto start = w.countries()[0].inertia;
  run_days(w, 400);
  const auto& now = w.countries()[0].inertia;
  GSG_EXPECT(now.industrial_depth == start.industrial_depth);
  GSG_EXPECT(now.institutional_trust == start.institutional_trust);
  GSG_EXPECT(now.doctrine == start.doctrine);
  GSG_EXPECT(now.effort == start.effort);
}

GSG_TEST(inertia_effort_builds_slowly_and_outlasts_the_spending) {
  auto w = make_small_world();
  (void)w.seed_starting_programs({});
  const double anchor = w.countries()[0].inertia.institutional_trust;
  (void)w.set_education_investment("aaa", 1.0);
  (void)w.set_healthcare_investment("aaa", 1.0);
  (void)w.set_stability_spending("aaa", 1.0);
  run_days(w, 30);
  const double month = w.countries()[0].inertia.institutional_trust - anchor;
  run_days(w, 700);
  const double two_years = w.countries()[0].inertia.institutional_trust - anchor;
  // Early friction: a month in, almost nothing has been built.
  GSG_EXPECT(month > 0.0 && month < 0.05 * two_years);
  GSG_EXPECT(two_years > 0.05);
  // The other country, which did nothing, is unchanged.
  GSG_EXPECT(w.countries()[1].inertia.institutional_trust == w.countries()[1].inertia.anchor[1]);
  // Cut back to the start: a year later most of the gain is still there.
  (void)w.set_education_investment("aaa", 0.25);
  (void)w.set_healthcare_investment("aaa", 0.25);
  (void)w.set_stability_spending("aaa", 0.25);
  run_days(w, 365);
  const double after_cut = w.countries()[0].inertia.institutional_trust - anchor;
  GSG_EXPECT(after_cut > 0.8 * two_years);
}

GSG_TEST(inertia_v51_save_takes_its_anchors_from_the_stocks) {
  gsg::Simulation sim{};
  sim.world() = make_small_world();
  (void)sim.world().seed_starting_programs({});
  sim.world().countries()[0].inertia.institutional_trust = 0.61;
  std::string text = gsg::serialize_simulation(sim);
  const auto ver = text.find("version=54");
  GSG_EXPECT(ver != std::string::npos);
  text.replace(ver, std::string("version=54").size(), "version=51");
  std::string v51;
  std::size_t start = 0;
  while (start < text.size()) {
    const auto end = text.find('\n', start);
    const std::string line = text.substr(start, end == std::string::npos ? std::string::npos
                                                                         : end - start);
    if (line.find("_anchor=") == std::string::npos && line.find("_law_days=") == std::string::npos &&
        line.find("_since_change=") == std::string::npos &&
        line.find("_trust_hit=") == std::string::npos) {
      v51 += line + "\n";
    }
    if (end == std::string::npos) {
      break;
    }
    start = end + 1;
  }
  gsg::Simulation loaded{};
  gsg::deserialize_simulation(loaded, v51);
  GSG_EXPECT(near(loaded.world().countries()[0].inertia.anchor[1], 0.61, 0.0));
}

GSG_TEST(inertia_milestone_text_names_the_country_and_the_crossing) {
  auto world = make_small_world();
  gsg::MilestoneEvent e{10, "aaa", gsg::Ratchet::TrustedBorrower, 1, true};
  GSG_EXPECT(gsg::milestone_text(world, e) == "aaa became a trusted borrower");
  e.up = false;
  e.tier = 0;
  GSG_EXPECT(gsg::milestone_text(world, e) == "aaa is no longer a trusted borrower");
  e = {10, "bbb", gsg::Ratchet::VeteranDoctrine, 2, true};
  GSG_EXPECT(gsg::milestone_text(world, e) == "bbb reached elite veteran doctrine");
  e.country = "zzz";
  GSG_EXPECT(gsg::milestone_text(world, e) == "zzz reached elite veteran doctrine");
}

// D-048: what wears a strength down, and why it moved.
namespace {

/// Each cause of one strength on the latest day, in points a year.
double cause(const gsg::CountryState& c, gsg::Engine engine, gsg::StockCause which) {
  return gsg::stock_causes(c, engine)[static_cast<std::size_t>(which)].amount;
}

gsg::RegionState& region_at(gsg::WorldState& w, std::size_t i) {
  return w.regions()[i];
}

} // namespace

GSG_TEST(inertia_war_damage_wears_industry_down_and_says_so) {
  auto w = make_small_world();
  (void)w.seed_starting_programs({});
  const double start = w.countries()[0].inertia.industrial_depth;
  for (int day = 0; day < 100; ++day) {
    region_at(w, 0).population = 1.0e6;
    region_at(w, 0).war_damage = 1.0;
    run_days(w, 1);
  }
  const auto& c = w.countries()[0];
  GSG_EXPECT(c.inertia.industrial_depth < start);
  GSG_EXPECT(cause(c, gsg::Engine::Economy, gsg::StockCause::WarDamage) < 0.0);
  GSG_EXPECT(w.countries()[1].inertia.industrial_depth == w.countries()[1].inertia.anchor[0]);
}

GSG_TEST(inertia_unrest_and_harsh_taxes_wear_trust_down) {
  auto w = make_small_world();
  (void)w.seed_starting_programs({});
  const double start = w.countries()[0].inertia.institutional_trust;
  (void)w.set_tax_rate("aaa", 1.0);
  region_at(w, 0).unrest = 1.0;
  region_at(w, 1).unrest = 1.0;
  run_days(w, 1);
  const auto& c = w.countries()[0];
  GSG_EXPECT(cause(c, gsg::Engine::Legitimacy, gsg::StockCause::HarshPolicy) < 0.0);
  GSG_EXPECT(cause(c, gsg::Engine::Legitimacy, gsg::StockCause::Unrest) < 0.0);
  GSG_EXPECT(c.inertia.institutional_trust < start);
}

GSG_TEST(inertia_causes_add_up_to_the_days_change) {
  auto w = make_small_world();
  (void)w.seed_starting_programs({});
  (void)w.set_research_spending("aaa", 1.0);
  (void)w.set_education_investment("aaa", 1.0);
  (void)w.set_tax_rate("aaa", 1.0);
  run_days(w, 60);
  const auto before = w.countries()[0].inertia;
  run_days(w, 1);
  const auto& c = w.countries()[0];
  const std::array<double, 3> moved{c.inertia.industrial_depth - before.industrial_depth,
                                    c.inertia.institutional_trust - before.institutional_trust,
                                    c.inertia.doctrine - before.doctrine};
  for (std::size_t k = 0; k < moved.size(); ++k) {
    double sum = 0.0;
    for (const auto& term : gsg::stock_causes(c, static_cast<gsg::Engine>(k))) {
      sum += term.amount;
    }
    GSG_EXPECT(near(sum, 100.0 * gsg::InertiaParams::k_days_per_year * moved[k], 1e-9));
  }
}

GSG_TEST(inertia_only_soldiers_beyond_the_starting_army_cost_workers) {
  auto w = make_small_world();
  region_at(w, 0).population = 1.0e6;
  region_at(w, 1).population = 1.0e6;
  w.find_country("aaa")->army_strength = 2.0;  // 20,000 of 2 million people
  (void)w.seed_starting_programs({});
  run_days(w, 1);
  GSG_EXPECT(w.countries()[0].inertia.army_labour == 0.0);
  GSG_EXPECT(gsg::inertia_level_factor(w.countries()[0].inertia) == 1.0);
  w.find_country("aaa")->army_strength = 10.0;
  run_days(w, 1);
  const auto& n = w.countries()[0].inertia;
  // 80,000 more soldiers: a bit over 4% of the workers.
  GSG_EXPECT(n.army_labour > 0.03 && n.army_labour < 0.06);
  GSG_EXPECT(gsg::inertia_level_factor(n) < 1.0);

  // Saved, so a loaded game goes on the same way.
  gsg::Simulation sim{};
  sim.world() = w;
  gsg::Simulation loaded{};
  gsg::deserialize_simulation(loaded, gsg::serialize_simulation(sim));
  GSG_EXPECT(loaded.world().countries()[0].inertia == n);
}

// D-058: armies stay at their real size until the military budget changes.
GSG_TEST(army_follows_its_budget_not_the_number_of_regions) {
  {
    auto w = make_small_world();
    for (std::size_t i = 0; i < 3; ++i) {
      region_at(w, i).population = 1.0e6;
    }
    w.countries()[0].army_strength = 2.0;
    w.countries()[0].military_spending = 0.3;
    w.countries()[1].army_strength = 0.0;
    (void)w.set_player_country("aaa");
    (void)w.seed_starting_programs({});
    const auto live = [&](int days) {
      for (int d = 0; d < days; ++d) {
        w.countries()[0].treasury = 1.0e6;
        w.countries()[1].treasury = 1.0e6;
        run_days(w, 1);
      }
    };
    live(400);
    // It keeps pace with the people, who grow by a percent or two a year.
    GSG_EXPECT(near(w.countries()[0].army_strength, 2.0, 0.1));
    (void)w.set_military_spending("aaa", 0.6);
    live(100);
    GSG_EXPECT(w.countries()[0].army_strength > 2.5 && w.countries()[0].army_strength < 3.5);
    live(300);
    GSG_EXPECT(near(w.countries()[0].army_strength, 4.0, 0.3));
    (void)w.set_military_spending("aaa", 0.15);
    live(700);
    GSG_EXPECT(near(w.countries()[0].army_strength, 1.0, 0.1));
    // A country that starts with no army can still raise a small one.
    GSG_EXPECT(w.countries()[1].army_strength > 0.0 && w.countries()[1].army_strength < 0.5);
  }
}
