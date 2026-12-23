// Shortages and surpluses of food, energy and materials (goods.hpp, D-059).
#include "gsg/data/loader.hpp"
#include "gsg/data/statistics.hpp"
#include "gsg/sim/diplomacy.hpp"
#include "gsg/sim/forces.hpp"
#include "gsg/sim/goods.hpp"
#include "gsg/sim/save.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/sim/supply.hpp"
#include "horizon_bounds.hpp"
#include "test_harness.hpp"

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;
using gsg::GoodsParams;

[[nodiscard]] bool near(double a, double b, double eps = 1e-6) { return std::fabs(a - b) < eps; }

// Oilland: all its oil in one region. Farmland: all the farmland, no oil.
// Bare: nothing at all.
constexpr const char* k_map =
    "region_id,lat,lon,area_km2,terrain,neighbors,oil,gas,minerals,farmland,timber\n"
    "oil_field,0,0,50000,desert,oil_city,0.4,0.2,0,0,0\n"
    "oil_city,0,1,50000,plains,oil_field,0,0,0,0,0\n"
    "farm_cap,0,5,100000,plains,,0,0,0.3,0.8,0\n"
    "bare_cap,0,9,10000,plains,,0,0,0,0,0\n";

[[nodiscard]] gsg::RegionState region(const char* id, const char* owner) {
  gsg::RegionState r;
  r.id = id;
  r.country = owner;
  r.name = id;
  r.population = 10'000'000.0;
  r.production = gsg::EconomyParams::k_placeholder_region_production;
  r.food = r.energy = r.materials =
      gsg::EconomyParams::starting_resource_stock(r.population);
  return r;
}

[[nodiscard]] gsg::CountryState country(const char* id, const char* capital) {
  gsg::CountryState c;
  c.id = id;
  c.name = id;
  c.capital_region = capital;
  c.treasury = 100000.0;
  c.army_strength = 0.0;
  return c;
}

[[nodiscard]] gsg::WorldState small_world() {
  gsg::WorldState w;
  w.set_countries({country("oil", "oil_city"), country("farm", "farm_cap"),
                   country("bare", "bare_cap")});
  w.set_regions({region("oil_field", "oil"), region("oil_city", "oil"),
                 region("farm_cap", "farm"), region("bare_cap", "bare")});
  const auto map = gsg::parse_region_map(k_map);
  GSG_EXPECT(w.seed_goods_output(*map) == 4);
  return w;
}

void run(gsg::WorldState& w, int days) {
  for (int d = 0; d < days; ++d) w.apply_resources_day();
}

constexpr std::size_t k_food = 0;
constexpr std::size_t k_energy = 1;
constexpr std::size_t k_materials = 2;

} // namespace

GSG_TEST(goods_output_follows_land_and_deposits) {
  const auto w = small_world();
  // Oilland's deposit averages 0.3 over its area.
  GSG_EXPECT(near(gsg::goods_position(w, "oil", k_energy).self_sufficiency(),
                  GoodsParams::k_energy_base +
                      GoodsParams::k_energy_gain * std::pow(0.3, GoodsParams::k_energy_power)));
  GSG_EXPECT(near(gsg::goods_position(w, "oil", k_food).self_sufficiency(),
                  GoodsParams::k_food_base));
  GSG_EXPECT(gsg::goods_position(w, "farm", k_food).self_sufficiency() > 1.0);
  GSG_EXPECT(near(gsg::goods_position(w, "farm", k_energy).self_sufficiency(),
                  GoodsParams::k_energy_base));
  GSG_EXPECT(near(gsg::goods_position(w, "bare", k_materials).self_sufficiency(),
                  GoodsParams::k_materials_base));
}

GSG_TEST(goods_output_is_capped_and_programs_and_sites_raise_it) {
  auto w = small_world();
  const double before = gsg::goods_position(w, "oil", k_energy).output;
  GSG_EXPECT(gsg::goods_position(w, "farm", k_food).self_sufficiency() <=
             GoodsParams::k_max_output + 1e-9);
  w.countries()[0].energy_spending = 1.0;
  const double funded = gsg::goods_position(w, "oil", k_energy).output;
  GSG_EXPECT(near(funded / before, 1.0 + GoodsParams::k_program_output));
  w.forces().sites()["oil_field"][static_cast<std::size_t>(gsg::ResourceKind::Oil)] = 2;
  GSG_EXPECT(gsg::goods_position(w, "oil", k_energy).output > funded);
}

GSG_TEST(goods_captured_oil_region_brings_its_energy) {
  auto w = small_world();
  const double before = gsg::goods_position(w, "farm", k_energy).self_sufficiency();
  w.regions()[0].country = "farm";
  GSG_EXPECT(gsg::goods_position(w, "farm", k_energy).self_sufficiency() > 1.0);
  GSG_EXPECT(before < 1.0);
  GSG_EXPECT(near(gsg::goods_position(w, "oil", k_energy).self_sufficiency(),
                  GoodsParams::k_energy_base));
}

GSG_TEST(goods_regions_share_one_national_store_that_fills_up) {
  auto w = small_world();
  run(w, 400);
  const double field = w.regions()[0].energy;
  GSG_EXPECT(near(field, w.regions()[1].energy, 1e-3 * field));
  GSG_EXPECT(gsg::goods_position(w, "oil", k_energy).days() <=
             GoodsParams::k_storage_days + 1e-6);
}

