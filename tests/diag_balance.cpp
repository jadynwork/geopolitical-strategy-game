// Balance diagnostic for the real roster: runs the default-slider world and
// reports, per year, how many starting countries break each bound of
// default_sliders_five_year_economy_stays_in_bounds, plus the worst cases and
// their yearly cash-flow components. Measurement only. It starts the game and
// judges the bounds exactly as the test does (horizon_bounds.hpp), so a clean
// run here means the test passes.
//
// Usage: gsg_diag_balance [--years N] [--show K] [--country ISO]

#include "gsg/data/loader.hpp"
#include "gsg/data/statistics.hpp"
#include "horizon_bounds.hpp"
#include "gsg/sim/diplomacy.hpp"
#include "gsg/sim/goods.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/sim/world_state.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#ifndef GSG_BENCH_WORLD_DIR
#define GSG_BENCH_WORLD_DIR "data/world/roster"
#endif

namespace fs = std::filesystem;

namespace {

struct Flow {
  double tax = 0, upkeep = 0, army = 0, interest = 0, trade = 0, net_exports = 0,
         public_spending = 0, borrowing = 0, repayment = 0;
  double g[21] = {};
};
const char* k_gdp_names[] = {"infrastructure","education","unemployment","unrest","inflation","corruption","healthcare","crime","tax","public_spending","debt","programs","sectors","trend","net_exports","energy","materials","food_price","energy_price","materials_price","floor"};

double owned_gdp(const gsg::WorldState& w, const std::string& id) {
  double g = 0;
  for (const auto& r : w.regions()) {
    if (r.country == id && !r.rebelling) g += r.gdp;
  }
  return g;
}

double mean_unemp(const gsg::WorldState& w, const std::string& id) {
  double s = 0;
  int n = 0;
  for (const auto& r : w.regions()) {
    if (r.country == id) { s += r.unemployment; ++n; }
  }
  return n ? s / n : 0;
}

/// Who is short and who can sell (goods.hpp, D-059), for each good: countries
/// under a day of stock, with room for a government purchase, and with stock
/// a government may sell; then the makers and what the world makes and uses.
void print_goods(const gsg::WorldState& w, std::size_t n0) {
  const char* names[] = {"food", "energy", "materials"};
  for (std::size_t g = 0; g < gsg::k_goods_count; ++g) {
    int empty = 0, under = 0, room = 0, sellers = 0, full = 0, dependent = 0;
    double use = 0, output = 0;
    for (std::size_t i = 0; i < n0; ++i) {
      const auto p = gsg::goods_position(w, w.countries()[i].id, g);
      use += p.use;
      output += p.output;
      empty += p.days() < 0.1;
      under += p.days() < 1.0;
      room += p.days() < gsg::DiplomacyParams::k_deal_buyer_target_days - 1.0;
      sellers += p.days() > gsg::DiplomacyParams::k_deal_seller_keep_days + 1.0;
      full += p.days() > gsg::GoodsParams::k_storage_days - 1.0;
      dependent += p.self_sufficiency() < 0.95;
    }
    std::printf("  %-9s make/use=%.2f short=%d (empty %d) can_buy=%d can_sell=%d full=%d "
                "make_under_95%%=%d\n",
                names[g], use > 0 ? output / use : 0.0, under, empty, room, sellers, full,
                dependent);
  }
}

}  // namespace

