// Fix log item 28: unit specs, laws and resource sites read from
// data/world/rules/*.csv, with the compiled tables as defaults.
#include "gsg/sim/forces.hpp"
#include "gsg/sim/laws.hpp"
#include "gsg/sim/naval.hpp"
#include "gsg/sim/rules.hpp"
#include "test_harness.hpp"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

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

bool same_equipment(const std::vector<gsg::EquipmentSpec>& before) {
  const auto now = gsg::equipment_catalogue();
  return std::equal(now.begin(), now.end(), before.begin(), before.end());
}

std::vector<gsg::EquipmentSpec> equipment_now() {
  const auto now = gsg::equipment_catalogue();
  return {now.begin(), now.end()};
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

bool same_council() {
  const auto now = gsg::un_members();
  const auto was = gsg::default_un_members();
  return std::equal(now.begin(), now.end(), was.begin(), was.end());
}

bool same_ships() {
  const auto now = gsg::ship_specs();
  const auto was = gsg::default_ship_specs();
  return std::equal(now.begin(), now.end(), was.begin(), was.end(), [](const auto& a, const auto& b) {
    return a.name == b.name && a.plural == b.plural && a.tier == b.tier && a.room == b.room &&
           a.cost_musd == b.cost_musd && a.upkeep_musd_year == b.upkeep_musd_year && a.power == b.power &&
           a.hull == b.hull && a.speed_km_day == b.speed_km_day && a.build_days == b.build_days &&
           a.modern == b.modern;
  });
}

bool same_arsenals() {
  const auto now = gsg::starting_arsenals();
  const auto was = gsg::default_starting_arsenals();
  return std::equal(now.begin(), now.end(), was.begin(), was.end(), [](const auto& a, const auto& b) {
    return a.country == b.country && a.warheads == b.warheads;
  });
}

} // namespace

GSG_TEST(rules_shipped_files_hold_the_compiled_values) {
  RulesReset reset;
  const auto equipment = equipment_now();
  if (const char* env = std::getenv("GSG_DATA_ROOT")) {
    const auto dir = (std::filesystem::path(env) / "world" / "rules").string();
    const auto r = gsg::load_rules(dir);
    GSG_EXPECT(r.ok);
    GSG_EXPECT(std::filesystem::exists(dir + "/equipment.csv"));
    GSG_EXPECT(same_equipment(equipment));
    // The files really were read: they would have failed on a bad path only
    // silently, so check one exists.
    GSG_EXPECT(std::filesystem::exists(dir + "/units.csv"));
    GSG_EXPECT(same_units());
    GSG_EXPECT(same_laws());
    GSG_EXPECT(same_sites());
    GSG_EXPECT(std::filesystem::exists(dir + "/ships.csv"));
    GSG_EXPECT(same_ships());
    GSG_EXPECT(same_arsenals());
    GSG_EXPECT(same_council());
  }
}

