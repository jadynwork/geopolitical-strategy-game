#include "gsg/data/loader.hpp"
#include "gsg/sim/report.hpp"
#include "gsg/sim/save.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/sim/world_state.hpp"
#include "test_harness.hpp"

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <string>

namespace fs = std::filesystem;

namespace {

[[nodiscard]] bool nearly_equal(double a, double b, double eps = 1e-9) {
  return std::fabs(a - b) < eps;
}

gsg::WorldState make_three_country_world() {
  gsg::WorldState world;
  gsg::CountryState a;
  a.id = "aaa";
  a.name = "Alpha";
  a.iso2 = "AA";
  a.capital_region = "aaa_cap";
  a.treasury = 120.0;
  a.debt = 15.0;
  a.army_strength = 0.0;
  gsg::CountryState b;
  b.id = "bbb";
  b.name = "Beta";
  b.iso2 = "BB";
  b.capital_region = "bbb_cap";
  b.treasury = 40.0;
  b.army_strength = 0.0;
  gsg::CountryState c;
  c.id = "ccc";
  c.name = "Gamma";
  c.iso2 = "CC";
  c.capital_region = "ccc_cap";
  c.treasury = 40.0;
  c.army_strength = 0.0;

  auto region = [](const char* id, const char* country, double unrest, bool rebel) {
    gsg::RegionState r;
    r.id = id;
    r.country = country;
    r.name = id;
    r.unrest = unrest;
    r.baseline_unrest = unrest;
    r.rebelling = rebel;
    r.rebelling_days = rebel ? 5u : 0u;
    r.population = gsg::EconomyParams::k_default_region_population;
    r.gdp = 1000.0;
    r.food = 1000.0;
    r.energy = 1000.0;
    r.materials = 1000.0;
    return r;
  };

  world.set_countries({a, b, c});
  world.set_regions({region("aaa_cap", "aaa", 0.2, false),
                     region("aaa_east", "aaa", 0.8, true),
                     region("bbb_cap", "bbb", 0.1, false),
                     region("ccc_cap", "ccc", 0.1, false)});
  return world;
}

} // namespace

GSG_TEST(player_country_set_clear_and_default_none) {
  auto world = make_three_country_world();
  GSG_EXPECT(world.player_country().empty());
  GSG_EXPECT(world.set_player_country("AA")); // iso2
  GSG_EXPECT(world.player_country() == "aaa");
  GSG_EXPECT(world.set_player_country("bbb"));
  GSG_EXPECT(world.player_country() == "bbb");
  GSG_EXPECT(!world.set_player_country("zzz"));
  GSG_EXPECT(world.player_country() == "bbb");
  GSG_EXPECT(world.set_player_country(""));
  GSG_EXPECT(world.player_country().empty());

  if (const char* env = std::getenv("GSG_DATA_ROOT")) {
    const fs::path root = fs::path(env) / "world" / "example";
    const auto result = gsg::data::load_world((root / "countries.gsd").string(),
                                              (root / "regions.gsd").string());
    GSG_EXPECT(result.ok());
    gsg::Simulation sim{};
    sim.load_world_data(*result.world);
    GSG_EXPECT(sim.world().player_country().empty());
  }
}

GSG_TEST(player_country_save_load_and_old_save) {
  auto world = make_three_country_world();
  GSG_EXPECT(world.set_player_country("ccc"));

  gsg::Simulation original{};
  {
    gsg::GameClock clock{gsg::CalendarDate{2026, 1, 1}};
    gsg::DeterministicRng rng{0x514A4E40ULL};
    original.replace_state(std::move(clock), std::move(rng), std::move(world));
  }
  const auto text = gsg::serialize_simulation(original);
  GSG_EXPECT(text.find("version=40") != std::string::npos);
  GSG_EXPECT(text.find("player_country=ccc") != std::string::npos);

  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, text);
  GSG_EXPECT(restored.world().player_country() == "ccc");

  auto base = make_three_country_world();
  gsg::Simulation v39_sim{};
  {
    gsg::GameClock clock{gsg::CalendarDate{2026, 1, 1}};
    gsg::DeterministicRng rng{1};
    v39_sim.replace_state(std::move(clock), std::move(rng), std::move(base));
  }
  auto v39_text = gsg::serialize_simulation(v39_sim);
  const auto pc = v39_text.find("player_country=");
  GSG_EXPECT(pc != std::string::npos);
  const auto line_end = v39_text.find('\n', pc);
  GSG_EXPECT(line_end != std::string::npos);
  v39_text.erase(pc, line_end - pc + 1);
  const auto ver = v39_text.find("version=40");
  GSG_EXPECT(ver != std::string::npos);
  v39_text.replace(ver, std::string("version=40").size(), "version=39");

  gsg::Simulation old{};
  gsg::deserialize_simulation(old, v39_text);
  GSG_EXPECT(old.world().player_country().empty());
  const auto upgraded = gsg::serialize_simulation(old);
  GSG_EXPECT(upgraded.find("version=40") != std::string::npos);
  GSG_EXPECT(upgraded.find("player_country=\n") != std::string::npos ||
             upgraded.find("player_country=\r\n") != std::string::npos);
}

