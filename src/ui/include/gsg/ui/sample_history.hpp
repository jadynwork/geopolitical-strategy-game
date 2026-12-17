#pragma once

#include <cstddef>
#include <optional>
#include <vector>

namespace gsg::ui {

/// Fixed-capacity history of one metric, one sample per simulated day (or per
/// month, if the caller pushes monthly). Storage is allocated once in the
/// constructor. When full, `push` overwrites the oldest sample.
///
/// Display only: nothing here is saved, and the history starts empty after a
/// load. Callers reseed it from the loaded state.
class SampleHistory {
public:
  /// Capacity below 1 is raised to 1.
  explicit SampleHistory(std::size_t capacity);

  void push(double value) noexcept;
  void clear() noexcept;

  [[nodiscard]] std::size_t size() const noexcept { return size_; }
  [[nodiscard]] std::size_t capacity() const noexcept { return samples_.size(); }
  [[nodiscard]] bool empty() const noexcept { return size_ == 0; }

  /// Index 0 is the oldest retained sample. Empty when `index >= size()`.
  [[nodiscard]] std::optional<double> at(std::size_t index) const noexcept;

  /// Retained samples, oldest first.
  [[nodiscard]] std::vector<double> oldest_to_newest() const;

private:
  std::vector<double> samples_;
  std::size_t next_ = 0;  ///< Slot the next push writes to.
  std::size_t size_ = 0;
};

}  // namespace gsg::ui
