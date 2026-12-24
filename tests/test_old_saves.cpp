// Saves from earlier builds load fully and play on. The files in
// tests/saves were written by the builds of their dates, from three countries
// of the roster (tests/saves/world). Never regenerate them: they stand for
// the saves players have.
#include "gsg/data/loader.hpp"
#include "gsg/data/statistics.hpp"
#include "gsg/sim/equipment.hpp"
#include "gsg/sim/forces.hpp"
#include "gsg/sim/goods.hpp"
#include "gsg/sim/save.hpp"
#include "gsg/sim/simulation.hpp"
#include "test_harness.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>

namespace {

const std::string k_dir = GSG_OLD_SAVES_DIR;

struct Loaded {
  gsg::Simulation sim;
  gsg::OldSaveFill filled;
};

[[nodiscard]] gsg::OldSaveFill fill(gsg::Simulation& sim) {
  const auto roster =
      gsg::data::load_world(k_dir + "/world/countries.gsd", k_dir + "/world/regions.gsd");
  GSG_EXPECT(roster.ok());
  std::string error;
  const auto rows = gsg::data::load_statistics_file(k_dir + "/world/indicators.csv", error);
  GSG_EXPECT(error.empty() && !rows.empty());
  return sim.world().fill_in_older_save(*roster.world, rows, sim.world().forces().map().get());
}

[[nodiscard]] std::string read_file(const std::string& name) {
  std::ifstream in(k_dir + "/" + name, std::ios::binary);
  std::ostringstream text;
  text << in.rdbuf();
  return text.str();
}

/// Loads the way the game does: with the region map set, then filled in.
[[nodiscard]] Loaded load_text(const std::string& text) {
  Loaded out;
  out.sim.world().forces().set_map(gsg::load_region_map(k_dir + "/world/region_geo.csv"));
  gsg::deserialize_simulation(out.sim, text);
  out.filled = fill(out.sim);
  return out;
}

void play(gsg::Simulation& sim, int days) {
  sim.clock().set_speed(1);
  sim.clock().resume();
  for (int i = 0; i < days; ++i) (void)sim.advance_step();
  for (const auto& r : sim.world().regions()) {
    GSG_EXPECT(std::isfinite(r.gdp) && std::isfinite(r.food) && std::isfinite(r.energy));
  }
}

/// What every save must have once loaded, whatever its age.
void expect_complete(const gsg::WorldState& w) {
  for (const auto& c : w.countries()) {
    GSG_EXPECT(c.inertia.seeded);
    GSG_EXPECT(c.inertia.industrial_depth > 0.0 && c.inertia.institutional_trust > 0.0 &&
               c.inertia.doctrine > 0.0);
    GSG_EXPECT(c.politics.seeded);
    GSG_EXPECT(c.external.world_weight > 0.0);
    GSG_EXPECT(c.government.political_capital > 0.0);
  }
  GSG_EXPECT(!w.forces().companies().empty());
}

/// `text` with the first line that starts with `key` changed by `edit`.
template <class Edit>
[[nodiscard]] std::string edited(const std::string& text, std::string_view key, Edit edit) {
  std::istringstream in(text);
  std::string out;
  bool done = false;
  for (std::string line; std::getline(in, line);) {
    if (!done && line.rfind(key, 0) == 0) {
      line = edit(line);
      done = true;
    }
    out += line + '\n';
  }
  GSG_EXPECT(done);
  return out;
}

} // namespace

GSG_TEST(old_saves_december_18_gets_laws_ratings_and_real_shortages) {
  const std::string text = read_file("v48-2026-12-18.txt");
  gsg::Simulation as_saved{};
  gsg::deserialize_simulation(as_saved, text);
  auto [sim, filled] = load_text(text);
  GSG_EXPECT(filled.ratings && filled.politics && filled.goods);
  GSG_EXPECT(!filled.trade && !filled.companies);
  auto& w = sim.world();
  expect_complete(w);
  GSG_EXPECT(w.regions()[0].goods_yield_set);
  // What the player had is still there.
  const auto* before = as_saved.world().find_country("NLD");
  const auto* after = w.find_country("NLD");
  GSG_EXPECT(w.player_country() == "NLD");
  GSG_EXPECT(after->treasury == before->treasury && after->tax_rate == before->tax_rate);
  GSG_EXPECT(after->army_strength == before->army_strength);
  GSG_EXPECT(w.forces() == as_saved.world().forces());
  // The sliders as they stand are the starting point: no jump in output.
  GSG_EXPECT(after->inertia.effort == after->inertia.input_start);
  // Oil decides who makes energy, and old stores do not hide a shortage.
  const auto oil = gsg::goods_position(w, "SAU", 1);
  const auto none = gsg::goods_position(w, "EST", 1);
  GSG_EXPECT(oil.output / oil.use > 2.0 * none.output / none.use);
  GSG_EXPECT(none.stock <= none.use * gsg::EconomyParams::k_starting_resource_days * 1.0001);
  // The player can pass a law at once.
  GSG_EXPECT(w.enact_law("NLD", "fiscal_rule") == gsg::LawError::None);
  play(sim, 90);
}

