// Fix log item 13: the "why" lists for GDP, inflation, interest rates, trade
// and the exchange rate, next to the treasury and unrest ones.
#include "gsg/data/loader.hpp"
#include "gsg/sim/explain.hpp"
#include "gsg/sim/simulation.hpp"
#include "test_harness.hpp"

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <string>

namespace {

namespace fs = std::filesystem;

double player_gdp(const gsg::WorldState& w) {
  double g = 0.0;
  for (const auto& r : w.regions()) {
    if (r.country == w.player_country()) g += r.gdp;
  }
  return g;
}

double sum(const std::vector<gsg::CauseTerm>& terms) {
  double s = 0.0;
  for (const auto& t : terms) s += t.amount;
  return s;
}

} // namespace

GSG_TEST(explain_without_a_player_has_no_terms) {
  gsg::WorldState w;
  for (std::size_t t = 0; t < gsg::k_cause_topic_count; ++t) {
    const auto r = gsg::cause_report(w, static_cast<gsg::CauseTopic>(t));
    GSG_EXPECT(!r.heading.empty());
    GSG_EXPECT(r.terms.empty());
  }
}

GSG_TEST(explain_gdp_terms_add_up_to_the_days_change) {
  const char* env = std::getenv("GSG_DATA_ROOT");
  if (!env) return;
  const fs::path root = fs::path(env) / "world" / "example";
  const auto loaded = gsg::data::load_world((root / "countries.gsd").string(),
                                            (root / "regions.gsd").string());
  GSG_EXPECT(loaded.ok());
  gsg::Simulation sim{};
  sim.load_world_data(*loaded.world);
  GSG_EXPECT(sim.world().set_player_country(sim.world().countries().front().id));
  for (int i = 0; i < 30; ++i) sim.tick_one_day();
  const double before = player_gdp(sim.world());
  sim.tick_one_day();
  const double after = player_gdp(sim.world());
  GSG_EXPECT(after > 0.0);
  // Each term is a day's change as % of GDP a year; together they are the
  // day's whole change.
  const auto gdp = gsg::cause_report(sim.world(), gsg::CauseTopic::Gdp);
  const double change = (after - before) / after * 100.0 * 365.0;
  GSG_EXPECT(std::abs(sum(gdp.terms) - change) < 1e-6 * (1.0 + std::abs(change)));

  // Inflation and the interest rate name the rate their terms point to.
  const auto infl = gsg::cause_report(sim.world(), gsg::CauseTopic::Inflation);
  GSG_EXPECT(infl.heading.find("heading for") != std::string::npos);
  GSG_EXPECT(!infl.terms.empty());
  const auto rate = gsg::cause_report(sim.world(), gsg::CauseTopic::InterestRate);
  GSG_EXPECT(rate.heading.find("heading for") != std::string::npos);
  GSG_EXPECT(rate.terms.size() == 4);

  // The cash list is the treasury's own flows: income in, costs out.
  const auto cash = gsg::cause_report(sim.world(), gsg::CauseTopic::Treasury);
  bool income = false;
  bool cost = false;
  for (const auto& t : cash.terms) {
    income = income || (t.label == "Income tax" && t.amount > 0.0);
    cost = cost || (t.label == "Upkeep" && t.amount < 0.0);
  }
  GSG_EXPECT(income);
  GSG_EXPECT(cost);
}
