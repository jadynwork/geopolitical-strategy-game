// Fix log item 20, step 1: regimes, the four factions and elite support.
#include "gsg/data/loader.hpp"
#include "gsg/sim/politics.hpp"
#include "gsg/sim/save.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/sim/world_state.hpp"
#include "test_harness.hpp"

#include <cstdlib>
#include <filesystem>
#include <string>

namespace fs = std::filesystem;

namespace {

fs::path world_dir(const char* name) {
  if (const char* env = std::getenv("GSG_DATA_ROOT")) {
    return fs::path(env) / "world" / name;
  }
  return fs::path("data") / "world" / name;
}

gsg::WorldState one_country(gsg::Regime regime) {
  gsg::WorldState world;
  gsg::CountryState c;
  c.id = "aaa";
  c.name = "aaa";
  c.iso2 = "AA";
  c.capital_region = "aaa_cap";
  c.treasury = 1.0e6;
  c.approval = 0.5;
  c.politics.regime = regime;
  c.politics.seeded = true;
  gsg::RegionState r;
  r.id = "aaa_cap";
  r.country = "aaa";
  r.name = "aaa_cap";
  r.population = 1.0e6;
  world.set_countries({c});
  world.set_regions({r});
  return world;
}

} // namespace

GSG_TEST(politics_regime_follows_the_roster_government) {
  using G = gsg::data::GovernmentType;
  GSG_EXPECT(gsg::regime_from_government(G::presidential_republic) == gsg::Regime::Democracy);
  GSG_EXPECT(gsg::regime_from_government(G::constitutional_monarchy) == gsg::Regime::Democracy);
  GSG_EXPECT(gsg::regime_from_government(G::one_party_state) == gsg::Regime::Autocracy);
  GSG_EXPECT(gsg::regime_from_government(G::absolute_monarchy) == gsg::Regime::Autocracy);
  GSG_EXPECT(gsg::regime_from_government(std::nullopt) == gsg::Regime::Hybrid);

  const fs::path root = world_dir("roster");
  const auto result = gsg::data::load_world((root / "countries.gsd").string(),
                                            (root / "regions.gsd").string());
  GSG_EXPECT(result.ok());
  const auto world = gsg::WorldState::from_world_data(*result.world);
  GSG_EXPECT(world.find_country("USA")->politics.regime == gsg::Regime::Democracy);
  GSG_EXPECT(world.find_country("CHN")->politics.regime == gsg::Regime::Autocracy);
  GSG_EXPECT(world.find_country("RUS")->politics.regime == gsg::Regime::Autocracy);
  GSG_EXPECT(world.find_country("TUR")->politics.regime == gsg::Regime::Hybrid);
  GSG_EXPECT(world.find_country("USA")->politics.seeded);
}

GSG_TEST(politics_influence_rows_sum_to_one_and_weight_elite_support) {
  for (const auto& row : gsg::PoliticsParams::k_influence) {
    double sum = 0.0;
    for (const double w : row) sum += w;
    GSG_EXPECT(sum > 0.999 && sum < 1.001);
  }
  gsg::PoliticsState p;
  p.regime = gsg::Regime::Autocracy;
  p.support = {0.5, 0.5, 1.0, 0.5};
  const double security_happy = gsg::elite_support(p);
  p.support = {0.5, 1.0, 0.5, 0.5};
  const double labour_happy = gsg::elite_support(p);
  GSG_EXPECT(security_happy > labour_happy); // the army matters more to a junta
  p.regime = gsg::Regime::Democracy;
  GSG_EXPECT(gsg::elite_support(p) > 0.6);   // and unions more in a democracy
}

GSG_TEST(politics_welfare_wins_labour_and_military_wins_security_over_a_year) {
  auto world = one_country(gsg::Regime::Hybrid);
  auto& c = world.countries()[0];
  c.welfare_spending = 0.8;
  c.military_spending = 0.8;
  for (int d = 0; d < 365; ++d) gsg::apply_politics_day(world);
  const auto& s = world.countries()[0].politics.support;
  GSG_EXPECT(s[static_cast<std::size_t>(gsg::Faction::Labour)] > 0.75);
  GSG_EXPECT(s[static_cast<std::size_t>(gsg::Faction::Security)] > 0.75);
  GSG_EXPECT(s[static_cast<std::size_t>(gsg::Faction::Labour)] <=
             1.0 - gsg::PoliticsParams::k_target_min);
}

