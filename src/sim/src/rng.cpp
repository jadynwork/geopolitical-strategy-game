#include "gsg/sim/rng.hpp"

namespace gsg {

DeterministicRng::DeterministicRng(std::uint64_t seed)
    : state_(seed == 0 ? k_nonzero_fallback : seed) {}

void DeterministicRng::set_state(std::uint64_t state) noexcept {
  state_ = (state == 0) ? k_nonzero_fallback : state;
}

std::uint64_t DeterministicRng::next_u64() noexcept {
  // xorshift64*: Marsaglia xorshift with a multiplicative scrambler.
  // Fixed shifts keep results identical across compilers and platforms.
  std::uint64_t x = state_;
  x ^= x >> 12;
  x ^= x << 25;
  x ^= x >> 27;
  state_ = x;
  return x * 0x2545F4914F6CDD1DULL;
}

std::uint32_t DeterministicRng::next_u32() noexcept {
  return static_cast<std::uint32_t>(next_u64() >> 32);
}

std::uint32_t DeterministicRng::next_bounded(std::uint32_t bound) noexcept {
  if (bound == 0) {
    return 0;
  }
  // Rejection sampling avoids modulo bias.
  const std::uint32_t threshold =
      static_cast<std::uint32_t>((static_cast<std::uint64_t>(0) - bound) % bound);
  for (;;) {
    const std::uint32_t r = next_u32();
    if (r >= threshold) {
      return r % bound;
    }
  }
}

} // namespace gsg
