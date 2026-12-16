#include "gsg/data/loader.hpp"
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
  a.treasury = 100.0;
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

  auto region = [](const char* id, const char* country) {
    gsg::RegionState r;
    r.id = id;
    r.country = country;
    r.name = id;
    r.population = gsg::EconomyParams::k_default_region_population;
    r.gdp = 1000.0;
    r.food = 1000.0;
    r.energy = 1000.0;
    r.materials = 1000.0;
    return r;
  };

  world.set_countries({a, b, c});
  world.set_regions({region("aaa_cap", "aaa"), region("bbb_cap", "bbb"),
                     region("ccc_cap", "ccc")});
  return world;
}

} // namespace

GSG_TEST(player_actions_from_player_country) {
  auto world = make_three_country_world();
  GSG_EXPECT(world.set_player_country("aaa"));

  GSG_EXPECT(world.apply_player_action(gsg::WorldState::PlayerAction::ImposeSanction, "bbb"));
  GSG_EXPECT(world.sanctioning("aaa", "bbb"));
  GSG_EXPECT(!world.sanctioning("bbb", "aaa"));

  GSG_EXPECT(world.apply_player_action(gsg::WorldState::PlayerAction::LiftSanction, "BB"));
  GSG_EXPECT(!world.sanctioning("aaa", "bbb"));

  const double aaa_before = world.find_country("aaa")->treasury;
  const double bbb_before = world.find_country("bbb")->treasury;
  GSG_EXPECT(world.apply_player_action(gsg::WorldState::PlayerAction::SendAid, "bbb", 10.0));
  GSG_EXPECT(nearly_equal(world.find_country("aaa")->treasury, aaa_before - 10.0));
  GSG_EXPECT(nearly_equal(world.find_country("bbb")->treasury, bbb_before + 10.0));
  GSG_EXPECT(nearly_equal(world.find_country("aaa")->last_aid_sent, 10.0));
  GSG_EXPECT(nearly_equal(world.find_country("bbb")->last_aid_received, 10.0));

  GSG_EXPECT(world.apply_player_action(gsg::WorldState::PlayerAction::DeclareWar, "ccc"));
  GSG_EXPECT(world.at_war("aaa", "ccc"));
  GSG_EXPECT(world.relation_between("aaa", "ccc") <=
             gsg::EconomyParams::k_relation_hostile_threshold);

  GSG_EXPECT(world.apply_player_action(gsg::WorldState::PlayerAction::MakePeace, "CC"));
  GSG_EXPECT(!world.at_war("aaa", "ccc"));
}

GSG_TEST(player_actions_reject_no_player_and_self_and_missing) {
  auto world = make_three_country_world();
  GSG_EXPECT(world.player_country().empty());

  GSG_EXPECT(!world.apply_player_action(gsg::WorldState::PlayerAction::ImposeSanction, "bbb"));
  GSG_EXPECT(!world.apply_player_action(gsg::WorldState::PlayerAction::LiftSanction, "bbb"));
  GSG_EXPECT(!world.apply_player_action(gsg::WorldState::PlayerAction::SendAid, "bbb", 1.0));
  GSG_EXPECT(!world.apply_player_action(gsg::WorldState::PlayerAction::DeclareWar, "bbb"));
  GSG_EXPECT(!world.apply_player_action(gsg::WorldState::PlayerAction::MakePeace, "bbb"));
  GSG_EXPECT(!world.sanctioning("aaa", "bbb"));
  GSG_EXPECT(!world.at_war("aaa", "bbb"));

  GSG_EXPECT(world.set_player_country("bbb"));
  GSG_EXPECT(!world.apply_player_action(gsg::WorldState::PlayerAction::ImposeSanction, "bbb"));
  GSG_EXPECT(!world.apply_player_action(gsg::WorldState::PlayerAction::ImposeSanction, "BB"));
  GSG_EXPECT(!world.apply_player_action(gsg::WorldState::PlayerAction::SendAid, "bbb", 1.0));
  GSG_EXPECT(!world.apply_player_action(gsg::WorldState::PlayerAction::DeclareWar, "bbb"));
  GSG_EXPECT(!world.sanctioning("bbb", "bbb"));
  GSG_EXPECT(!world.at_war("bbb", "bbb"));

  GSG_EXPECT(!world.apply_player_action(gsg::WorldState::PlayerAction::ImposeSanction, "zzz"));
  GSG_EXPECT(!world.apply_player_action(gsg::WorldState::PlayerAction::ImposeSanction, ""));
  GSG_EXPECT(!world.apply_player_action(gsg::WorldState::PlayerAction::SendAid, "aaa", -1.0));
}

