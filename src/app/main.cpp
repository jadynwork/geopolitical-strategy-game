#include "gsg/data/statistics.hpp"
#include "gsg/data/loader.hpp"
#include "gsg/sim/report.hpp"
#include "gsg/sim/save.hpp"
#include "gsg/sim/simulation.hpp"
#include "proof.hpp"
#include "gsg/sim/rules.hpp"

#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace fs = std::filesystem;

namespace {

#ifndef GSG_DEFAULT_WORLD_DIR
#define GSG_DEFAULT_WORLD_DIR "data/world/roster"
#endif

void print_usage(const char* argv0) {
  std::cerr
      << "Usage: " << argv0
      << " [--days N] [--speed S] [--seed SEED] [--world DIR]\n"
      << "       [--spend COUNTRY LEVEL] [--tax COUNTRY RATE] [--military COUNTRY LEVEL]\n"
      << "       [--invest COUNTRY LEVEL] [--educate COUNTRY LEVEL]\n"
      << "       [--healthcare COUNTRY LEVEL] [--anticorrupt COUNTRY LEVEL]\n"
      << "       [--police COUNTRY LEVEL] [--welfare COUNTRY LEVEL]\n"
      << "       [--research COUNTRY LEVEL] [--stability COUNTRY LEVEL]\n"
      << "       [--agriculture COUNTRY LEVEL] [--energy COUNTRY LEVEL]\n"
      << "       [--materials COUNTRY LEVEL] [--repay COUNTRY LEVEL]\n"
      << "       [--law COUNTRY LAW_ID]...\n"
      << "       [--stance FROM TO LEVEL] [--aid FROM TO AMOUNT]\n"
      << "       [--sanction FROM TO] [--unsanction FROM TO]\n"
      << "       [--war FROM TO] [--peace FROM TO]\n"
      << "       [--player COUNTRY] [--summary [ISO]] [--report ISO]\n"
      << "       [--save PATH] [--load PATH] [--pause] [--skip-world] [--forces]\n"
      << "       [--proof tanker|divergence|small|lockin|all]\n"
      << "  Headless runner: load placeholder world, optional player decisions, advance days.\n"
      << "  --spend ID L     Set public spending_level in [0,1] (default 0.5)\n"
      << "  --tax ID R       Set tax_rate in [0,1] (default 0.5)\n"
      << "  --military ID L  Set military_spending in [0,1] (default 0.25)\n"
      << "  --invest ID L    Set infrastructure_investment in [0,1] (default 0)\n"
      << "  --educate ID L   Set education_investment in [0,1] (default 0)\n"
      << "  --healthcare ID L Set healthcare_investment in [0,1] (default 0)\n"
      << "  --anticorrupt ID L Set anti_corruption_spending in [0,1] (default 0)\n"
      << "  --police ID L    Set policing_spending in [0,1] (default 0)\n"
      << "  --welfare ID L   Set welfare_spending in [0,1] (default 0)\n"
      << "  --research ID L  Set research_spending in [0,1] (default 0)\n"
      << "  --stability ID L Set stability_spending in [0,1] (default 0)\n"
      << "  --agriculture ID L Set agriculture_spending in [0,1] (default 0)\n"
      << "  --energy ID L    Set energy_spending in [0,1] (default 0)\n"
      << "  --materials ID L Set materials_spending in [0,1] (default 0)\n"
      << "  --repay ID L     Set debt_repayment in [0,1] (default 0)\n"
      << "  --law ID LAW     Enact a law at the start (repeatable, e.g. civil_service_reform;\n"
      << "                   the headless runner skips the cooldown between them)\n"
      << "  --stance A B L   Set A's stance toward B in [-1,1] (default 0)\n"
      << "  --aid A B N      Send treasury aid from A to B (N >= 0; capped by A's treasury)\n"
      << "  --sanction A B   A imposes sanctions on B\n"
      << "  --unsanction A B A lifts sanctions on B\n"
      << "  --war A B        A and B enter mutual war (political state only)\n"
      << "  --peace A B      A and B make peace\n"
      << "  --player ID      Set the player-controlled country (id or iso2; empty clears)\n"
      << "  --summary [ISO]  Print compact country summary (defaults to --player)\n"
      << "  --report ISO     After days, print full country report (id or iso2)\n"
      << "  --world DIR      Directory with countries.gsd and regions.gsd\n"
      << "  --forces         Load region_geo.csv, give every country its starting\n"
      << "                   companies, and print a forces summary at the end\n"
      << "  --proof NAME     Run an inertia proof scenario (docs/INERTIA_ARCHITECTURE.md\n"
      << "                   section 6) with its controls and exit 1 if a check fails\n";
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

[[nodiscard]] bool parse_f64_arg(std::string_view text, double& out) {
  try {
    std::size_t idx = 0;
    const auto value = std::stod(std::string{text}, &idx);
    if (idx != text.size()) {
      return false;
    }
    out = value;
    return true;
  } catch (...) {
    return false;
  }
}

[[nodiscard]] std::optional<gsg::data::WorldData> load_world_pack(const fs::path& world_dir) {
  const auto countries = world_dir / "countries.gsd";
  const auto regions = world_dir / "regions.gsd";
  if (!fs::exists(countries) || !fs::exists(regions)) {
    std::cerr << "World data not found under " << world_dir
              << " (need countries.gsd and regions.gsd)\n";
    return std::nullopt;
  }

  const auto result = gsg::data::load_world(countries.string(), regions.string());
  if (!result.ok()) {
    std::cerr << "Failed to load world data from " << world_dir << '\n';
    for (const auto& err : result.errors) {
      std::cerr << "  " << gsg::data::format_error(err) << '\n';
    }
    return std::nullopt;
  }
  return result.world;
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
  std::optional<std::pair<std::string, double>> spend_decision;
  std::optional<std::pair<std::string, double>> tax_decision;
  std::optional<std::pair<std::string, double>> military_decision;
  std::optional<std::pair<std::string, double>> invest_decision;
  std::optional<std::pair<std::string, double>> educate_decision;
  std::optional<std::pair<std::string, double>> healthcare_decision;
  std::optional<std::pair<std::string, double>> anticorrupt_decision;
  std::optional<std::pair<std::string, double>> police_decision;
  std::optional<std::pair<std::string, double>> welfare_decision;
  std::optional<std::pair<std::string, double>> research_decision;
  std::optional<std::pair<std::string, double>> stability_decision;
  std::optional<std::pair<std::string, double>> agriculture_decision;
  std::optional<std::pair<std::string, double>> energy_decision;
  std::optional<std::pair<std::string, double>> materials_decision;
  std::optional<std::pair<std::string, double>> repay_decision;
  std::vector<std::pair<std::string, std::string>> law_decisions;
  std::optional<std::tuple<std::string, std::string, double>> stance_decision;
  std::optional<std::tuple<std::string, std::string, double>> aid_decision;
  std::optional<std::pair<std::string, std::string>> sanction_decision;
  std::optional<std::pair<std::string, std::string>> unsanction_decision;
  std::optional<std::pair<std::string, std::string>> war_decision;
  std::optional<std::pair<std::string, std::string>> peace_decision;
  std::optional<std::string> player_country;
  bool summary_requested = false;
  std::optional<std::string> summary_iso;
  std::optional<std::string> report_iso;
  bool forces = false;
  std::optional<std::string> proof_name;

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
    if (arg == "--spend") {
      const auto country = std::string{need_value("--spend")};
      double level = 0.0;
      if (!parse_f64_arg(need_value("--spend level"), level) || level < 0.0 || level > 1.0) {
        std::cerr << "Invalid --spend level (need COUNTRY and LEVEL in [0,1])\n";
        return 2;
      }
      spend_decision = std::make_pair(country, level);
      continue;
    }
    if (arg == "--tax") {
      const auto country = std::string{need_value("--tax")};
      double rate = 0.0;
      if (!parse_f64_arg(need_value("--tax rate"), rate) || rate < 0.0 || rate > 1.0) {
        std::cerr << "Invalid --tax rate (need COUNTRY and RATE in [0,1])\n";
        return 2;
      }
      tax_decision = std::make_pair(country, rate);
      continue;
    }
    if (arg == "--military") {
      const auto country = std::string{need_value("--military")};
      double level = 0.0;
      if (!parse_f64_arg(need_value("--military level"), level) || level < 0.0 || level > 1.0) {
        std::cerr << "Invalid --military level (need COUNTRY and LEVEL in [0,1])\n";
        return 2;
      }
      military_decision = std::make_pair(country, level);
      continue;
    }
    if (arg == "--invest") {
      const auto country = std::string{need_value("--invest")};
      double level = 0.0;
      if (!parse_f64_arg(need_value("--invest level"), level) || level < 0.0 || level > 1.0) {
        std::cerr << "Invalid --invest level (need COUNTRY and LEVEL in [0,1])\n";
        return 2;
      }
      invest_decision = std::make_pair(country, level);
      continue;
    }
    if (arg == "--educate") {
      const auto country = std::string{need_value("--educate")};
      double level = 0.0;
      if (!parse_f64_arg(need_value("--educate level"), level) || level < 0.0 || level > 1.0) {
        std::cerr << "Invalid --educate level (need COUNTRY and LEVEL in [0,1])\n";
        return 2;
      }
      educate_decision = std::make_pair(country, level);
      continue;
    }
    if (arg == "--healthcare") {
      const auto country = std::string{need_value("--healthcare")};
      double level = 0.0;
      if (!parse_f64_arg(need_value("--healthcare level"), level) || level < 0.0 ||
          level > 1.0) {
        std::cerr << "Invalid --healthcare level (need COUNTRY and LEVEL in [0,1])\n";
        return 2;
      }
      healthcare_decision = std::make_pair(country, level);
      continue;
    }
    if (arg == "--anticorrupt") {
      const auto country = std::string{need_value("--anticorrupt")};
      double level = 0.0;
      if (!parse_f64_arg(need_value("--anticorrupt level"), level) || level < 0.0 ||
          level > 1.0) {
        std::cerr << "Invalid --anticorrupt level (need COUNTRY and LEVEL in [0,1])\n";
        return 2;
      }
      anticorrupt_decision = std::make_pair(country, level);
      continue;
    }
    if (arg == "--police") {
      const auto country = std::string{need_value("--police")};
      double level = 0.0;
      if (!parse_f64_arg(need_value("--police level"), level) || level < 0.0 ||
          level > 1.0) {
        std::cerr << "Invalid --police level (need COUNTRY and LEVEL in [0,1])\n";
        return 2;
      }
      police_decision = std::make_pair(country, level);
      continue;
    }
    if (arg == "--welfare") {
      const auto country = std::string{need_value("--welfare")};
      double level = 0.0;
      if (!parse_f64_arg(need_value("--welfare level"), level) || level < 0.0 ||
          level > 1.0) {
        std::cerr << "Invalid --welfare level (need COUNTRY and LEVEL in [0,1])\n";
        return 2;
      }
      welfare_decision = std::make_pair(country, level);
      continue;
    }
    if (arg == "--research") {
      const auto country = std::string{need_value("--research")};
      double level = 0.0;
      if (!parse_f64_arg(need_value("--research level"), level) || level < 0.0 ||
          level > 1.0) {
        std::cerr << "Invalid --research level (need COUNTRY and LEVEL in [0,1])\n";
        return 2;
      }
      research_decision = std::make_pair(country, level);
      continue;
    }
    if (arg == "--stability") {
      const auto country = std::string{need_value("--stability")};
      double level = 0.0;
      if (!parse_f64_arg(need_value("--stability level"), level) || level < 0.0 ||
          level > 1.0) {
        std::cerr << "Invalid --stability level (need COUNTRY and LEVEL in [0,1])\n";
        return 2;
      }
      stability_decision = std::make_pair(country, level);
      continue;
    }
    if (arg == "--agriculture") {
      const auto country = std::string{need_value("--agriculture")};
      double level = 0.0;
      if (!parse_f64_arg(need_value("--agriculture level"), level) || level < 0.0 ||
          level > 1.0) {
        std::cerr << "Invalid --agriculture level (need COUNTRY and LEVEL in [0,1])\n";
        return 2;
      }
      agriculture_decision = std::make_pair(country, level);
      continue;
    }
    if (arg == "--energy") {
      const auto country = std::string{need_value("--energy")};
      double level = 0.0;
      if (!parse_f64_arg(need_value("--energy level"), level) || level < 0.0 ||
          level > 1.0) {
        std::cerr << "Invalid --energy level (need COUNTRY and LEVEL in [0,1])\n";
        return 2;
      }
      energy_decision = std::make_pair(country, level);
      continue;
    }
    if (arg == "--materials") {
      const auto country = std::string{need_value("--materials")};
      double level = 0.0;
      if (!parse_f64_arg(need_value("--materials level"), level) || level < 0.0 ||
          level > 1.0) {
        std::cerr << "Invalid --materials level (need COUNTRY and LEVEL in [0,1])\n";
        return 2;
      }
      materials_decision = std::make_pair(country, level);
      continue;
    }
    if (arg == "--repay") {
      const auto country = std::string{need_value("--repay")};
      double level = 0.0;
      if (!parse_f64_arg(need_value("--repay level"), level) || level < 0.0 || level > 1.0) {
        std::cerr << "Invalid --repay level (need COUNTRY and LEVEL in [0,1])\n";
        return 2;
      }
      repay_decision = std::make_pair(country, level);
      continue;
    }
    if (arg == "--law") {
      const auto country = std::string{need_value("--law")};
      const auto law = std::string{need_value("--law id")};
      law_decisions.emplace_back(country, law);
      continue;
    }
    if (arg == "--stance") {
      const auto from = std::string{need_value("--stance")};
      const auto toward = std::string{need_value("--stance toward")};
      double level = 0.0;
      if (!parse_f64_arg(need_value("--stance level"), level) || level < -1.0 ||
          level > 1.0) {
        std::cerr << "Invalid --stance (need FROM TO LEVEL in [-1,1])\n";
        return 2;
      }
      stance_decision = std::make_tuple(from, toward, level);
      continue;
    }
    if (arg == "--aid") {
      const auto from = std::string{need_value("--aid")};
      const auto to = std::string{need_value("--aid to")};
      double amount = 0.0;
      if (!parse_f64_arg(need_value("--aid amount"), amount) || amount < 0.0) {
        std::cerr << "Invalid --aid (need FROM TO AMOUNT with AMOUNT >= 0)\n";
        return 2;
      }
      aid_decision = std::make_tuple(from, to, amount);
      continue;
    }
    if (arg == "--sanction") {
      const auto from = std::string{need_value("--sanction")};
      const auto toward = std::string{need_value("--sanction toward")};
      sanction_decision = std::make_pair(from, toward);
      continue;
    }
    if (arg == "--unsanction") {
      const auto from = std::string{need_value("--unsanction")};
      const auto toward = std::string{need_value("--unsanction toward")};
      unsanction_decision = std::make_pair(from, toward);
      continue;
    }
    if (arg == "--war") {
      const auto a = std::string{need_value("--war")};
      const auto b = std::string{need_value("--war other")};
      war_decision = std::make_pair(a, b);
      continue;
    }
    if (arg == "--peace") {
      const auto a = std::string{need_value("--peace")};
      const auto b = std::string{need_value("--peace other")};
      peace_decision = std::make_pair(a, b);
      continue;
    }
    if (arg == "--player") {
      player_country = std::string{need_value("--player")};
      continue;
    }
    if (arg == "--summary") {
      summary_requested = true;
      if (i + 1 < argc) {
        const std::string_view next = argv[i + 1];
        if (!next.empty() && next.front() != '-') {
          summary_iso = std::string{need_value("--summary")};
        }
      }
      continue;
    }
    if (arg == "--report") {
      report_iso = std::string{need_value("--report")};
      if (report_iso->empty()) {
        std::cerr << "Invalid --report (need ISO country id or iso2)\n";
        return 2;
      }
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
    if (arg == "--forces") {
      forces = true;
      continue;
    }
    if (arg == "--load") {
      load_path = std::string{need_value("--load")};
      continue;
    }
    if (arg == "--proof") {
      proof_name = std::string{need_value("--proof")};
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

  // Unit specs, laws and site economics (fix log item 28) sit beside the
  // world pack in rules/; without them the compiled defaults stay.
  if (const auto rules = gsg::load_rules((world_dir.parent_path() / "rules").string()); !rules.ok) {
    std::cerr << "Bad rules file: " << rules.error << '\n';
    return 1;
  }

  if (proof_name) {
    return gsg::proof::run(*proof_name, seed, world_dir);
  }

  gsg::SimulationConfig config{};
  config.rng_seed = seed;
  config.initial_speed = speed;
  config.start_paused = start_paused;
  gsg::Simulation sim{config};

  // What a save from an earlier build is filled in from.
  std::optional<gsg::data::WorldData> world;
  std::vector<gsg::data::StatRow> rows;
  std::shared_ptr<const gsg::RegionMap> region_map;
  if (!skip_world) {
    world = load_world_pack(world_dir);
    if (!world) {
      return 1;
    }
    sim.load_world_data(*world);
    std::cout << "World (data from " << world_dir << ")\n"
              << "  countries=" << sim.world().country_count()
              << "  regions=" << sim.world().region_count() << '\n';
    // Sourced national statistics sit next to the roster
    // (data/world/statistics). They seed the external sector (stage 5).
    fs::path roster_dir = world_dir;
    if (!roster_dir.has_filename()) {
      roster_dir = roster_dir.parent_path();
    }
    const fs::path stats = roster_dir.parent_path() / "statistics" / "indicators.csv";
    if (fs::exists(stats)) {
      std::string error;
      rows = gsg::data::load_statistics_file(stats.string(), error);
      if (!error.empty()) {
        std::cerr << "Statistics not loaded from " << stats << ": " << error << '\n';
        rows.clear();
      } else {
        const std::size_t active = sim.world().seed_external_sector(rows);
        std::cout << "  external sector from " << stats << ": " << active
                  << " countries trade\n";
      }
    }
    // Program levels start neutral even without the pack (D-017).
    (void)sim.world().seed_starting_programs(rows);
    // Farmland and deposits decide who is short of what (D-059). A save
    // already holds its own output.
    const fs::path geo = roster_dir / "region_geo.csv";
    if (forces || fs::exists(geo)) {
      try {
        region_map = gsg::load_region_map(geo.string());
      } catch (const std::exception& ex) {
        std::cerr << "Region map not loaded: " << ex.what() << '\n';
      }
    }
    if (region_map && load_path.empty()) {
      (void)sim.world().seed_goods_output(*region_map);
    }
    if (forces) {
      if (region_map) {
        sim.world().forces().set_map(region_map);
        std::cout << "  region map from " << geo << ": " << region_map->regions.size()
                  << " regions\n";
      }
      if (load_path.empty()) {
        gsg::seed_starting_forces(sim.world());
        std::cout << "  starting companies=" << sim.world().forces().companies().size() << '\n';
      }
    }
  }

  if (!load_path.empty()) {
    try {
      gsg::load_simulation(sim, load_path);
      std::cout << "Loaded save " << load_path << '\n';
      std::cout << "World from save: countries=" << sim.world().country_count()
                << " regions=" << sim.world().region_count() << '\n';
      if (world) {
        const auto filled =
            sim.world().fill_in_older_save(*world, rows, region_map.get());
        if (filled.any()) {
          std::cout << "Save from an earlier build, filled in:"
                    << (filled.trade ? " trade" : "") << (filled.ratings ? " ratings" : "")
                    << (filled.politics ? " politics" : "") << (filled.goods ? " goods" : "")
                    << (filled.companies ? " companies" : "") << '\n';
        }
      }
    } catch (const std::exception& ex) {
      std::cerr << "Load failed: " << ex.what() << '\n';
      return 1;
    }
  }

  if (spend_decision) {
    if (!sim.world().set_spending_level(spend_decision->first, spend_decision->second)) {
      std::cerr << "Unknown country for --spend: " << spend_decision->first << '\n';
      return 1;
    }
    std::cout << "Decision: spending_level " << spend_decision->first << "="
              << spend_decision->second << '\n';
  }
  if (tax_decision) {
    if (!sim.world().set_tax_rate(tax_decision->first, tax_decision->second)) {
      std::cerr << "Unknown country for --tax: " << tax_decision->first << '\n';
      return 1;
    }
    std::cout << "Decision: tax_rate " << tax_decision->first << "=" << tax_decision->second
              << '\n';
  }
  if (military_decision) {
    if (!sim.world().set_military_spending(military_decision->first, military_decision->second)) {
      std::cerr << "Unknown country for --military: " << military_decision->first << '\n';
      return 1;
    }
    std::cout << "Decision: military_spending " << military_decision->first << "="
              << military_decision->second << '\n';
  }
  if (invest_decision) {
    if (!sim.world().set_infrastructure_investment(invest_decision->first,
                                                   invest_decision->second)) {
      std::cerr << "Unknown country for --invest: " << invest_decision->first << '\n';
      return 1;
    }
    std::cout << "Decision: infrastructure_investment " << invest_decision->first << "="
              << invest_decision->second << '\n';
  }
  if (educate_decision) {
    if (!sim.world().set_education_investment(educate_decision->first,
                                              educate_decision->second)) {
      std::cerr << "Unknown country for --educate: " << educate_decision->first << '\n';
      return 1;
    }
    std::cout << "Decision: education_investment " << educate_decision->first << "="
              << educate_decision->second << '\n';
  }
  if (healthcare_decision) {
    if (!sim.world().set_healthcare_investment(healthcare_decision->first,
                                               healthcare_decision->second)) {
      std::cerr << "Unknown country for --healthcare: " << healthcare_decision->first
                << '\n';
      return 1;
    }
    std::cout << "Decision: healthcare_investment " << healthcare_decision->first << "="
              << healthcare_decision->second << '\n';
  }
  if (anticorrupt_decision) {
    if (!sim.world().set_anti_corruption_spending(anticorrupt_decision->first,
                                                  anticorrupt_decision->second)) {
      std::cerr << "Unknown country for --anticorrupt: " << anticorrupt_decision->first
                << '\n';
      return 1;
    }
    std::cout << "Decision: anti_corruption_spending " << anticorrupt_decision->first
              << "=" << anticorrupt_decision->second << '\n';
  }
  if (police_decision) {
    if (!sim.world().set_policing_spending(police_decision->first,
                                           police_decision->second)) {
      std::cerr << "Unknown country for --police: " << police_decision->first << '\n';
      return 1;
    }
    std::cout << "Decision: policing_spending " << police_decision->first << "="
              << police_decision->second << '\n';
  }
  if (welfare_decision) {
    if (!sim.world().set_welfare_spending(welfare_decision->first,
                                          welfare_decision->second)) {
      std::cerr << "Unknown country for --welfare: " << welfare_decision->first << '\n';
      return 1;
    }
    std::cout << "Decision: welfare_spending " << welfare_decision->first << "="
              << welfare_decision->second << '\n';
  }
  if (research_decision) {
    if (!sim.world().set_research_spending(research_decision->first,
                                           research_decision->second)) {
      std::cerr << "Unknown country for --research: " << research_decision->first
                << '\n';
      return 1;
    }
    std::cout << "Decision: research_spending " << research_decision->first << "="
              << research_decision->second << '\n';
  }
  if (stability_decision) {
    if (!sim.world().set_stability_spending(stability_decision->first,
                                            stability_decision->second)) {
      std::cerr << "Unknown country for --stability: " << stability_decision->first
                << '\n';
      return 1;
    }
    std::cout << "Decision: stability_spending " << stability_decision->first << "="
              << stability_decision->second << '\n';
  }
  if (agriculture_decision) {
    if (!sim.world().set_agriculture_spending(agriculture_decision->first,
                                              agriculture_decision->second)) {
      std::cerr << "Unknown country for --agriculture: " << agriculture_decision->first
                << '\n';
      return 1;
    }
    std::cout << "Decision: agriculture_spending " << agriculture_decision->first
              << "=" << agriculture_decision->second << '\n';
  }
  if (energy_decision) {
    if (!sim.world().set_energy_spending(energy_decision->first,
                                         energy_decision->second)) {
      std::cerr << "Unknown country for --energy: " << energy_decision->first << '\n';
      return 1;
    }
    std::cout << "Decision: energy_spending " << energy_decision->first << "="
              << energy_decision->second << '\n';
  }
  if (materials_decision) {
    if (!sim.world().set_materials_spending(materials_decision->first,
                                            materials_decision->second)) {
      std::cerr << "Unknown country for --materials: " << materials_decision->first
                << '\n';
      return 1;
    }
    std::cout << "Decision: materials_spending " << materials_decision->first << "="
              << materials_decision->second << '\n';
  }
  if (repay_decision) {
    if (!sim.world().set_debt_repayment(repay_decision->first, repay_decision->second)) {
      std::cerr << "Unknown country for --repay: " << repay_decision->first << '\n';
      return 1;
    }
    std::cout << "Decision: debt_repayment " << repay_decision->first << "="
              << repay_decision->second << '\n';
  }
  for (const auto& [country, law] : law_decisions) {
    // One law per call; the cooldown would refuse a second one, so the
    // headless runner clears it between them.
    if (auto* c = sim.world().find_country(country)) {
      c->government.cooldown_days = 0;
    }
    const auto why = sim.world().enact_law(country, law);
    if (why != gsg::LawError::None) {
      std::cerr << "--law " << country << ' ' << law << ": " << gsg::law_error_text(why) << '\n';
      return 1;
    }
    std::cout << "Decision: law " << country << "=" << law << '\n';
  }
  if (stance_decision) {
    const auto& from = std::get<0>(*stance_decision);
    const auto& toward = std::get<1>(*stance_decision);
    const double level = std::get<2>(*stance_decision);
    if (!sim.world().set_stance(from, toward, level)) {
      std::cerr << "Unknown country for --stance: " << from << " / " << toward << '\n';
      return 1;
    }
    std::cout << "Decision: stance " << from << "->" << toward << "=" << level << '\n';
  }
  if (aid_decision) {
    const auto& from = std::get<0>(*aid_decision);
    const auto& to = std::get<1>(*aid_decision);
    const double amount = std::get<2>(*aid_decision);
    if (from == to) {
      std::cerr << "Invalid --aid: country cannot aid itself\n";
      return 1;
    }
    if (!sim.world().send_aid(from, to, amount)) {
      std::cerr << "Unknown country for --aid: " << from << " / " << to << '\n';
      return 1;
    }
    std::cout << "Decision: aid " << from << "->" << to << " amount=" << amount << '\n';
  }
  if (sanction_decision) {
    const auto& from = sanction_decision->first;
    const auto& toward = sanction_decision->second;
    if (from == toward) {
      std::cerr << "Invalid --sanction: country cannot sanction itself\n";
      return 1;
    }
    if (!sim.world().set_sanction(from, toward, true)) {
      std::cerr << "Unknown country for --sanction: " << from << " / " << toward
                << '\n';
      return 1;
    }
    std::cout << "Decision: sanction " << from << "->" << toward << '\n';
  }
  if (unsanction_decision) {
    const auto& from = unsanction_decision->first;
    const auto& toward = unsanction_decision->second;
    if (from == toward) {
      std::cerr << "Invalid --unsanction: country cannot unsanction itself\n";
      return 1;
    }
    if (!sim.world().set_sanction(from, toward, false)) {
      std::cerr << "Unknown country for --unsanction: " << from << " / " << toward
                << '\n';
      return 1;
    }
    std::cout << "Decision: unsanction " << from << "->" << toward << '\n';  }
  if (war_decision) {
    const auto& a = war_decision->first;
    const auto& b = war_decision->second;
    if (a == b) {
      std::cerr << "Invalid --war: country cannot declare war on itself\n";
      return 1;
    }
    if (!sim.world().set_war(a, b, true)) {
      std::cerr << "Unknown country for --war: " << a << " / " << b << '\n';
      return 1;
    }
    std::cout << "Decision: war " << a << "<->" << b << '\n';
  }
  if (peace_decision) {
    const auto& a = peace_decision->first;
    const auto& b = peace_decision->second;
    if (a == b) {
      std::cerr << "Invalid --peace: country cannot make peace with itself\n";
      return 1;
    }
    if (!sim.world().set_war(a, b, false)) {
      std::cerr << "Unknown country for --peace: " << a << " / " << b << '\n';
      return 1;
    }
    std::cout << "Decision: peace " << a << "<->" << b << '\n';
  }
  if (player_country) {
    if (!sim.world().set_player_country(*player_country)) {
      std::cerr << "Unknown country for --player: " << *player_country << '\n';
      return 1;
    }
    std::cout << "Decision: player_country=" << sim.world().player_country() << '\n';
  }

  std::cout << "Start " << sim.clock().current_date().to_string()
            << " day_index=" << sim.clock().day_index()
            << " speed=" << sim.clock().speed()
            << " paused=" << (sim.clock().paused() ? "yes" : "no")
            << " rng=" << sim.rng().state() << '\n';

  std::uint64_t remaining = days;
  while (remaining > 0) {
    if (sim.clock().paused() || sim.clock().speed() == 0) {
      break;
    }
    const auto step = sim.clock().speed();
    const auto to_run =
        static_cast<std::uint32_t>(remaining < step ? remaining : static_cast<std::uint64_t>(step));
    for (std::uint32_t i = 0; i < to_run; ++i) {
      sim.tick_one_day();
    }
    remaining -= to_run;
  }

  std::cout << "Now   " << sim.clock().current_date().to_string()
            << " day_index=" << sim.clock().day_index()
            << " day_reached=" << sim.clock().current_date().to_string()
            << " countries=" << sim.world().country_count()
            << " regions=" << sim.world().region_count()
            << " rng=" << sim.rng().state() << '\n';

  const gsg::CountryState* sample = sim.world().find_country("USA");
  if (sample == nullptr) {
    sample = sim.world().find_country("usa");
  }
  if (sample == nullptr && !sim.world().countries().empty()) {
    sample = &sim.world().countries().front();
  }
  if (sample != nullptr) {
    std::cout << "Treasury (PLACEHOLDER) " << sample->id << '=' << sample->treasury
              << " debt=" << sample->debt << " debt_repayment=" << sample->debt_repayment
              << " spending_level=" << sample->spending_level << " tax_rate=" << sample->tax_rate
              << " military_spending=" << sample->military_spending
              << " army_strength=" << sample->army_strength
              << " infrastructure_investment=" << sample->infrastructure_investment
              << " education_investment=" << sample->education_investment
              << " healthcare_investment=" << sample->healthcare_investment
              << " anti_corruption_spending=" << sample->anti_corruption_spending
              << " policing_spending=" << sample->policing_spending
              << " welfare_spending=" << sample->welfare_spending
              << " research_spending=" << sample->research_spending
              << " stability_spending=" << sample->stability_spending
              << " agriculture_spending=" << sample->agriculture_spending
              << " energy_spending=" << sample->energy_spending
              << " materials_spending=" << sample->materials_spending << '\n';
  }

  if (forces) {
    const auto& f = sim.world().forces();
    std::size_t captured = 0;
    for (const auto& r : f.recent_reports()) {
      if (r.region_captured) {
        ++captured;
      }
    }
    std::cout << "Forces companies=" << f.companies().size()
              << " pending_engagements=" << f.engagements().size()
              << " recent_engagements=" << f.recent_reports().size()
              << " recent_captures=" << captured << " resource_sites=" << f.sites().size()
              << '\n';
    for (const auto& r : f.recent_reports()) {
      std::cout << "  day " << r.day << " " << r.region << ": " << r.attacker_name << " ("
                << r.attacker_country << ") vs " << r.defender_name << " (" << r.defender_country
                << ") -> "
                << (r.outcome.winner == gsg::EngagementWinner::Attacker   ? "attacker"
                    : r.outcome.winner == gsg::EngagementWinner::Defender ? "defender"
                                                                          : "inconclusive")
                << (r.region_captured ? ", captured" : "") << '\n';
    }
  }

  if (summary_requested) {
    std::string iso;
    if (summary_iso && !summary_iso->empty()) {
      iso = *summary_iso;
    } else {
      iso = sim.world().player_country();
    }
    if (iso.empty()) {
      std::cerr << "Missing country for --summary (pass ISO or set --player)\n";
      return 1;
    }
    const auto summary =
        gsg::make_country_summary(sim.world(), sim.clock().current_date(), iso);
    if (!summary) {
      std::cerr << "Unknown country for --summary: " << iso << '\n';
      return 1;
    }
    std::cout << gsg::format_country_summary(*summary);
  }

  if (report_iso) {
    const auto report =
        gsg::make_country_report(sim.world(), sim.clock().current_date(), *report_iso);
    if (!report) {
      std::cerr << "Unknown country for --report: " << *report_iso << '\n';
      return 1;
    }
    std::cout << gsg::format_country_report(*report);
  }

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
