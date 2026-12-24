// The player's budget has a memory (gsg/sim/fiscal.hpp, D-073): squeezing the
// country to clear the debt and then living off high taxes is no free win.
#include "gsg/data/loader.hpp"
#include "gsg/sim/fiscal.hpp"
#include "gsg/sim/save.hpp"
#include "gsg/sim/simulation.hpp"
#include "test_harness.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>

namespace fs = std::filesystem;

namespace {

using gsg::FiscalParams;
using gsg::Service;

std::unique_ptr<gsg::Simulation> small_world(bool with_player = true) {
  fs::path root = fs::path("data") / "world" / "example";
  if (const char* env = std::getenv("GSG_DATA_ROOT")) {
    root = fs::path(env) / "world" / "example";
  }
  const auto loaded = gsg::data::load_world((root / "countries.gsd").string(),
                                            (root / "regions.gsd").string());
  GSG_EXPECT(loaded.ok());
  auto sim = std::make_unique<gsg::Simulation>();
  sim->load_world_data(*loaded.world);
  (void)sim->world().seed_starting_programs({});
  if (with_player) {
    GSG_EXPECT(sim->world().set_player_country(sim->world().countries().front().id));
  }
  return sim;
}

gsg::CountryState& player(gsg::Simulation& sim) {
  auto& all = sim.world().countries();
  const auto it = std::find_if(all.begin(), all.end(), [&](const auto& c) {
    return c.id == sim.world().player_country();
  });
  GSG_EXPECT(it != all.end());
  return *it;
}

void run(gsg::Simulation& sim, int days) {
  for (int i = 0; i < days; ++i) sim.tick_one_day();
}

double gdp_of(const gsg::WorldState& w, const std::string& id) {
  double g = 0.0;
  for (const auto& r : w.regions()) {
    if (r.country == id) g += r.gdp;
  }
  return g;
}

bool near(double a, double b, double tolerance = 1e-9) { return std::abs(a - b) <= tolerance; }

} // namespace

GSG_TEST(fiscal_memory_is_the_players_alone) {
  auto sim = small_world();
  run(*sim, 3);
  for (const auto& c : sim->world().countries()) {
    GSG_EXPECT(c.fiscal.active == (c.id == sim->world().player_country()));
  }
  // Taking over another country moves the memory there.
  const std::string first = sim->world().player_country();
  const std::string second = sim->world().countries()[1].id;
  GSG_EXPECT(sim->world().set_player_country(second));
  run(*sim, 1);
  GSG_EXPECT(!sim->world().find_country(first)->fiscal.active);
  GSG_EXPECT(sim->world().find_country(second)->fiscal.active);
}

GSG_TEST(fiscal_sliders_moved_before_the_first_day_do_not_rescale_the_budget) {
  auto plain = small_world();
  auto moved = small_world();
  const std::string id = moved->world().player_country();
  run(*plain, 1);
  GSG_EXPECT(moved->world().set_tax_rate(id, 0.8));
  GSG_EXPECT(moved->world().set_spending_level(id, 0.2));
  run(*moved, 1);
  // A day of getting used to the new sliders has passed, so not to the last bit.
  const auto same = [](double a, double b) { return a > 0.0 && std::abs(a / b - 1.0) < 1e-3; };
  GSG_EXPECT(same(player(*plain).macro.revenue_scale, player(*moved).macro.revenue_scale));
  GSG_EXPECT(same(player(*plain).macro.cost_scale, player(*moved).macro.cost_scale));
  // What people are used to is the budget they had, not the player's first plan.
  GSG_EXPECT(gsg::tax_shock(player(*moved)) > 0.25);
  GSG_EXPECT(gsg::service_cut(player(*moved)) > 0.15);
}