GSG_TEST(player_actions_save_load_keeps_player_country) {
  auto world = make_three_country_world();
  GSG_EXPECT(world.set_player_country("ccc"));
  GSG_EXPECT(world.apply_player_action(gsg::WorldState::PlayerAction::ImposeSanction, "aaa"));
  GSG_EXPECT(world.apply_player_action(gsg::WorldState::PlayerAction::DeclareWar, "bbb"));

  gsg::Simulation original{};
  {
    gsg::GameClock clock{gsg::CalendarDate{2026, 1, 1}};
    gsg::DeterministicRng rng{0x514A4E41ULL};
    original.replace_state(std::move(clock), std::move(rng), std::move(world));
  }
  const auto text = gsg::serialize_simulation(original);
  GSG_EXPECT(text.find("player_country=ccc") != std::string::npos);

  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, text);
  GSG_EXPECT(restored.world().player_country() == "ccc");
  GSG_EXPECT(restored.world().sanctioning("ccc", "aaa"));
  GSG_EXPECT(restored.world().at_war("ccc", "bbb"));

  // New game can set player country; default remains none.
  if (const char* env = std::getenv("GSG_DATA_ROOT")) {
    const fs::path root = fs::path(env) / "world" / "example";
    const auto result = gsg::data::load_world((root / "countries.gsd").string(),
                                              (root / "regions.gsd").string());
    GSG_EXPECT(result.ok());
    gsg::Simulation sim{};
    sim.load_world_data(*result.world);
    GSG_EXPECT(sim.world().player_country().empty());
    GSG_EXPECT(sim.world().set_player_country(result.world->countries.front().id));
    GSG_EXPECT(!sim.world().player_country().empty());
  }
}

GSG_TEST(player_domestic_budget_sets_existing_levers) {
  auto world = make_three_country_world();
  GSG_EXPECT(world.set_player_country("aaa"));

  gsg::WorldState::PlayerDomesticBudget budget;
  budget.agriculture = 0.4;
  budget.energy = 0.5;
  budget.materials = 0.6;
  budget.research = 0.7;
  budget.military = 0.8;
  GSG_EXPECT(world.apply_player_domestic_budget(budget));

  const auto* player = world.find_country("aaa");
  GSG_EXPECT(player != nullptr);
  GSG_EXPECT(nearly_equal(player->agriculture_spending, 0.4));
  GSG_EXPECT(nearly_equal(player->energy_spending, 0.5));
  GSG_EXPECT(nearly_equal(player->materials_spending, 0.6));
  GSG_EXPECT(nearly_equal(player->research_spending, 0.7));
  GSG_EXPECT(nearly_equal(player->military_spending, 0.8));

  // Other countries unchanged.
  const auto* other = world.find_country("bbb");
  GSG_EXPECT(nearly_equal(other->agriculture_spending,
                          gsg::EconomyParams::k_default_agriculture_spending));
  GSG_EXPECT(nearly_equal(other->military_spending,
                          gsg::EconomyParams::k_default_military_spending));

  // Matches setting the same levers directly, then advancing economy.
  auto via_budget = make_three_country_world();
  auto via_setters = make_three_country_world();
  via_budget.set_player_country("aaa");
  via_setters.set_player_country("aaa");
  GSG_EXPECT(via_budget.apply_player_domestic_budget(budget));
  GSG_EXPECT(via_setters.set_agriculture_spending("aaa", 0.4));
  GSG_EXPECT(via_setters.set_energy_spending("aaa", 0.5));
  GSG_EXPECT(via_setters.set_materials_spending("aaa", 0.6));
  GSG_EXPECT(via_setters.set_research_spending("aaa", 0.7));
  GSG_EXPECT(via_setters.set_military_spending("aaa", 0.8));
  via_budget.apply_economy_day();
  via_setters.apply_economy_day();
  GSG_EXPECT(nearly_equal(via_budget.find_country("aaa")->treasury,
                          via_setters.find_country("aaa")->treasury));
  GSG_EXPECT(nearly_equal(via_budget.find_country("aaa")->army_strength,
                          via_setters.find_country("aaa")->army_strength));
  GSG_EXPECT(nearly_equal(via_budget.find_country("aaa")->research_level,
                          via_setters.find_country("aaa")->research_level));
  GSG_EXPECT(nearly_equal(via_budget.regions()[0].food, via_setters.regions()[0].food));
  GSG_EXPECT(nearly_equal(via_budget.regions()[0].energy, via_setters.regions()[0].energy));
  GSG_EXPECT(
      nearly_equal(via_budget.regions()[0].materials, via_setters.regions()[0].materials));
}

