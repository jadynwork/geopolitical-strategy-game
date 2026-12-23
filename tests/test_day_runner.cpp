#include "gsg/sim/day_runner.hpp"
#include "test_harness.hpp"

#include <string>
#include <vector>

namespace {

[[nodiscard]] gsg::Simulation small_game() {
  gsg::SimulationConfig cfg{};
  cfg.start_date = {2026, 1, 20};
  cfg.start_paused = true;
  gsg::Simulation sim{cfg};
  std::vector<gsg::CountryState> countries(3);
  std::vector<gsg::RegionState> regions(6);
  for (std::size_t i = 0; i < countries.size(); ++i) {
    countries[i].id = std::string("C") + std::to_string(i);
  }
  for (std::size_t i = 0; i < regions.size(); ++i) {
    regions[i].id = std::string("R") + std::to_string(i);
    regions[i].country = countries[i % 3].id;
  }
  sim.world().set_countries(std::move(countries));
  sim.world().set_regions(std::move(regions));
  return sim;
}

} // namespace

GSG_TEST(day_runner_matches_ticking_in_place) {
  gsg::Simulation plain = small_game();
  gsg::Simulation threaded = small_game();
  gsg::DayRunner days;
  // Past a month's end, so the AI governments take their turn too.
  for (int d = 0; d < 45; ++d) {
    plain.tick_one_day();
    GSG_EXPECT(days.start(threaded));
    days.wait();
    GSG_EXPECT(days.collect(threaded));
  }
  GSG_EXPECT(plain == threaded);
}

GSG_TEST(day_runner_changes_nothing_until_collected) {
  gsg::Simulation sim = small_game();
  const gsg::Simulation before = sim;
  gsg::DayRunner days;
  GSG_EXPECT(!days.collect(sim));
  GSG_EXPECT(days.start(sim));
  days.wait();
  GSG_EXPECT(sim == before);
  GSG_EXPECT(days.collect(sim));
  GSG_EXPECT(sim.clock().day_index() == before.clock().day_index() + 1);
  GSG_EXPECT(!days.collect(sim));
}

GSG_TEST(day_runner_abandoned_day_keeps_the_order) {
  gsg::Simulation sim = small_game();
  gsg::DayRunner days;
  GSG_EXPECT(days.start(sim));
  days.abandon();
  GSG_EXPECT(sim.world().set_war("C0", "C1", true));
  days.wait();
  GSG_EXPECT(!days.collect(sim));
  GSG_EXPECT(sim.world().at_war("C0", "C1"));

  gsg::Simulation plain = small_game();
  GSG_EXPECT(plain.world().set_war("C0", "C1", true));
  plain.tick_one_day();
  GSG_EXPECT(days.start(sim));
  days.wait();
  GSG_EXPECT(days.collect(sim));
  GSG_EXPECT(sim == plain);
}

GSG_TEST(day_runner_keeps_a_pause_made_meanwhile) {
  gsg::Simulation sim = small_game();
  sim.clock().resume();
  gsg::DayRunner days;
  GSG_EXPECT(days.start(sim));
  sim.clock().pause();
  sim.clock().set_speed(30);
  days.wait();
  GSG_EXPECT(days.collect(sim));
  GSG_EXPECT(sim.clock().paused());
  GSG_EXPECT(sim.clock().speed() == 30);
}

GSG_TEST(country_lookup_follows_changes_to_the_list) {
  gsg::Simulation sim = small_game();
  auto& world = sim.world();
  GSG_EXPECT(world.find_country("C2") == &world.countries()[2]);
  GSG_EXPECT(world.find_country("nobody") == nullptr);
  world.countries()[1].id = "renamed";
  GSG_EXPECT(world.find_country("renamed") == &world.countries()[1]);
  GSG_EXPECT(world.find_country("C1") == nullptr);
  world.countries().push_back(world.countries()[0]);
  world.countries().back().id = "added";
  GSG_EXPECT(world.find_country("added") == &world.countries()[3]);
  world.countries().erase(world.countries().begin());
  GSG_EXPECT(world.find_country("C0") == nullptr);
  GSG_EXPECT(world.find_country("C2") == &world.countries()[1]);
}