GSG_TEST(politics_autocracy_approval_follows_the_elites_but_a_democracy_does_not) {
  auto autocracy = one_country(gsg::Regime::Autocracy);
  auto democracy = one_country(gsg::Regime::Democracy);
  for (auto* w : {&autocracy, &democracy}) {
    auto& c = w->countries()[0];
    c.approval = 0.2;
    c.politics.support = {0.9, 0.9, 0.9, 0.9};
  }
  for (int d = 0; d < 180; ++d) {
    gsg::apply_politics_day(autocracy);
    gsg::apply_politics_day(democracy);
  }
  GSG_EXPECT(autocracy.countries()[0].approval > 0.25);
  GSG_EXPECT(democracy.countries()[0].approval == 0.2);
}

GSG_TEST(politics_elite_support_speeds_political_capital) {
  auto loved = one_country(gsg::Regime::Hybrid);
  auto hated = one_country(gsg::Regime::Hybrid);
  for (auto* w : {&loved, &hated}) {
    auto& c = w->countries()[0];
    c.inertia.seeded = true;
    c.inertia.institutional_trust = 0.5;
    c.government.political_capital = 0.0;
  }
  loved.countries()[0].politics.support = {0.9, 0.9, 0.9, 0.9};
  hated.countries()[0].politics.support = {0.1, 0.1, 0.1, 0.1};
  for (int d = 0; d < 30; ++d) {
    loved.apply_laws_day();
    hated.apply_laws_day();
  }
  const double a = loved.countries()[0].government.political_capital;
  const double b = hated.countries()[0].government.political_capital;
  GSG_EXPECT(a > 2.0 * b);
}

GSG_TEST(politics_saves_round_trip_and_old_saves_load_unseeded) {
  const fs::path root = world_dir("example");
  const auto result = gsg::data::load_world((root / "countries.gsd").string(),
                                            (root / "regions.gsd").string());
  GSG_EXPECT(result.ok());
  gsg::SimulationConfig cfg{};
  cfg.rng_seed = 9;
  gsg::Simulation sim{cfg};
  sim.load_world_data(*result.world);
  sim.world().countries()[0].politics.support = {0.1, 0.2, 0.3, 0.4};
  sim.world().countries()[0].politics.regime = gsg::Regime::Autocracy;
  sim.world().countries()[0].politics.next_election_day = 1234;
  sim.world().countries()[0].politics.opposition_days = 77;
  sim.world().countries()[0].politics.personality = 2;
  const auto text = gsg::serialize_simulation(sim);
  GSG_EXPECT(text.find("politics0_regime=2") != std::string::npos);

  gsg::Simulation restored{cfg};
  gsg::deserialize_simulation(restored, text);
  GSG_EXPECT(restored.world().countries()[0].politics == sim.world().countries()[0].politics);

  std::string old;
  for (std::size_t at = 0; at < text.size();) {
    const auto end = text.find('\n', at);
    const auto line = text.substr(at, end - at + 1);
    if (line.rfind("politics", 0) != 0) old += line;
    at = end == std::string::npos ? text.size() : end + 1;
  }
  gsg::Simulation legacy{cfg};
  gsg::deserialize_simulation(legacy, old);
  const auto& p = legacy.world().countries()[0].politics;
  GSG_EXPECT(!p.seeded);
  GSG_EXPECT(p.regime == gsg::Regime::Hybrid);
}

namespace {

// Runs politics days 1..days (no companies, so the forces counters are free).
void run_days(gsg::WorldState& world, std::uint64_t from, std::uint64_t days) {
  for (std::uint64_t d = from; d < from + days; ++d) {
    world.forces().set_counters(1, 1, d);
    gsg::apply_politics_day(world);
  }
}

std::size_t count_events(const gsg::WorldState& w, gsg::PoliticsEventKind kind) {
  std::size_t n = 0;
  for (const auto& e : w.politics_events()) n += e.kind == kind ? 1 : 0;
  return n;
}

} // namespace