GSG_TEST(fiscal_a_tax_rise_is_collected_over_time_and_slowly_accepted) {
  auto sim = small_world();
  run(*sim, 1);
  const std::string id = sim->world().player_country();
  const double before = player(*sim).tax_rate;
  GSG_EXPECT(sim->world().set_tax_rate(id, before + 0.2));
  run(*sim, 1);
  auto c = player(*sim);
  GSG_EXPECT(near(c.fiscal.collected, before + FiscalParams::k_collect_per_year / 365.0, 1e-6));
  GSG_EXPECT(near(gsg::tax_shock(c), 0.2, 1e-3));
  // Avoidance keeps some of the higher rate for good.
  c.fiscal.collected = c.tax_rate;
  GSG_EXPECT(gsg::effective_tax_rate(c) < c.tax_rate);
  run(*sim, 365);
  GSG_EXPECT(near(player(*sim).fiscal.collected, before + 0.2, 1e-6));
  const double left = gsg::tax_shock(player(*sim));
  GSG_EXPECT(left > 0.10 && left < 0.18);
}

GSG_TEST(fiscal_cuts_bite_at_once_and_programs_take_time_to_build) {
  auto sim = small_world();
  run(*sim, 1);
  const std::string id = sim->world().player_country();
  const double before = player(*sim).education_investment;
  GSG_EXPECT(sim->world().set_education_investment(id, 0.0));
  GSG_EXPECT(near(gsg::service_running(player(*sim), Service::Education), 0.0));
  GSG_EXPECT(before <= 0.0 || gsg::service_cut(player(*sim)) > 0.0);
  run(*sim, 30);
  GSG_EXPECT(sim->world().set_education_investment(id, 0.8));
  run(*sim, 73);  // a fifth of a year
  const double built = gsg::service_running(player(*sim), Service::Education);
  GSG_EXPECT(near(built, 0.2 * FiscalParams::k_build_per_year, 0.01));
  GSG_EXPECT(gsg::spending_rush(player(*sim)) > 0.0);
}

GSG_TEST(fiscal_lenders_force_real_cuts_and_give_them_back) {
  auto sim = small_world();
  run(*sim, 35);
  const std::string id = sim->world().player_country();
  GSG_EXPECT(near(gsg::lender_share(player(*sim)), 1.0));
  const double full = gsg::service_running(player(*sim), Service::PublicSpending);
  const double limit = gsg::lender_limit(player(*sim));
  player(*sim).debt = 2.0 * limit * gdp_of(sim->world(), id);
  run(*sim, 60);
  const double held = gsg::lender_share(player(*sim));
  GSG_EXPECT(held < 0.96 && held >= FiscalParams::k_lender_floor);
  GSG_EXPECT(gsg::service_running(player(*sim), Service::PublicSpending) < full);
  GSG_EXPECT(gsg::service_cut(player(*sim)) > 0.0);
  // They never go under the floor, and the money comes back with the trust.
  for (int month = 0; month < 14; ++month) {
    player(*sim).debt = 2.0 * limit * gdp_of(sim->world(), id);
    run(*sim, 30);
  }
  GSG_EXPECT(near(gsg::lender_share(player(*sim)), FiscalParams::k_lender_floor, 1e-6));
  for (int month = 0; month < 14; ++month) {
    player(*sim).debt = 0.0;
    run(*sim, 30);
  }
  GSG_EXPECT(near(gsg::lender_share(player(*sim)), 1.0, 1e-6));
}

