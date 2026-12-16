#include "gsg/sim/simulation.hpp"
#include "test_harness.hpp"

GSG_TEST(simulation_identical_inputs_match) {
  gsg::SimulationConfig cfg{};
  cfg.start_date = {1991, 12, 26};
  cfg.rng_seed = 0xDEADBEEFCAFEULL;
  cfg.initial_speed = 3;

  gsg::Simulation a{cfg};
  gsg::Simulation b{cfg};

  for (int i = 0; i < 40; ++i) {
    GSG_EXPECT(a.advance_step(true) == b.advance_step(true));
  }

  GSG_EXPECT(a.clock().day_index() == b.clock().day_index());
  GSG_EXPECT(a.clock().current_date() == b.clock().current_date());
  GSG_EXPECT(a.rng().state() == b.rng().state());
  GSG_EXPECT(a == b);
}

GSG_TEST(simulation_pause_then_speed_change_is_deterministic) {
  gsg::SimulationConfig cfg{};
  cfg.rng_seed = 42;
  cfg.initial_speed = 1;

  auto run = [](gsg::Simulation& sim) {
    sim.clock().set_speed(4);
    (void)sim.advance_step(true);
    sim.clock().pause();
    (void)sim.advance_step(true);
    sim.clock().resume();
    sim.clock().set_speed(2);
    (void)sim.advance_step(true);
    (void)sim.advance_step(true);
  };

  gsg::Simulation a{cfg};
  gsg::Simulation b{cfg};
  run(a);
  run(b);
  GSG_EXPECT(a == b);
  GSG_EXPECT(a.clock().day_index() == 8);
}
