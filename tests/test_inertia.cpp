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
  GSG_EXPECT(near(cap, (0.6 + 0.3) * (0.7 + 0.3)));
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
  a.government.adopted = {"universal_healthcare", "defence_pact_reform"};
  w.regions()[1].war_damage = 0.25;
  w.forces().grievances().push_back({"aaa", "bbb", gsg::WarReason::Opportunism, 0.4});
  w.forces().crises().push_back({3, "aaa", "bbb", gsg::WarReason::BorderHostility, 400, 460, 0.7});
  w.forces().war_goals().push_back(
      {"aaa", "bbb", gsg::WarReason::ReclaimBreakaway, 470, {"bbb_1", "aaa_2"}});
  w.forces().war_goals().push_back({"bbb", "aaa", gsg::WarReason::DefendAlly, 471, {}});

  const auto text = gsg::serialize_simulation(sim);
  GSG_EXPECT(text.find("version=51") != std::string::npos);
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
    if (line == "version=51") {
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
  GSG_EXPECT(near(snap->engine_index[0], 0.4));
  GSG_EXPECT(near(snap->engine_index[1], 0.55));
  GSG_EXPECT(near(snap->engine_index[2], 0.35));
  GSG_EXPECT(snap->laws.size() == 1);
  GSG_EXPECT(!gsg::make_inertia_snapshot(w, "zzz").has_value());
}