GSG_TEST(fiscal_a_lost_vote_undoes_taxes_and_cuts) {
  auto sim = small_world();
  run(*sim, 1);
  auto& c = player(*sim);
  GSG_EXPECT(!gsg::undo_unpopular_budget(c));
  const double tax = c.fiscal.tax;
  const double spending = c.fiscal.used_to[static_cast<std::size_t>(Service::PublicSpending)];
  c.tax_rate = tax + 0.2;
  c.spending_level = spending - 0.2;
  GSG_EXPECT(gsg::undo_unpopular_budget(c));
  GSG_EXPECT(near(c.tax_rate, tax) && near(c.spending_level, spending));
  // Lower taxes and better services stay.
  c.tax_rate = tax - 0.1;
  c.spending_level = spending + 0.1;
  GSG_EXPECT(!gsg::undo_unpopular_budget(c));

  c.tax_rate = tax + 0.2;
  c.approval = 0.05;
  c.politics.regime = gsg::Regime::Democracy;
  c.politics.support = {0.1, 0.1, 0.1, 0.1};
  c.politics.next_election_day = sim->world().forces().day() + 1;
  run(*sim, 2);
  const auto& events = sim->world().politics_events();
  GSG_EXPECT(std::any_of(events.begin(), events.end(), [&](const auto& e) {
    return e.kind == gsg::PoliticsEventKind::ElectionLost && e.budget_undone;
  }));
  GSG_EXPECT(player(*sim).tax_rate < tax + 0.01);
}

GSG_TEST(fiscal_memory_survives_a_save_and_old_saves_start_one) {
  auto sim = small_world();
  run(*sim, 1);
  const std::string id = sim->world().player_country();
  GSG_EXPECT(sim->world().set_tax_rate(id, 0.7));
  GSG_EXPECT(sim->world().set_infrastructure_investment(id, 0.6));
  run(*sim, 40);
  const std::string text = gsg::serialize_simulation(*sim);
  auto loaded = small_world(false);
  gsg::deserialize_simulation(*loaded, text);
  GSG_EXPECT(player(*loaded).fiscal == player(*sim).fiscal);
  run(*sim, 40);
  run(*loaded, 40);
  GSG_EXPECT(gsg::serialize_simulation(*sim) == gsg::serialize_simulation(*loaded));

  // A save from before this feature has no such line: people start from the
  // sliders as they stand.
  std::string old;
  std::size_t at = 0;
  while (at < text.size()) {
    const std::size_t end = std::min(text.find('\n', at), text.size() - 1) + 1;
    const std::string line = text.substr(at, end - at);
    if (line.find("fiscal_memory") == std::string::npos) old += line;
    at = end;
  }
  GSG_EXPECT(old.size() < text.size());
  auto from_old = small_world(false);
  gsg::deserialize_simulation(*from_old, old);
  run(*from_old, 1);
  GSG_EXPECT(player(*from_old).fiscal.active);
  GSG_EXPECT(near(gsg::tax_shock(player(*from_old)), 0.0, 1e-3));
}

// The report that started this: pay the debt off in a few lean years, then
// raise taxes and spending and live off the surplus.
GSG_TEST(fiscal_squeezing_the_country_and_cashing_in_is_no_free_win) {
  const auto play = [](bool exploit) {
    auto sim = small_world();
    const std::string id = sim->world().player_country();
    auto& w = sim->world();
    const auto programs = [&](double level) {
      GSG_EXPECT(w.set_education_investment(id, level));
      GSG_EXPECT(w.set_healthcare_investment(id, level));
      GSG_EXPECT(w.set_infrastructure_investment(id, level));
    };
    double worst = 1.0;
    for (int day = 0; day < 6 * 365; ++day) {
      if (exploit && day == 0) {
        GSG_EXPECT(w.set_debt_repayment(id, 1.0));
        GSG_EXPECT(w.set_spending_level(id, 0.3));
        programs(0.0);
      }
      if (exploit && day == 3 * 365) {
        GSG_EXPECT(w.set_debt_repayment(id, 0.0));
        GSG_EXPECT(w.set_tax_rate(id, 0.7));
        GSG_EXPECT(w.set_spending_level(id, 0.7));
        programs(0.6);
      }
      sim->tick_one_day();
      worst = std::min(worst, player(*sim).approval);
    }
    struct Result {
      double worst, balance;
    };
    const auto& c = player(*sim);
    return Result{worst, c.period.budget_balance * 365.0 / gdp_of(w, id)};
  };
  const auto calm = play(false);
  const auto squeeze = play(true);
  GSG_EXPECT(squeeze.worst < calm.worst - 0.08);
  GSG_EXPECT(squeeze.balance < 0.02);
}
