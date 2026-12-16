#include "gsg/sim/save.hpp"
#include "gsg/sim/simulation.hpp"
#include "test_harness.hpp"

#include <filesystem>

GSG_TEST(save_load_continue_matches_uninterrupted) {
  gsg::SimulationConfig cfg{};
  cfg.start_date = {2000, 1, 1};
  cfg.rng_seed = 123456789ULL;
  cfg.initial_speed = 2;

  gsg::Simulation uninterrupted{cfg};
  for (int i = 0; i < 25; ++i) {
    (void)uninterrupted.advance_step();
  }

  gsg::Simulation checkpointed{cfg};
  for (int i = 0; i < 10; ++i) {
    (void)checkpointed.advance_step();
  }

  const auto text = gsg::serialize_simulation(checkpointed);

  gsg::Simulation restored{cfg};
  // Deliberately different starting config/state before load.
  restored.clock().set_speed(9);
  restored.rng().set_state(1);
  gsg::deserialize_simulation(restored, text);

  GSG_EXPECT(restored.clock().day_index() == checkpointed.clock().day_index());
  GSG_EXPECT(restored.rng().state() == checkpointed.rng().state());
  GSG_EXPECT(restored.world() == checkpointed.world());

  for (int i = 0; i < 15; ++i) {
    (void)restored.advance_step();
  }

  GSG_EXPECT(restored.clock().day_index() == uninterrupted.clock().day_index());
  GSG_EXPECT(restored.clock().current_date() == uninterrupted.clock().current_date());
  GSG_EXPECT(restored.rng().state() == uninterrupted.rng().state());
  GSG_EXPECT(restored == uninterrupted);
}

GSG_TEST(save_load_file_round_trip) {
  const auto path = std::filesystem::temp_directory_path() / "gsg_phase0_test_save.txt";

  gsg::SimulationConfig cfg{};
  cfg.rng_seed = 55;
  cfg.initial_speed = 3;
  gsg::Simulation original{cfg};
  original.clock().pause();
  (void)original.advance_step(); // paused: no-op
  original.clock().resume();
  (void)original.advance_step();

  gsg::save_simulation(original, path);

  gsg::Simulation loaded{};
  gsg::load_simulation(loaded, path);

  GSG_EXPECT(loaded == original);

  std::error_code ec;
  std::filesystem::remove(path, ec);
}
