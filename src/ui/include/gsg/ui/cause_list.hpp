#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace gsg::ui {

/// One signed cash flow for a "why did this change" list. Positive is money in,
/// negative is money out.
struct CauseLine {
  std::string label;
  double amount{0.0};
};

/// Keeps the finite lines whose absolute amount is above `min_abs`, sorts them
/// by absolute amount (largest first, ties by label), and returns at most
/// `max_lines` of them.
[[nodiscard]] std::vector<CauseLine> largest_causes(std::vector<CauseLine> lines,
                                                    std::size_t max_lines,
                                                    double min_abs = 1e-9);

/// Formats one line as "label: +12.3" or "label: -4.0".
[[nodiscard]] std::string format_cause(const CauseLine& line, int decimals);

}  // namespace gsg::ui
