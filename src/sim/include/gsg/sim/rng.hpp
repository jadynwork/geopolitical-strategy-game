#pragma once

#include <cstdint>

namespace gsg {

/// Deterministic 64-bit state PRNG (xorshift64*).
/// Same seed and same call sequence always produce the same outputs on every platform.
class DeterministicRng {
public:
  /// Zero is remapped to a non-zero constant; any other seed is used as-is.
  explicit DeterministicRng(std::uint64_t seed = 0xC0FFEEULL);

  [[nodiscard]] std::uint64_t state() const noexcept { return state_; }
  void set_state(std::uint64_t state) noexcept;

  [[nodiscard]] std::uint64_t next_u64() noexcept;
  [[nodiscard]] std::uint32_t next_u32() noexcept;

  /// Uniform integer in [0, bound). Returns 0 if bound == 0.
  [[nodiscard]] std::uint32_t next_bounded(std::uint32_t bound) noexcept;

  [[nodiscard]] friend bool operator==(const DeterministicRng& a, const DeterministicRng& b) noexcept {
    return a.state_ == b.state_;
  }

private:
  std::uint64_t state_;

  static constexpr std::uint64_t k_nonzero_fallback = 0x9E3779B97F4A7C15ULL;
};

} // namespace gsg
