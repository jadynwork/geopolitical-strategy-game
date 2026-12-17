#include "gsg/ui/sample_history.hpp"

#include <algorithm>

namespace gsg::ui {

SampleHistory::SampleHistory(std::size_t capacity)
    : samples_(std::max<std::size_t>(capacity, 1), 0.0) {}

void SampleHistory::push(double value) noexcept {
  samples_[next_] = value;
  next_ = (next_ + 1) % samples_.size();
  if (size_ < samples_.size()) {
    ++size_;
  }
}

void SampleHistory::clear() noexcept {
  next_ = 0;
  size_ = 0;
}

std::optional<double> SampleHistory::at(std::size_t index) const noexcept {
  if (index >= size_) {
    return std::nullopt;
  }
  // The oldest sample sits `size_` slots behind the write position.
  const std::size_t cap = samples_.size();
  const std::size_t oldest = (next_ + cap - size_) % cap;
  return samples_[(oldest + index) % cap];
}

std::vector<double> SampleHistory::oldest_to_newest() const {
  std::vector<double> out;
  out.reserve(size_);
  for (std::size_t i = 0; i < size_; ++i) {
    out.push_back(*at(i));
  }
  return out;
}

}  // namespace gsg::ui