GSG_TEST(politics_democracy_votes_every_four_years_and_a_popular_government_wins) {
  auto world = one_country(gsg::Regime::Democracy);
  world.countries()[0].approval = 0.7;
  run_days(world, 1, 1);
  const auto first = world.countries()[0].politics.next_election_day;
  GSG_EXPECT(first >= 2 && first <= 1462);
  run_days(world, 2, first - 1);
  GSG_EXPECT(count_events(world, gsg::PoliticsEventKind::ElectionWon) == 1);
  GSG_EXPECT(world.countries()[0].politics.next_election_day == first + 1461);
  GSG_EXPECT(world.countries()[0].government.political_capital >= 5.0);
}

GSG_TEST(politics_losing_an_election_is_a_setback_not_game_over) {
  auto world = one_country(gsg::Regime::Democracy);
  auto& c = world.countries()[0];
  c.approval = 0.30;  // above the snap line, well under the win line
  c.government.political_capital = 40.0;
  c.government.adopted = {"fiscal_rule", "conscription"};
  c.government.days_in_force = {400, 100};
  c.politics.next_election_day = 10;
  run_days(world, 1, 10);
  const auto& after = world.countries()[0];
  GSG_EXPECT(count_events(world, gsg::PoliticsEventKind::ElectionLost) == 1);
  GSG_EXPECT(after.government.political_capital < 1.0);
  GSG_EXPECT(after.government.adopted.size() == 1);
  GSG_EXPECT(after.government.adopted[0] == "fiscal_rule");
  GSG_EXPECT(after.approval == gsg::PoliticsParams::k_loss_approval);
  GSG_EXPECT(after.politics.opposition_days > 700);
  GSG_EXPECT(after.politics.personality != gsg::PoliticsState::k_no_personality);
}

GSG_TEST(politics_long_low_approval_calls_a_snap_election) {
  auto world = one_country(gsg::Regime::Democracy);
  world.countries()[0].approval = 0.1;
  world.countries()[0].politics.next_election_day = 5000;
  run_days(world, 1, 180);
  GSG_EXPECT(count_events(world, gsg::PoliticsEventKind::SnapElection) == 1);
  GSG_EXPECT(world.countries()[0].politics.next_election_day == 180 + 60);
}

GSG_TEST(politics_shaky_autocracy_risks_a_coup_and_a_crackdown_closes_it) {
  auto world = one_country(gsg::Regime::Hybrid);
  auto& c = world.countries()[0];
  c.military_spending = 0.0;   // the army is starved ...
  c.tax_rate = 1.0;            // ... business squeezed ...
  c.inertia.war_exhaustion = 0.6;
  c.politics.support = {0.1, 0.1, 0.1, 0.1};
  run_days(world, 1, 120);
  GSG_EXPECT(gsg::coup_risk(world.countries()[0].politics));
  GSG_EXPECT(count_events(world, gsg::PoliticsEventKind::CoupRisk) == 1);

  auto calm = world;
  GSG_EXPECT(gsg::order_crackdown(calm, "aaa") == gsg::CrackdownError::None);
  GSG_EXPECT(!gsg::coup_risk(calm.countries()[0].politics));
  GSG_EXPECT(gsg::order_crackdown(calm, "aaa") == gsg::CrackdownError::Cooldown);

  run_days(world, 121, 365 * 3);  // monthly rolls at 15% each
  GSG_EXPECT(count_events(world, gsg::PoliticsEventKind::Coup) >= 1);
  const auto& after = world.countries()[0];
  GSG_EXPECT(after.politics.regime == gsg::Regime::Autocracy);
  GSG_EXPECT(gsg::country_personality(after) == gsg::GovernmentPersonality::militarist);
}

GSG_TEST(politics_democracies_cannot_order_a_crackdown) {
  auto world = one_country(gsg::Regime::Democracy);
  GSG_EXPECT(gsg::order_crackdown(world, "aaa") == gsg::CrackdownError::Democracy);
  GSG_EXPECT(gsg::order_crackdown(world, "zzz") == gsg::CrackdownError::UnknownCountry);
}

GSG_TEST(politics_a_scripted_country_faces_no_election) {
  auto world = one_country(gsg::Regime::Democracy);
  world.countries()[0].approval = 0.1;
  world.countries()[0].politics.next_election_day = 5;
  world.set_scripted_laws("aaa");
  run_days(world, 1, 30);
  GSG_EXPECT(world.politics_events().empty());
}
