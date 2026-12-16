#include "gsg/data/loader.hpp"
#include "gsg/sim/save.hpp"
#include "gsg/sim/simulation.hpp"

#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <string_view>

namespace fs = std::filesystem;

namespace {

#ifndef GSG_DEFAULT_WORLD_DIR
#define GSG_DEFAULT_WORLD_DIR "data/world/example"
#endif

void print_usage(const char* argv0) {
  std::cerr
      << "Usage: " << argv0
      << " [--days N] [--speed S] [--seed SEED] [--world DIR]\n"
      << "       [--save PATH] [--load PATH] [--pause] [--skip-world]\n"
      << "  Headless Phase 0 runner: loads placeholder world data, advances day ticks.\n"
      << "  --world DIR   Directory with countries.gsd and regions.gsd\n"
      << "                (default: placeholder pack at data/world/example)\n";
}

[[nodiscard]] bool parse_u64_arg(std::string_view text, std::uint64_t& out) {
  try {
    std::size_t idx = 0;
    const auto value = std::stoull(std::string{text}, &idx, 10);
    if (idx != text.size()) {
      return false;
    }
    out = value;
    return true;
  } catch (...) {
    return false;
  }
}

[[nodiscard]] bool load_and_print_world(const fs::path& world_dir) {
  const auto countries = world_dir / "countries.gsd";
  const auto regions = world_dir / "regions.gsd";
  if (!fs::exists(countries) || !fs::exists(regions)) {
    std::cerr << "World data not found under " << world_dir
              << " (need countries.gsd and regions.gsd)\n";
    return false;
  }

  const auto result = gsg::data::load_world(countries.string(), regions.string());
  if (!result.ok()) {
    std::cerr << "Failed to load world data from " << world_dir << '\n';
    for (const auto& err : result.errors) {
      std::cerr << "  " << gsg::data::format_error(err) << '\n';
    }
    return false;
  }

  std::cout << "World (PLACEHOLDER data from " << world_dir << ")\n"
            << "  countries=" << result.world->countries.size()
            << "  regions=" << result.world->regions.size() << '\n';
  return true;
}

} // namespace

int main(int argc, char** argv) {
  std::uint64_t days = 30;
  std::uint32_t speed = 1;
  std::uint64_t seed = 0xC0FFEEULL;
  bool start_paused = false;
  bool skip_world = false;
  std::string save_path;
  std::string load_path;
  fs::path world_dir{GSG_DEFAULT_WORLD_DIR};

  for (int i = 1; i < argc; ++i) {
    const std::string_view arg = argv[i];
    auto need_value = [&](const char* name) -> std::string_view {
      if (i + 1 >= argc) {
        std::cerr << "Missing value for " << name << '\n';
        std::exit(2);
      }
      return argv[++i];
    };

    if (arg == "--help" || arg == "-h") {
      print_usage(argv[0]);
      return 0;
    }
    if (arg == "--days") {
      std::uint64_t value = 0;
      if (!parse_u64_arg(need_value("--days"), value)) {
        std::cerr << "Invalid --days\n";
        return 2;
      }
      days = value;
      continue;
    }
    if (arg == "--speed") {
      std::uint64_t value = 0;
      if (!parse_u64_arg(need_value("--speed"), value) || value > 365u) {
        std::cerr << "Invalid --speed\n";
        return 2;
      }
      speed = static_cast<std::uint32_t>(value);
      continue;
    }
    if (arg == "--seed") {
      if (!parse_u64_arg(need_value("--seed"), seed)) {
        std::cerr << "Invalid --seed\n";
        return 2;
      }
      continue;
    }
    if (arg == "--world") {
      world_dir = fs::path{std::string{need_value("--world")}};
      continue;
    }
    if (arg == "--skip-world") {
      skip_world = true;
      continue;
    }
    if (arg == "--save") {
      save_path = std::string{need_value("--save")};
      continue;
    }
    if (arg == "--load") {
      load_path = std::string{need_value("--load")};
      continue;
    }
    if (arg == "--pause") {
      start_paused = true;
      continue;
    }
    std::cerr << "Unknown argument: " << arg << '\n';
    print_usage(argv[0]);
    return 2;
  }

  if (!skip_world) {
    if (!load_and_print_world(world_dir)) {
      return 1;
    }
  }

  gsg::SimulationConfig config{};
  config.rng_seed = seed;
  config.initial_speed = speed;
  config.start_paused = start_paused;
  gsg::Simulation sim{config};

  if (!load_path.empty()) {
    try {
      gsg::load_simulation(sim, load_path);
      std::cout << "Loaded save " << load_path << '\n';
    } catch (const std::exception& ex) {
      std::cerr << "Load failed: " << ex.what() << '\n';
      return 1;
    }
  }

  std::cout << "Start " << sim.clock().current_date().to_string()
            << " day_index=" << sim.clock().day_index()
            << " speed=" << sim.clock().speed()
            << " paused=" << (sim.clock().paused() ? "yes" : "no")
            << " rng=" << sim.rng().state() << '\n';

  // Advance exactly `days` ticks unless paused/speed 0. Speed controls ticks per step.
  std::uint64_t remaining = days;
  while (remaining > 0) {
    if (sim.clock().paused() || sim.clock().speed() == 0) {
      break;
    }
    const auto step = sim.clock().speed();
    const auto to_run =
        static_cast<std::uint32_t>(remaining < step ? remaining : static_cast<std::uint64_t>(step));
    for (std::uint32_t i = 0; i < to_run; ++i) {
      sim.clock().tick_one_day();
      (void)sim.rng().next_u64();
    }
    remaining -= to_run;
  }

  std::cout << "Now   " << sim.clock().current_date().to_string()
            << " day_index=" << sim.clock().day_index()
            << " rng=" << sim.rng().state() << '\n';

  if (!save_path.empty()) {
    try {
      gsg::save_simulation(sim, save_path);
      std::cout << "Saved " << save_path << '\n';
    } catch (const std::exception& ex) {
      std::cerr << "Save failed: " << ex.what() << '\n';
      return 1;
    }
  }

  return 0;
}