GSG_TEST(player_domestic_budget_rejects_no_player_and_invalid) {
  auto world = make_three_country_world();
  gsg::WorldState::PlayerDomesticBudget budget;
  budget.agriculture = 0.2;
  budget.energy = 0.2;
  budget.materials = 0.2;
  budget.research = 0.2;
  budget.military = 0.2;

  GSG_EXPECT(!world.apply_player_domestic_budget(budget));
  GSG_EXPECT(nearly_equal(world.find_country("aaa")->agriculture_spending,
                          gsg::EconomyParams::k_default_agriculture_spending));

  GSG_EXPECT(world.set_player_country("aaa"));
  const double prior_agri = world.find_country("aaa")->agriculture_spending;
  const double prior_mil = world.find_country("aaa")->military_spending;

  budget.agriculture = 1.5; // invalid — must not partially apply
  GSG_EXPECT(!world.apply_player_domestic_budget(budget));
  GSG_EXPECT(nearly_equal(world.find_country("aaa")->agriculture_spending, prior_agri));
  GSG_EXPECT(nearly_equal(world.find_country("aaa")->military_spending, prior_mil));

  budget.agriculture = 0.2;
  budget.military = -0.1;
  GSG_EXPECT(!world.apply_player_domestic_budget(budget));
  GSG_EXPECT(nearly_equal(world.find_country("aaa")->military_spending, prior_mil));

  budget.military = 0.2;
  budget.research = 0.0;
  GSG_EXPECT(world.apply_player_domestic_budget(budget));
  GSG_EXPECT(nearly_equal(world.find_country("aaa")->research_spending, 0.0));
}

GSG_TEST(player_domestic_budget_save_load_no_version_bump) {
  auto world = make_three_country_world();
  GSG_EXPECT(world.set_player_country("bbb"));
  gsg::WorldState::PlayerDomesticBudget budget;
  budget.agriculture = 0.3;
  budget.energy = 0.4;
  budget.materials = 0.5;
  budget.research = 0.6;
  budget.military = 0.75;
  GSG_EXPECT(world.apply_player_domestic_budget(budget));

  gsg::Simulation original{};
  {
    gsg::GameClock clock{gsg::CalendarDate{2026, 1, 1}};
    gsg::DeterministicRng rng{0x42554447ULL};
    original.replace_state(std::move(clock), std::move(rng), std::move(world));
  }
  const auto text = gsg::serialize_simulation(original);
  GSG_EXPECT(text.find("version=40") != std::string::npos);
  GSG_EXPECT(text.find("version=41") == std::string::npos);

  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, text);
  GSG_EXPECT(restored.world().player_country() == "bbb");
  const auto* c = restored.world().find_country("bbb");
  GSG_EXPECT(c != nullptr);
  GSG_EXPECT(nearly_equal(c->agriculture_spending, 0.3));
  GSG_EXPECT(nearly_equal(c->energy_spending, 0.4));
  GSG_EXPECT(nearly_equal(c->materials_spending, 0.5));
  GSG_EXPECT(nearly_equal(c->research_spending, 0.6));
  GSG_EXPECT(nearly_equal(c->military_spending, 0.75));
}
