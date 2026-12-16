#pragma once

#include "gsg/sim/simulation.hpp"

#include <exception>
#include <filesystem>
#include <string>
#include <string_view>

namespace gsg {

/// Simple portable text save format for Phase 0 core state (clock + RNG).
/// Format version is embedded; unknown versions fail to load.
class SaveError : public std::exception {
public:
  explicit SaveError(std::string message) : message_(std::move(message)) {}
  [[nodiscard]] const char* what() const noexcept override { return message_.c_str(); }

private:
  std::string message_;
};

void save_simulation(const Simulation& sim, const std::filesystem::path& path);
void load_simulation(Simulation& sim, const std::filesystem::path& path);

[[nodiscard]] std::string serialize_simulation(const Simulation& sim);
void deserialize_simulation(Simulation& sim, std::string_view text);

} // namespace gsg
