// Fix log item 19: a scaling test for very large armies. The real roster
// with thousands of companies, two of the biggest armies at war and
// marching on each other, must keep a day of simulation fast and every
// number sane.
#include "gsg/data/loader.hpp"
#include "gsg/data/statistics.hpp"
#include "gsg/sim/forces.hpp"
#include "gsg/sim/simulation.hpp"
#include "test_harness.hpp"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <unordered_set>
#include <vector>

namespace fs = std::filesystem;

namespace {

void load_roster(gsg::Simulation& sim) {
  fs::path root = fs::path("data") / "world" / "roster";
  if (const char* env = std::getenv("GSG_DATA_ROOT")) {
    root = fs::path(env) / "world" / "roster";
  }
  const auto loaded = gsg::data::load_world((root / "countries.gsd").string(),
                                            (root / "regions.gsd").string());
  GSG_EXPECT(loaded.ok());
  sim.load_world_data(*loaded.world);
  std::string error;
  const auto rows = gsg::data::load_statistics_file(
      (root.parent_path() / "statistics" / "indicators.csv").string(), error);
  GSG_EXPECT(error.empty());
  sim.world().seed_external_sector(rows);
  sim.world().seed_starting_programs(rows);
  sim.world().forces().set_map(gsg::load_region_map((root / "region_geo.csv").string()));
  (void)sim.world().seed_goods_output(*sim.world().forces().map());
  gsg::seed_starting_forces(sim.world());
}

gsg::UnitCounts full_company(int i) {
  gsg::UnitCounts u{};
  u[static_cast<std::size_t>(gsg::UnitKind::Rifle)] = 4;
  u[static_cast<std::size_t>(i % 2 == 0 ? gsg::UnitKind::Mechanized : gsg::UnitKind::Tank)] = 4;
  return u;
}

// Buys `count` full companies for `country`, spread round-robin over its
// healthy regions. Returns the new company ids.
std::vector<std::uint32_t> raise_army(gsg::WorldState& w, const char* country, int count) {
  std::vector<std::string> regions;
  for (const auto& r : w.regions()) {
    if (r.country == country) regions.push_back(r.id);
  }
  std::vector<std::uint32_t> ids;
  if (regions.empty()) return ids;
  for (auto& c : w.countries()) {
    if (c.id == country) c.treasury = 1.0e12;  // money is not what this tests
  }
  for (int i = 0; i < count; ++i) {
    const auto res = gsg::purchase_company(w, country, regions[static_cast<std::size_t>(i) % regions.size()],
                                           full_company(i));
    if (res.error == gsg::ForcesError::None) ids.push_back(res.company);
  }
  return ids;
}

std::string capital(const gsg::WorldState& w, const char* country) {
  for (const auto& c : w.countries()) {
    if (c.id == country) return c.capital_region;
  }
  return {};
}

} // namespace

GSG_TEST(very_large_armies_stay_fast_and_sane) {
  gsg::Simulation sim{};
  load_roster(sim);
  auto& w = sim.world();
  GSG_EXPECT(w.set_player_country("MLI"));  // the player sits this war out

  // Two big armies at war and three more standing at home.
  constexpr int k_per_side = 1500;
  constexpr int k_per_bystander = 500;
  const auto rus = raise_army(w, "RUS", k_per_side);
  const auto ukr = raise_army(w, "UKR", k_per_side);
  GSG_EXPECT(static_cast<int>(rus.size()) == k_per_side);
  GSG_EXPECT(static_cast<int>(ukr.size()) == k_per_side);
  for (const char* id : {"USA", "CHN", "IND"}) {
    GSG_EXPECT(static_cast<int>(raise_army(w, id, k_per_bystander).size()) == k_per_bystander);
  }
  GSG_EXPECT(gsg::declare_war(w, "RUS", "UKR"));
  GSG_EXPECT(w.at_war("RUS", "UKR"));
  for (auto& c : w.forces().companies()) c.training_days = 0;

  // Both sides march on the other's capital.
  const std::string kyiv = capital(w, "UKR");
  const std::string moscow = capital(w, "RUS");
  int marching = 0;
  for (const auto id : rus) marching += gsg::order_move(w, id, kyiv) == gsg::ForcesError::None ? 1 : 0;
  for (const auto id : ukr) marching += gsg::order_move(w, id, moscow) == gsg::ForcesError::None ? 1 : 0;
  GSG_EXPECT(marching > k_per_side);  // most found a route

  const std::size_t start_companies = w.forces().companies().size();
  GSG_EXPECT(start_companies >= static_cast<std::size_t>(2 * k_per_side + 3 * k_per_bystander));

  constexpr int k_days = 30;
  double worst_ms = 0.0;
  double total_ms = 0.0;
  std::size_t peak_engagements = 0;
  std::unordered_set<std::uint32_t> war_fights;  // RUS-UKR engagements resolved
  for (int d = 0; d < k_days; ++d) {
    const auto t0 = std::chrono::steady_clock::now();
    sim.tick_one_day();
    const double ms =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    worst_ms = std::max(worst_ms, ms);
    total_ms += ms;
    peak_engagements = std::max(peak_engagements, w.forces().engagements().size());
    for (const auto& r : w.forces().recent_reports()) {
      const bool ru = r.attacker_country == "RUS" || r.defender_country == "RUS";
      const bool ua = r.attacker_country == "UKR" || r.defender_country == "UKR";
      if (ru && ua) war_fights.insert(r.id);
    }
  }
  std::printf("  scale: %zu companies, %d days, %.1f ms/day average, %.1f ms worst, "
              "%zu peak engagements open, %zu fought, %zu companies left\n",
              start_companies, k_days, total_ms / k_days, worst_ms, peak_engagements,
              war_fights.size(), w.forces().companies().size());

  // Fast enough to play. Locally about 0.4 s a day on average and 1.4 s at
  // worst; the bounds leave room for CI runners, which vary 2-3x.
  GSG_EXPECT(total_ms / k_days < 2500.0);
  GSG_EXPECT(worst_ms < 8000.0);

  // The armies met and fought, and it cost them companies.
  GSG_EXPECT(!war_fights.empty());
  GSG_EXPECT(w.forces().companies().size() < start_companies);

  // Every number sane.
  std::unordered_set<std::uint32_t> engagement_ids;
  for (const auto& e : w.forces().engagements()) engagement_ids.insert(e.id);
  std::unordered_set<std::uint32_t> company_ids;
  for (const auto& c : w.forces().companies()) {
    GSG_EXPECT(company_ids.insert(c.id).second);  // ids unique
    GSG_EXPECT(c.troops >= 0 && c.vehicles >= 0 && c.wounded >= 0);
    GSG_EXPECT(std::isfinite(c.morale) && c.morale >= 0.0 && c.morale <= 1.0);
    GSG_EXPECT(std::isfinite(c.experience) && c.experience >= 0.0 && c.experience <= 1.0);
    GSG_EXPECT(std::isfinite(c.progress_km) && c.progress_km >= 0.0);
    GSG_EXPECT(c.engagement == 0 || engagement_ids.count(c.engagement) == 1);
  }
  for (const auto& c : w.countries()) {
    GSG_EXPECT(std::isfinite(c.treasury));
    GSG_EXPECT(std::isfinite(c.army_strength) && c.army_strength >= 0.0);
  }
  for (const auto& r : w.regions()) {
    GSG_EXPECT(std::isfinite(r.unrest) && r.unrest >= 0.0 && r.unrest <= 1.0);
  }
  // Nobody vanished from the map.
  GSG_EXPECT(w.countries().size() >= 195);
}
