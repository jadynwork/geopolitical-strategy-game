#include "gsg/sim/clock.hpp"
#include "gsg/sim/simulation.hpp"
#include "test_harness.hpp"

GSG_TEST(calendar_leap_day_rolls_correctly) {
  gsg::CalendarDate d{2020, 2, 28};
  gsg::advance_one_day(d);
  GSG_EXPECT(d == gsg::CalendarDate{2020, 2, 29});
  gsg::advance_one_day(d);
  GSG_EXPECT(d == gsg::CalendarDate{2020, 3, 1});
}

GSG_TEST(calendar_and_clock_default_start_is_2026_01_01) {
  GSG_EXPECT(gsg::CalendarDate{} == gsg::CalendarDate{2026, 1, 1});
  gsg::GameClock clock{};
  GSG_EXPECT(clock.start_date() == gsg::CalendarDate{2026, 1, 1});
  GSG_EXPECT(clock.current_date() == gsg::CalendarDate{2026, 1, 1});
  gsg::SimulationConfig cfg{};
  GSG_EXPECT(cfg.start_date == gsg::CalendarDate{2026, 1, 1});
  gsg::Simulation sim{};
  GSG_EXPECT(sim.clock().start_date() == gsg::CalendarDate{2026, 1, 1});
  GSG_EXPECT(sim.clock().current_date() == gsg::CalendarDate{2026, 1, 1});
}

GSG_TEST(clock_pause_advances_zero_ticks) {
  gsg::GameClock clock{gsg::CalendarDate{2000, 1, 1}};
  clock.set_speed(3);
  clock.pause();
  GSG_EXPECT(clock.advance_step() == 0);
  GSG_EXPECT(clock.day_index() == 0);
  GSG_EXPECT(clock.current_date() == gsg::CalendarDate{2000, 1, 1});
}

GSG_TEST(clock_speed_controls_ticks_per_step) {
  gsg::GameClock clock{gsg::CalendarDate{2000, 1, 1}};
  clock.set_speed(5);
  GSG_EXPECT(clock.advance_step() == 5);
  GSG_EXPECT(clock.day_index() == 5);
  GSG_EXPECT(clock.current_date() == gsg::CalendarDate{2000, 1, 6});
}

GSG_TEST(clock_speed_zero_acts_like_pause_for_step) {
  gsg::GameClock clock{gsg::CalendarDate{2000, 1, 1}};
  clock.set_speed(0);
  GSG_EXPECT(clock.advance_step() == 0);
  GSG_EXPECT(clock.day_index() == 0);
}

GSG_TEST(clock_resume_after_pause) {
  gsg::GameClock clock{gsg::CalendarDate{2000, 1, 1}};
  clock.set_speed(2);
  clock.pause();
  GSG_EXPECT(clock.advance_step() == 0);
  clock.resume();
  GSG_EXPECT(clock.advance_step() == 2);
  GSG_EXPECT(clock.day_index() == 2);
}
