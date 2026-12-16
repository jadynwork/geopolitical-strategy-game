#include "gsg/sim/rng.hpp"
#include "test_harness.hpp"

#include <array>

GSG_TEST(rng_same_seed_same_sequence) {
  gsg::DeterministicRng a{12345};
  gsg::DeterministicRng b{12345};
  for (int i = 0; i < 64; ++i) {
    GSG_EXPECT(a.next_u64() == b.next_u64());
  }
}

GSG_TEST(rng_state_round_trip) {
  gsg::DeterministicRng a{99};
  for (int i = 0; i < 10; ++i) {
    (void)a.next_u64();
  }
  const auto saved = a.state();
  const auto next_expected = a.next_u64();

  gsg::DeterministicRng b{1};
  b.set_state(saved);
  GSG_EXPECT(b.next_u64() == next_expected);
}

GSG_TEST(rng_bounded_stays_in_range) {
  gsg::DeterministicRng rng{7};
  for (int i = 0; i < 1000; ++i) {
    const auto v = rng.next_bounded(10);
    GSG_EXPECT(v < 10);
  }
  GSG_EXPECT(rng.next_bounded(0) == 0);
}

GSG_TEST(rng_different_seeds_diverge) {
  gsg::DeterministicRng a{1};
  gsg::DeterministicRng b{2};
  std::array<std::uint64_t, 8> aa{};
  std::array<std::uint64_t, 8> bb{};
  for (std::size_t i = 0; i < aa.size(); ++i) {
    aa[i] = a.next_u64();
    bb[i] = b.next_u64();
  }
  GSG_EXPECT(aa != bb);
}
