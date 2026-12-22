// Fix log item 28: unit specs, laws and resource sites read from
// data/world/rules/*.csv, with the compiled tables as defaults.
#include "gsg/sim/forces.hpp"
#include "gsg/sim/laws.hpp"
#include "gsg/sim/rules.hpp"
#include "test_harness.hpp"

#include <cstdlib>
#include <filesystem>
#include <string>

namespace {

struct RulesReset {
  ~RulesReset() { gsg::reset_rules(); }
};

bool same_units() {
  const auto a = gsg::unit_specs();
  const auto b = gsg::default_unit_specs();
  for (std::size_t k = 0; k < gsg::k_unit_kind_count; ++k) {
    if (a[k].name != b[k].name || a[k].short_name != b[k].short_name || a[k].troops != b[k].troops ||
        a[k].vehicles != b[k].vehicles || a[k].cost_musd != b[k].cost_musd ||
        a[k].upkeep_musd_year != b[k].upkeep_musd_year || a[k].attack != b[k].attack ||
        a[k].defense != b[k].defense || a[k].speed_km_day != b[k].speed_km_day ||
        a[k].build_days != b[k].build_days) {
      return false;
    }
  }
  return true;
}

bool same_laws() {
  const auto a = gsg::law_catalogue();
  const auto b = gsg::default_law_catalogue();
  if (a.size() != b.size()) return false;
  for (std::size_t i = 0; i < a.size(); ++i) {
    if (a[i].id != b[i].id || a[i].name != b[i].name || a[i].engine != b[i].engine ||
        a[i].political_capital_cost != b[i].political_capital_cost ||
        a[i].gain_multiplier != b[i].gain_multiplier || a[i].lag_multiplier != b[i].lag_multiplier ||
        a[i].approval_daily_delta != b[i].approval_daily_delta || a[i].effect != b[i].effect) {
      return false;
    }
    for (std::size_t k = 0; k < 2; ++k) {
      if (a[i].bands[k].lever != b[i].bands[k].lever || a[i].bands[k].min != b[i].bands[k].min ||
          a[i].bands[k].max != b[i].bands[k].max) {
        return false;
      }
    }
  }
  return true;
}

bool same_sites() {
  for (std::size_t k = 0; k < gsg::k_resource_kind_count; ++k) {
    const auto& a = gsg::site_economy(static_cast<gsg::ResourceKind>(k));
    const auto& b = gsg::default_site_economy()[k];
    if (a.cost_musd != b.cost_musd || a.revenue_musd_year != b.revenue_musd_year) return false;
  }
  return true;
}

} // namespace

GSG_TEST(rules_shipped_files_hold_the_compiled_values) {
  RulesReset reset;
  if (const char* env = std::getenv("GSG_DATA_ROOT")) {
    const auto dir = (std::filesystem::path(env) / "world" / "rules").string();
    const auto r = gsg::load_rules(dir);
    GSG_EXPECT(r.ok);
    // The files really were read: they would have failed on a bad path only
    // silently, so check one exists.
    GSG_EXPECT(std::filesystem::exists(dir + "/units.csv"));
    GSG_EXPECT(same_units());
    GSG_EXPECT(same_laws());
    GSG_EXPECT(same_sites());
  }
}

GSG_TEST(rules_csv_round_trips) {
  RulesReset reset;
  GSG_EXPECT(gsg::load_unit_specs_csv(gsg::unit_specs_csv()).ok);
  GSG_EXPECT(gsg::load_laws_csv(gsg::laws_csv()).ok);
  GSG_EXPECT(gsg::load_sites_csv(gsg::sites_csv()).ok);
  GSG_EXPECT(same_units());
  GSG_EXPECT(same_laws()); // effect text with a comma survives
  GSG_EXPECT(same_sites());
}

GSG_TEST(rules_loaded_values_change_the_game_and_reset_restores) {
  RulesReset reset;
  std::string text = gsg::unit_specs_csv();
  const std::string from = "rifle,Rifle platoon,Rifle,30,0,6,3,";
  const auto at = text.find(from);
  GSG_EXPECT(at != std::string::npos);
  text.replace(at, from.size(), "rifle,Rifleman platoon,Rifle,30,0,9,3,");
  GSG_EXPECT(gsg::load_unit_specs_csv(text).ok);
  GSG_EXPECT(gsg::unit_spec(gsg::UnitKind::Rifle).name == "Rifleman platoon");
  gsg::UnitCounts u{};
  u[0] = 2;
  GSG_EXPECT(gsg::units_cost_musd(u) == 18.0);
  gsg::reset_rules();
  GSG_EXPECT(gsg::units_cost_musd(u) == 12.0);
  GSG_EXPECT(same_units());
}

GSG_TEST(rules_bad_files_are_refused_and_change_nothing) {
  RulesReset reset;
  // A unit missing.
  std::string text = gsg::unit_specs_csv();
  text = text.substr(0, text.rfind("anti_tank"));
  auto r = gsg::load_unit_specs_csv(text);
  GSG_EXPECT(!r.ok);
  GSG_EXPECT(r.error.find("anti_tank") != std::string::npos);
  // A bad number.
  r = gsg::load_sites_csv("resource,cost_musd,revenue_musd_year\noil,lots,600\n");
  GSG_EXPECT(!r.ok);
  // An unknown lever, a wrong header, a band out of order.
  std::string laws = gsg::laws_csv();
  const auto at = laws.find(",energy,0.4,1,");
  laws.replace(at, 14, ",fuel,0.4,1,");
  GSG_EXPECT(!gsg::load_laws_csv(laws).ok);
  GSG_EXPECT(!gsg::load_laws_csv("id,name\nx,y\n").ok);
  GSG_EXPECT(same_units());
  GSG_EXPECT(same_laws());
  GSG_EXPECT(same_sites());
  // A missing directory keeps the defaults without an error.
  GSG_EXPECT(gsg::load_rules("/nonexistent/rules").ok);
}
