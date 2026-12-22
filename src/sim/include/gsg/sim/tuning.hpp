#pragma once

// Tuning constants read from data (fix log item 28, part 2). The `double`
// constants of the *Params structs (EconomyParams, ForcesParams, ...) are
// `static inline double`: the code keeps reading them by name, and
// data/world/rules/tuning.csv can set any of them at startup, as
// "Struct.k_name,value" rows. The shipped file lists every one at its
// compiled value. A few constants are still used in constant expressions
// (ratchet band tables, day counts); they stay `static constexpr` and are
// not tunable from data yet.
//
// Like the other rules (rules.hpp), tuning is global, loaded once and not
// saved.

#include <span>
#include <string>
#include <string_view>

namespace gsg {

struct TuningEntry {
  std::string_view name; // "EconomyParams.k_default_tax_rate"
  double* value;
  double default_value;  // the compiled value
};

/// Every runtime tuning constant, in header order.
[[nodiscard]] std::span<const TuningEntry> tuning_entries();

struct RulesLoadResult;

/// Sets constants from "name,value" rows (header "name,value"; # comments).
/// Rows may list any subset. An unknown name or a bad value refuses the
/// whole file and changes nothing.
RulesLoadResult load_tuning_csv(std::string_view text);

/// Every constant at its current value, in the format load_tuning_csv reads.
[[nodiscard]] std::string tuning_csv();

/// All constants back to their compiled values.
void reset_tuning() noexcept;

} // namespace gsg
