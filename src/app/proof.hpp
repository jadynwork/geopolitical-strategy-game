#pragma once

// Headless proof scenarios for docs/INERTIA_ARCHITECTURE.md, section 6.
//
// `gsg_headless --proof NAME [--seed N] [--world DIR]` runs one scenario and
// its passive controls from a new game on the real roster, prints every
// measured value, and exits 1 if an enabled assertion fails. Assertions are
// switched on phase by phase as the mechanics they judge land; until then
// they are printed as "off" with the value measured today.

#include <cstdint>
#include <filesystem>
#include <string_view>

namespace gsg::proof {

/// Names: "tanker" (S1), "divergence" (S2), "small" (S3), "all".
[[nodiscard]] int run(std::string_view name, std::uint64_t seed,
                      const std::filesystem::path& world_dir);

} // namespace gsg::proof