GSG_TEST(rules_csv_round_trips) {
  RulesReset reset;
  GSG_EXPECT(gsg::load_unit_specs_csv(gsg::unit_specs_csv()).ok);
  GSG_EXPECT(gsg::load_laws_csv(gsg::laws_csv()).ok);
  GSG_EXPECT(gsg::load_sites_csv(gsg::sites_csv()).ok);
  GSG_EXPECT(gsg::load_ships_csv(gsg::ships_csv()).ok);
  GSG_EXPECT(same_ships());
  GSG_EXPECT(gsg::load_arsenals_csv(gsg::arsenals_csv()).ok);
  GSG_EXPECT(gsg::load_council_csv(gsg::council_csv()).ok);
  GSG_EXPECT(same_council());
  GSG_EXPECT(same_arsenals());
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
  GSG_EXPECT(!gsg::load_arsenals_csv("country,warheads\nUSA,-3\n").ok);
  GSG_EXPECT(!gsg::load_arsenals_csv("country,warheads\nUSA,3\nUSA,4\n").ok);
  GSG_EXPECT(same_arsenals());
  GSG_EXPECT(!gsg::load_council_csv("country,group,seat\nUSA,atlantis,\n").ok);
  GSG_EXPECT(!gsg::load_council_csv("country,group,seat\nUSA,western,1999\n").ok);
  GSG_EXPECT(same_council());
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

GSG_TEST(rules_equipment_loads_and_bad_rows_are_refused) {
  RulesReset reset;
  const auto before = equipment_now();
  GSG_EXPECT(gsg::load_equipment_csv(gsg::equipment_csv()).ok);
  GSG_EXPECT(same_equipment(before));
  const std::string head =
      "id,unit,name,generation,cost_musd,upkeep_musd_year,attack,defense,speed_km_day,build_days\n";
  // Each unit type keeps its standard set even when the file lists nothing for it.
  GSG_EXPECT(gsg::load_equipment_csv(head + "hovertank,tank,Hover tanks,3,200,20,6,4,120,90\n").ok);
  GSG_EXPECT(gsg::equipment_catalogue().size() == gsg::k_unit_kind_count + 1);
  GSG_EXPECT(gsg::equipment_of(gsg::UnitKind::Tank, 3).id == "hovertank");
  GSG_EXPECT(gsg::equipment_of(gsg::UnitKind::Rifle, 3).id == "rifle");
  gsg::reset_rules();
  for (const char* bad : {"x,submarine,X,3,1,1,1,1,1,1\n", "tank,tank,X,3,1,1,1,1,1,1\n",
                          "x,tank,X,3,0,1,1,1,1,1\n", "x,tank,A name far too long,3,1,1,1,1,1,1\n",
                          "a;b,tank,X,3,1,1,1,1,1,1\n", "x,tank,X,3,1,1,1,1,1\n",
                          "x,tank,X,3,1,1,1,1,1,1\nx,tank,Y,3,1,1,1,1,1,1\n"}) {
    GSG_EXPECT(!gsg::load_equipment_csv(head + bad).ok);
  }
  GSG_EXPECT(same_equipment(before));
  // The standard sets follow the unit specs.
  auto units = gsg::unit_specs_csv();
  units.replace(units.find("Rifle,30,0,6,"), 13, "Rifle,30,0,9,");
  GSG_EXPECT(gsg::load_unit_specs_csv(units).ok);
  GSG_EXPECT(gsg::standard_equipment(gsg::UnitKind::Rifle).cost_musd == 9.0);
}

// ---------------------------------------------------------------- tuning

#include "gsg/sim/tuning.hpp"
#include "gsg/sim/world_state.hpp"

#include <cstdio>
#include <fstream>
#include <regex>
#include <set>
#include <sstream>

GSG_TEST(tuning_registry_lists_every_runtime_constant) {
  if (const char* env = std::getenv("GSG_DATA_ROOT")) {
    std::set<std::string> registered;
    for (const auto& e : gsg::tuning_entries()) registered.insert(std::string(e.name));
    const auto dir = std::filesystem::path(env).parent_path() / "src" / "sim" / "include" / "gsg" / "sim";
    std::size_t found = 0;
    for (const auto& file : std::filesystem::directory_iterator(dir)) {
      std::ifstream in(file.path());
      std::stringstream ss;
      ss << in.rdbuf();
      const std::string text = ss.str();
      // Each `struct XParams {` up to the next `};` at line start.
      const std::regex params(R"(struct (\w+Params) \{([\s\S]*?)\n\};)");
      for (auto it = std::sregex_iterator(text.begin(), text.end(), params); it != std::sregex_iterator(); ++it) {
        const std::string body = (*it)[2];
        const std::regex inl(R"(static inline double (k_\w+))");
        for (auto m = std::sregex_iterator(body.begin(), body.end(), inl); m != std::sregex_iterator(); ++m) {
          const std::string name = (*it)[1].str() + "." + (*m)[1].str();
          ++found;
          if (!registered.count(name)) {
            std::fprintf(stderr, "  not in src/sim/src/tuning_registry.cpp: %s\n", name.c_str());
            GSG_EXPECT(false);
          }
        }
      }
    }
    GSG_EXPECT(found == registered.size());
    GSG_EXPECT(found > 400);
  }
}

GSG_TEST(tuning_shipped_file_holds_the_compiled_values) {
  RulesReset reset;
  if (const char* env = std::getenv("GSG_DATA_ROOT")) {
    const auto dir = (std::filesystem::path(env) / "world" / "rules").string();
    GSG_EXPECT(std::filesystem::exists(dir + "/tuning.csv"));
    GSG_EXPECT(gsg::load_rules(dir).ok);
    for (const auto& e : gsg::tuning_entries()) {
      if (*e.value != e.default_value) {
        std::fprintf(stderr, "  %s differs from the compiled value\n", std::string(e.name).c_str());
        GSG_EXPECT(false);
      }
    }
  }
}

GSG_TEST(tuning_file_sets_constants_and_reset_restores) {
  RulesReset reset;
  const double before = gsg::ForcesParams::k_depot_cost_musd;
  GSG_EXPECT(gsg::load_tuning_csv("# a comment\nname,value\nForcesParams.k_depot_cost_musd,99.5\n").ok);
  GSG_EXPECT(gsg::ForcesParams::k_depot_cost_musd == 99.5);
  // Unknown names and bad values refuse the whole file.
  GSG_EXPECT(!gsg::load_tuning_csv("name,value\nForcesParams.k_depot_cost_musd,1\nNope.k_x,2\n").ok);
  GSG_EXPECT(gsg::ForcesParams::k_depot_cost_musd == 99.5);
  GSG_EXPECT(!gsg::load_tuning_csv("name,value\nForcesParams.k_depot_cost_musd,cheap\n").ok);
  GSG_EXPECT(!gsg::load_tuning_csv("constant,value\n").ok);
  gsg::reset_rules();
  GSG_EXPECT(gsg::ForcesParams::k_depot_cost_musd == before);
  // The written file reads back to the same values.
  GSG_EXPECT(gsg::load_tuning_csv(gsg::tuning_csv()).ok);
  for (const auto& e : gsg::tuning_entries()) GSG_EXPECT(*e.value == e.default_value);
}