GSG_TEST(country_summary_matches_underlying_state) {
  auto world = make_three_country_world();
  world.set_war("aaa", "ccc", true);
  world.set_sanction("aaa", "ccc", true);
  world.set_sanction("ccc", "aaa", true);
  // Alliance with a third country (sanctions/war are with ccc).
  world.set_alliance("aaa", "bbb", true);

  const auto date = gsg::CalendarDate{2026, 3, 15};
  const auto summary = gsg::make_country_summary(world, date, "aaa");
  GSG_EXPECT(summary.has_value());
  GSG_EXPECT(summary->id == "aaa");
  GSG_EXPECT(summary->iso2 == "AA");
  GSG_EXPECT(summary->name == "Alpha");
  GSG_EXPECT(summary->date.to_string() == "2026-03-15");
  GSG_EXPECT(nearly_equal(summary->treasury, 120.0));
  GSG_EXPECT(nearly_equal(summary->debt, 15.0));
  GSG_EXPECT(nearly_equal(summary->gdp, 2000.0)); // two owned regions
  GSG_EXPECT(nearly_equal(summary->unrest, 0.5)); // (0.2 + 0.8) / 2
  GSG_EXPECT(summary->rebelling_regions == 1);
  GSG_EXPECT(summary->allies.size() == 1);
  GSG_EXPECT(summary->allies[0] == "bbb");
  GSG_EXPECT(summary->wars.size() == 1);
  GSG_EXPECT(summary->wars[0] == "ccc");
  GSG_EXPECT(summary->sanctioning.size() == 1);
  GSG_EXPECT(summary->sanctioning[0] == "ccc");
  GSG_EXPECT(summary->sanctioned_by.size() == 1);
  GSG_EXPECT(summary->sanctioned_by[0] == "ccc");

  const auto text = gsg::format_country_summary(*summary);
  GSG_EXPECT(text.find("Summary AA (aaa) Alpha") != std::string::npos);
  GSG_EXPECT(text.find("treasury=") != std::string::npos);
  GSG_EXPECT(text.find("debt=") != std::string::npos);
  GSG_EXPECT(text.find("gdp=") != std::string::npos);
  GSG_EXPECT(text.find("unrest=") != std::string::npos);
  GSG_EXPECT(text.find("rebelling_regions=") != std::string::npos);
  GSG_EXPECT(text.find("tax_rate=") != std::string::npos);
  GSG_EXPECT(text.find("stability_spending=") != std::string::npos);
  GSG_EXPECT(text.find("education_investment=") != std::string::npos);
  GSG_EXPECT(text.find("healthcare_investment=") != std::string::npos);
  GSG_EXPECT(text.find("stances=") != std::string::npos);
  GSG_EXPECT(summary->stances.empty());
  GSG_EXPECT(text.find("allies=bbb") != std::string::npos);
  GSG_EXPECT(text.find("wars=ccc") != std::string::npos);
  GSG_EXPECT(text.find("sanctioning=ccc") != std::string::npos);
  GSG_EXPECT(text.find("sanctioned_by=ccc") != std::string::npos);

  // Matches full report aggregates for the same fields.
  const auto report = gsg::make_country_report(world, date, "AA");
  GSG_EXPECT(report.has_value());
  GSG_EXPECT(nearly_equal(summary->treasury, report->treasury));
  GSG_EXPECT(nearly_equal(summary->debt, report->debt));
  GSG_EXPECT(nearly_equal(summary->gdp, report->gdp));
  GSG_EXPECT(nearly_equal(summary->unrest, report->unrest));
  GSG_EXPECT(summary->rebelling_regions == report->rebelling_regions);
  GSG_EXPECT(summary->allies == report->allies);
  GSG_EXPECT(summary->wars == report->wars);
  GSG_EXPECT(summary->sanctioning == report->sanctioning);
  GSG_EXPECT(summary->sanctioned_by == report->sanctioned_by);
}

GSG_TEST(country_summary_unknown_iso_fails) {
  auto world = make_three_country_world();
  GSG_EXPECT(!gsg::make_country_summary(world, gsg::CalendarDate{2026, 1, 1}, "ZZ"));
}