int main(int argc, char** argv) {
  int years = 1;
  int show = 8;
  std::string focus;
  for (int i = 1; i + 1 < argc; ++i) {
    if (!std::strcmp(argv[i], "--years")) years = std::atoi(argv[++i]);
    else if (!std::strcmp(argv[i], "--show")) show = std::atoi(argv[++i]);
    else if (!std::strcmp(argv[i], "--country")) focus = argv[++i];
  }
  const fs::path root = GSG_BENCH_WORLD_DIR;
  const auto loaded = gsg::data::load_world((root / "countries.gsd").string(),
                                            (root / "regions.gsd").string());
  if (!loaded.ok()) { std::fprintf(stderr, "load failed\n"); return 2; }
  gsg::Simulation sim{};
  sim.load_world_data(*loaded.world);
  {
    std::string error;
    const auto rows = gsg::data::load_statistics_file(
        (root.parent_path() / "statistics" / "indicators.csv").string(), error);
    if (!error.empty()) { std::fprintf(stderr, "statistics: %s\n", error.c_str()); return 2; }
    (void)gsg::test::horizon::seed_new_game(
        sim.world(), rows, *gsg::load_region_map((root / "region_geo.csv").string()));
  }
  const auto& w = sim.world();
  const std::size_t n0 = w.countries().size();
  std::vector<double> prev(n0);
  std::vector<gsg::test::horizon::Start> start(n0);
  for (std::size_t i = 0; i < n0; ++i) {
    const auto& c = w.countries()[i];
    prev[i] = owned_gdp(w, c.id);
    start[i] = {mean_unemp(w, c.id), c.inflation, prev[i] > 0 ? c.debt / prev[i] : 0.0};
  }

  std::printf("start: countries=%zu regions=%zu\n", n0, w.regions().size());
  print_goods(w, n0);
  if (!focus.empty()) {
    for (std::size_t i = 0; i < n0; ++i) {
      const auto& c = w.countries()[i];
      if (c.id != focus) continue;
      std::printf("%s start gdp=%.3f treasury=%.3f debt=%.3f approval=%.3f infl=%.4f army=%.3f\n",
                  focus.c_str(), prev[i], c.treasury, c.debt, c.approval, c.inflation,
                  c.army_strength);
    }
  }
  int failures_total = 0;
  for (int y = 1; y <= years; ++y) {
    std::vector<Flow> flow(n0);
    std::vector<int> first_rebel_day;
    for (int d = 0; d < 365; ++d) {
      sim.tick_one_day();
      for (std::size_t i = 0; i < n0; ++i) {
        const auto& p = w.countries()[i].period;
        auto& f = flow[i];
        f.tax += p.tax_income; f.upkeep += p.upkeep; f.army += p.army_upkeep;
        f.interest += p.interest_paid + p.interest_unpaid; f.trade += p.trade;
        f.net_exports += p.net_exports; f.public_spending += p.public_spending;
        f.borrowing += p.borrowing; f.repayment += p.debt_repayment;
        const double gs[] = {p.gdp_infrastructure, p.gdp_education, p.gdp_unemployment, p.gdp_unrest, p.gdp_inflation, p.gdp_corruption, p.gdp_healthcare, p.gdp_crime, p.gdp_tax, p.gdp_public_spending, p.gdp_debt, p.gdp_programs, p.gdp_sectors, p.gdp_trend, p.gdp_net_exports, p.gdp_energy, p.gdp_materials, p.gdp_food_price, p.gdp_energy_price, p.gdp_materials_price, p.gdp_floor};
        for (std::size_t k = 0; k < std::size(gs); ++k) f.g[k] += gs[k];
      }
      if (!focus.empty() && (d % 30 == 29)) {
        for (std::size_t i = 0; i < n0; ++i) {
          const auto& c = w.countries()[i];
          if (c.id != focus) continue;
          double unrest = 0; int nr = 0, reb = 0;
          for (const auto& r : w.regions()) if (r.country == c.id) { unrest += r.unrest; ++nr; reb += r.rebelling; }
          {
            using P = gsg::EconomyParams;
            double un_ex = 0, wg = 0, wp = 0; int own = 0;
            for (const auto& r : w.regions()) {
              if (r.country != c.id) continue;
              ++own; const double a = r.unemployment - P::k_default_unemployment; if (a > 0) un_ex += a;
              if (!r.rebelling) { wg += r.gdp * r.population; wp += r.population; }
            }
            un_ex = own ? un_ex / own : 0;
            double living = wp > 0 ? P::k_approval_living_weight * ((wg / wp) / P::k_default_region_gdp - 1) : 0;
            living = std::clamp(living, -P::k_approval_living_cap, P::k_approval_living_cap);
            double unrest = 0; for (const auto& r : w.regions()) if (r.country == c.id) unrest += r.unrest;
            unrest = own ? unrest / own : 0;
            std::printf("    target parts: unrest=-%.3f spend=%+.3f unemp=-%.3f infl=-%.3f living=%+.3f tre0=%d spend_level=%.3f tax=%.3f\n",
                        P::k_approval_unrest_weight * unrest,
                        P::k_approval_spend_weight * (c.spending_level - P::k_default_spending_level),
                        std::min(P::k_approval_unemployment_cap, P::k_approval_unemployment_weight * un_ex),
                        std::min(P::k_approval_inflation_cap, std::max(0.0, P::k_approval_inflation_weight * (c.inflation - P::k_default_inflation))),
                        living, c.treasury == 0.0, c.spending_level, c.tax_rate);
          }
          {
            double ed = 0, he = 0, cr = 0, un = 0, bu = 0, ch = 0; int k = 0;
            for (const auto& r : w.regions()) {
              if (r.country != c.id) continue;
              ed += r.education; he += r.healthcare; cr += r.crime; un += r.unemployment;
              bu += r.baseline_unrest; ch += r.chronic_unrest; ++k;
            }
            if (k) std::printf("    regions mean: edu=%.3f health=%.3f crime=%.3f unemp=%.3f base_unrest=%.3f chronic=%.5f corruption=%.3f spend=%.2f tax=%.2f mil=%.2f\n",
                               ed / k, he / k, cr / k, un / k, bu / k, ch / k, c.corruption, c.spending_level, c.tax_rate, c.military_spending);
          }
          std::printf("  y%d d%3d gdp=%9.3f tre=%10.3f debt=%9.3f appr=%.3f infl=%.4f "
                      "unrest=%.3f regions=%d rebel=%d army=%.3f\n",
                      y, d + 1, owned_gdp(w, c.id), c.treasury, c.debt, c.approval,
                      c.inflation, nr ? unrest / nr : 0, nr, reb, c.army_strength);
        }
      }
    }
    std::map<std::string, int> fails;
    struct Row { double score; std::string text; };
    std::vector<Row> rows;
    int any = 0;
    std::vector<std::pair<double, std::string>> growths;
    for (std::size_t i = 0; i < n0; ++i) {
      const auto& c = w.countries()[i];
      const double gdp = owned_gdp(w, c.id);
      const double growth = prev[i] > 0 ? gdp / prev[i] - 1 : -1;
      const double un = mean_unemp(w, c.id);
      growths.emplace_back(growth, c.id);
      std::vector<std::string> why;
      if (!gsg::test::horizon::is_crisis_exempt(c.id)) {
        why = gsg::test::horizon::broken_bounds(growth, un, c.inflation, c.debt, c.treasury,
                                                gdp, c.approval, start[i]);
      }
      for (auto& k : why) ++fails[k];
      if (!why.empty()) {
        ++any;
        std::string reasons;
        for (auto& k : why) reasons += k + " ";
        const auto& f = flow[i];
        char buf[512];
        std::snprintf(buf, sizeof buf,
                      "%-4s gdp %8.2f->%8.2f tre=%9.2f debt=%8.2f appr=%.2f infl=%.3f un=%.3f | "
                      "tax=%8.2f upkeep=%8.2f army=%7.2f int=%7.2f trade=%9.2f nx=%8.2f pub=%7.2f | %s",
                      c.id.c_str(), prev[i], gdp, c.treasury, c.debt, c.approval, c.inflation, un,
                      f.tax, f.upkeep, f.army, f.interest, f.trade, f.net_exports,
                      f.public_spending, reasons.c_str());
        std::string text = buf;
        std::vector<std::pair<double, int>> gk;
        for (int k = 0; k < static_cast<int>(std::size(f.g)); ++k) gk.push_back({f.g[k], k});
        std::sort(gk.begin(), gk.end());
        text += "\n      gdp drags:";
        for (int k = 0; k < 4; ++k) { char b2[64]; std::snprintf(b2, sizeof b2, " %s=%.1f", k_gdp_names[gk[k].second], gk[k].first); text += b2; }
        text += " | lifts:";
        for (int k = 0; k < 3; ++k) { const auto& e = gk[gk.size() - 1 - k]; char b2[64]; std::snprintf(b2, sizeof b2, " %s=%+.1f", k_gdp_names[e.second], e.first); text += b2; }
        rows.push_back({std::abs(c.treasury / std::max(gdp, 1e-9)), text});
      }
      prev[i] = gdp;
    }
    int rebelling = 0, seceded = 0;
    for (const auto& r : w.regions()) rebelling += r.rebelling;
    for (std::size_t i = n0; i < w.countries().size(); ++i) ++seceded;
    int empty = 0;
    for (std::size_t i = 0; i < n0; ++i) {
      bool has = false;
      for (const auto& r : w.regions()) if (r.country == w.countries()[i].id) { has = true; break; }
      empty += !has;
    }
    std::printf("year %d: failing %d/%zu | ", y, any, n0);
    for (auto& [k, v] : fails) std::printf("%s=%d ", k.c_str(), v);
    std::printf("| countries=%zu new=%d emptied=%d rebelling_regions=%d\n",
                w.countries().size(), seceded, empty, rebelling);
    {
      std::map<std::string, int> by_origin;
      for (std::size_t i = n0; i < w.countries().size(); ++i) {
        std::string root = w.countries()[i].seceded_from;
        // Follow chains of breakaways back to a starting country.
        for (int hop = 0; hop < 50; ++hop) {
          const auto* parent = w.find_country(root);
          if (parent == nullptr || parent->seceded_from.empty()) break;
          root = parent->seceded_from;
        }
        ++by_origin[root];
      }
      std::vector<std::pair<int, std::string>> top;
      for (auto& [k, v] : by_origin) top.push_back({v, k});
      std::sort(top.rbegin(), top.rend());
      std::printf("  breakaways by origin:");
      for (std::size_t k = 0; k < top.size() && k < 15; ++k)
        std::printf(" %s=%d", top[k].second.c_str(), top[k].first);
      std::printf("\n");
    }
    std::sort(growths.begin(), growths.end());
    std::printf("  growth: median=%+.2f%% lowest:", 100.0 * growths[growths.size() / 2].first);
    for (std::size_t k = 0; k < 6 && k < growths.size(); ++k)
      std::printf(" %s=%+.2f%%", growths[k].second.c_str(), 100.0 * growths[k].first);
    std::printf("\n");
    print_goods(w, n0);
    std::sort(rows.begin(), rows.end(), [](auto& a, auto& b) { return a.score > b.score; });
    for (int k = 0; k < show && k < static_cast<int>(rows.size()); ++k)
      std::printf("  %s\n", rows[k].text.c_str());
    failures_total += any;
  }
  return failures_total == 0 ? 0 : 1;
}