GSG_TEST(old_saves_every_age_loads_fully_and_plays_on) {
  for (const char* name : {"v44-2026-12-17.txt", "v48-2026-12-18.txt", "v52-2026-12-20.txt",
                           "v54-2026-12-21.txt", "v54-2026-12-23.txt"}) {
    auto [sim, filled] = load_text(read_file(name));
    expect_complete(sim.world());
    // Once is enough: the next save holds it all.
    auto again = load_text(gsg::serialize_simulation(sim));
    GSG_EXPECT(!again.filled.any());
    GSG_EXPECT(again.sim.world() == sim.world());
    play(sim, 60);
  }
}

GSG_TEST(old_saves_worlds_with_fewer_regions_keep_even_output) {
  auto [sim, filled] = load_text(read_file("v44-2026-12-17.txt"));
  GSG_EXPECT(filled.trade && filled.companies && filled.ratings);
  GSG_EXPECT(!filled.goods && !sim.world().regions()[0].goods_yield_set);
}

GSG_TEST(old_saves_a_current_save_is_left_alone) {
  const std::string text = read_file("v54-2026-12-23.txt");
  gsg::Simulation plain{};
  gsg::deserialize_simulation(plain, text);
  auto [sim, filled] = load_text(text);
  GSG_EXPECT(!filled.any());
  GSG_EXPECT(sim.world() == plain.world());
  // Everything a player of this build can have, by name and not by place in
  // a list, so a kind added in the middle of an enum shows up here.
  const auto& w = sim.world();
  const auto& f = w.forces();
  GSG_EXPECT(gsg::is_adopted(w.find_country("NLD")->government, "fiscal_rule"));
  GSG_EXPECT(w.at_war("SAU", "EST") && w.allied("NLD", "EST") && w.sanctioning("NLD", "SAU"));
  const auto c = std::find_if(f.companies().begin(), f.companies().end(),
                              [](const gsg::Company& x) { return x.wins == 2; });
  GSG_EXPECT(c != f.companies().end());
  GSG_EXPECT(c->units[static_cast<std::size_t>(gsg::UnitKind::Tank)] == 2);
  GSG_EXPECT(c->units[static_cast<std::size_t>(gsg::UnitKind::Rifle)] == 1);
  GSG_EXPECT(gsg::company_equipment(*c, gsg::UnitKind::Tank).id == "modern_tanks");
  GSG_EXPECT(c->favored && c->honours.size() == 1);
  GSG_EXPECT(f.arsenals().at("NLD").at("drone_scouts").sets == 5);
  GSG_EXPECT(f.licences().at("NLD").contains("modern_ifv"));
  GSG_EXPECT(f.fallen().size() == 1 && f.depots().size() == 1);
  GSG_EXPECT(f.grievances().size() == 1 && f.war_goals().size() == 1);
}

GSG_TEST(old_saves_from_before_a_kind_was_added_still_load) {
  // As if today's last unit, resource, ratchet and faction were new.
  const auto drop_last = [](char sep) {
    return [sep](const std::string& line) { return line.substr(0, line.rfind(sep)); };
  };
  std::string text = read_file("v54-2026-12-23.txt");
  text = edited(text, "company0_units=", drop_last(','));
  text = edited(text, "company0_gear=", drop_last(';'));
  text = edited(text, "site0_levels=", drop_last(','));
  text = edited(text, "inertia0_ratchet_tier=", drop_last(','));
  text = edited(text, "inertia0_ratchet_day=", drop_last(','));
  text = edited(text, "politics0_support=", drop_last(','));
  auto [sim, filled] = load_text(text);
  GSG_EXPECT(sim.world().forces().companies()[0].units.back() == 0);
  play(sim, 30);
  // More kinds than the game knows means a damaged save or a newer build.
  bool refused = false;
  try {
    (void)load_text(edited(text, "company0_units=",
                           [](const std::string& line) { return line + ",0,0,0"; }));
  } catch (const gsg::SaveError&) {
    refused = true;
  }
  GSG_EXPECT(refused);
}