GSG_TEST(goods_importer_lives_just_under_the_line_and_a_deal_lifts_it) {
  auto w = small_world();
  run(w, 400);
  const auto short_of = gsg::goods_position(w, "bare", k_energy);
  GSG_EXPECT(near(short_of.days(), GoodsParams::k_private_cover_days, 1e-3));
  GSG_EXPECT(w.countries()[2].domestic_energy_price > 1.0);
  GSG_EXPECT(w.countries()[2].last_energy_imported > 0.0);
  // The exporter still has plenty for a government deal, a year in.
  const auto deal = gsg::plan_resource_deal(w, "oil", "bare", gsg::DealGood::Energy);
  GSG_EXPECT(deal.quantity >= short_of.use * 29.0);
}

GSG_TEST(goods_private_trade_moves_stock_without_making_any) {
  auto w = small_world();
  for (auto& r : w.regions()) {
    if (r.country == "bare") r.food = 0.0;
  }
  const auto total = [&] {
    double sum = 0.0;
    for (const auto& r : w.regions()) sum += r.food;
    return sum;
  };
  const double before = total();
  w.apply_international_trade_day();
  GSG_EXPECT(near(total(), before, 1e-6 * before));
  // Both sellers hold 90 days: each serves the buyer by what it has spare.
  GSG_EXPECT(near(w.countries()[0].last_food_exported,
                  2.0 * w.countries()[1].last_food_exported, 1e-6));
}

GSG_TEST(goods_scarce_supply_is_split_between_buyers) {
  auto w = small_world();
  // Only Farmland can sell, and less than the two buyers need.
  for (auto& r : w.regions()) {
    const double use = r.population * gsg::EconomyParams::k_food_consumption_per_population;
    r.food = r.country == "farm" ? use * (GoodsParams::k_export_keep_days + 0.6) : 0.0;
  }
  w.apply_international_trade_day();
  const double oil = gsg::goods_position(w, "oil", k_food).days();
  const double bare = gsg::goods_position(w, "bare", k_food).days();
  GSG_EXPECT(oil > 0.0);
  GSG_EXPECT(near(oil, bare, 1e-6));
  GSG_EXPECT(near(gsg::goods_position(w, "farm", k_food).days(),
                  GoodsParams::k_export_keep_days, 1e-6));
}

GSG_TEST(goods_blockade_empties_the_stores) {
  auto w = small_world();
  GSG_EXPECT(w.set_sanction("oil", "bare", true));
  GSG_EXPECT(w.set_sanction("farm", "bare", true));
  run(w, 400);
  GSG_EXPECT(w.regions()[3].energy == 0.0);
  GSG_EXPECT(w.countries()[2].last_energy_imported == 0.0);
}

GSG_TEST(goods_armies_of_small_importers_are_fed_until_the_food_stops) {
  auto w = small_world();
  // Small enough that a day of food is far under the old flat 100 a region.
  w.regions()[3].population = 20'000.0;
  w.regions()[3].food = 0.0;
  run(w, 5);
  GSG_EXPECT(near(gsg::army_goods_cover(w, "bare", &gsg::RegionState::food), 1.0));
  GSG_EXPECT(w.set_sanction("oil", "bare", true));
  GSG_EXPECT(w.set_sanction("farm", "bare", true));
  run(w, 5);
  GSG_EXPECT(gsg::army_goods_cover(w, "bare", &gsg::RegionState::food) < 0.01);
}

GSG_TEST(goods_unseeded_world_keeps_even_output) {
  gsg::WorldState w;
  w.set_countries({country("aaa", "a")});
  w.set_regions({region("a", "aaa")});
  const double before = w.regions()[0].food;
  run(w, 10);
  GSG_EXPECT(near(w.regions()[0].food, before, 1e-6 * before));
}

GSG_TEST(goods_new_game_saves_and_continues_the_same) {
  const char* env = std::getenv("GSG_DATA_ROOT");
  if (env == nullptr) return;
  const fs::path root = fs::path(env) / "world" / "roster";
  const auto loaded = gsg::data::load_world((root / "countries.gsd").string(),
                                            (root / "regions.gsd").string());
  GSG_EXPECT(loaded.ok());
  std::string error;
  const auto rows = gsg::data::load_statistics_file(
      (root.parent_path() / "statistics" / "indicators.csv").string(), error);
  gsg::Simulation sim{};
  sim.load_world_data(*loaded.world);
  (void)gsg::test::horizon::seed_new_game(
      sim.world(), rows, *gsg::load_region_map((root / "region_geo.csv").string()));

  // Real countries come out on the side of the ledger they are on.
  const auto makes = [&](const char* id, std::size_t good) {
    return gsg::goods_position(sim.world(), id, good).self_sufficiency();
  };
  GSG_EXPECT(makes("SAU", k_energy) > 1.5 && makes("RUS", k_energy) > 1.5);
  GSG_EXPECT(makes("JPN", k_energy) < 0.8 && makes("FRA", k_energy) < 0.8);
  GSG_EXPECT(makes("UKR", k_food) > 1.5 && makes("CAN", k_food) > 1.5);
  GSG_EXPECT(makes("EGY", k_food) < 0.9 && makes("SGP", k_food) < 0.5);
  GSG_EXPECT(makes("AUS", k_materials) > 1.3 && makes("KOR", k_materials) < 0.9);

  // Long enough that Japan has run down its first stock of energy.
  for (int d = 0; d < 230; ++d) sim.tick_one_day();
  GSG_EXPECT(gsg::goods_position(sim.world(), "JPN", k_energy).days() < 1.0);
  const auto text = gsg::serialize_simulation(sim);
  gsg::Simulation again{};
  gsg::deserialize_simulation(again, text);
  GSG_EXPECT(again.world() == sim.world());
  for (int d = 0; d < 3; ++d) {
    sim.tick_one_day();
    again.tick_one_day();
  }
  GSG_EXPECT(gsg::serialize_simulation(again) == gsg::serialize_simulation(sim));
}
