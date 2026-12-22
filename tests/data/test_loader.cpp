#include "gsg/data/loader.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace fs = std::filesystem;
using gsg::data::format_error;
using gsg::data::load_world;

namespace {

int g_failed = 0;

void expect(bool cond, const std::string& label) {
  if (!cond) {
    std::cerr << "FAIL: " << label << '\n';
    ++g_failed;
  } else {
    std::cout << "ok: " << label << '\n';
  }
}

fs::path write_temp(const fs::path& dir, const std::string& name,
                    const std::string& contents) {
  const fs::path path = dir / name;
  std::ofstream out(path);
  out << contents;
  return path;
}

fs::path example_root() {
  // Prefer GSG_DATA_ROOT (set by CMake), else walk up from cwd.
  if (const char* env = std::getenv("GSG_DATA_ROOT")) {
    return fs::path(env) / "world" / "example";
  }
  fs::path here = fs::current_path();
  for (int i = 0; i < 6; ++i) {
    const fs::path candidate = here / "data" / "world" / "example";
    if (fs::exists(candidate / "countries.gsd")) {
      return candidate;
    }
    if (!here.has_parent_path() || here.parent_path() == here) {
      break;
    }
    here = here.parent_path();
  }
  return fs::path("data") / "world" / "example";
}

void test_successful_load() {
  const fs::path root = example_root();
  const auto result =
      load_world((root / "countries.gsd").string(),
                 (root / "regions.gsd").string());
  expect(result.ok(), "example world loads without errors");
  if (!result.world) {
    for (const auto& e : result.errors) {
      std::cerr << "  " << format_error(e) << '\n';
    }
    return;
  }
  expect(result.world->countries.size() == 4, "four placeholder countries");
  expect(result.world->regions.size() == 8, "eight placeholder regions");

  bool found_usa = false;
  for (const auto& c : result.world->countries) {
    if (c.id == "usa") {
      found_usa = true;
      expect(c.iso2 == "US", "usa iso2");
      expect(c.capital_region == "usa_dc", "usa capital_region");
    }
  }
  expect(found_usa, "usa present");

  bool found_unrest = false;
  for (const auto& r : result.world->regions) {
    if (r.id == "usa_west") {
      found_unrest = true;
      expect(r.unrest > 0.21 && r.unrest < 0.23, "usa_west unrest ~0.22");
      expect(r.country == "usa", "usa_west country");
      expect(!r.population.has_value(), "example regions omit optional population");
      expect(!r.infrastructure.has_value(),
             "example regions omit optional infrastructure");
      expect(!r.unemployment.has_value(),
             "example regions omit optional unemployment");
    }
  }
  expect(found_unrest, "usa_west present");
}

fs::path roster_root() {
  if (const char* env = std::getenv("GSG_DATA_ROOT")) {
    return fs::path(env) / "world" / "roster";
  }
  return example_root().parent_path() / "roster";
}

void test_roster_load() {
  const fs::path root = roster_root();
  const auto result =
      load_world((root / "countries.gsd").string(), (root / "regions.gsd").string());
  expect(result.ok(), "roster world loads without errors");
  if (!result.world) {
    for (const auto& e : result.errors) {
      std::cerr << "  " << format_error(e) << '\n';
    }
    return;
  }
  expect(result.world->countries.size() == 195, "roster has 195 countries");
  expect(result.world->regions.size() == 3360, "roster has one region per ADM1 unit (3360)");

  std::unordered_set<std::string> ids;
  std::unordered_set<std::string> iso2s;
  std::unordered_map<std::string, std::string> capital_of;
  for (const auto& c : result.world->countries) {
    expect(c.id.size() == 3, "country id is ISO alpha-3 length");
    expect(ids.insert(c.id).second, "unique country id " + c.id);
    expect(iso2s.insert(c.iso2).second, "unique iso2 " + c.iso2);
    capital_of.emplace(c.id, c.capital_region);
  }
  expect(ids.size() == 195, "195 unique country ids");
  expect(iso2s.size() == 195, "195 unique iso2 codes");
  expect(ids.count("USA") == 1, "USA present");
  expect(ids.count("VAT") == 1, "Holy See VAT present");
  expect(ids.count("PSE") == 1, "Palestine PSE present");

  std::unordered_set<std::string> region_ids;
  std::unordered_map<std::string, int> regions_by_country;
  double people = 0.0;
  double usa_people = 0.0;
  bool vat_has_population = false;
  bool usa_has_population = false;
  for (const auto& r : result.world->regions) {
    expect(region_ids.insert(r.id).second, "unique region id " + r.id);
    expect(ids.count(r.country) == 1, "region country exists " + r.country);
    regions_by_country[r.country] += 1;
    if (r.population.has_value()) {
      people += *r.population;
      if (r.country == "USA") {
        usa_people += *r.population;
        usa_has_population = true;
      }
    }
    if (r.id == "VAT_main") {
      vat_has_population = r.population.has_value();
    }
  }
  for (const auto& [id, capital] : capital_of) {
    expect(region_ids.count(capital) == 1, "capital_region exists for " + id);
  }
  expect(capital_of["USA"] == "USA_district_of_columbia", "USA capital group contains Washington, D.C.");
  expect(capital_of["CHN"] == "CHN_beijing_municipality", "China capital group contains Beijing");
  expect(capital_of["IND"] == "IND_delhi", "India capital group contains Delhi");
  expect(capital_of["ITA"] == "ITA_lazio", "Italy capital region is Lazio");
  expect(capital_of["HUN"] == "HUN_budapest", "Hungary capital region is Budapest");
  expect(capital_of["NER"] == "NER_niamey", "Niger capital region is Niamey");
  expect(capital_of["OMN"] == "OMN_muscat", "Oman capital region is Muscat");
  expect(capital_of["KGZ"] == "KGZ_bishkek", "Kyrgyzstan capital region is Bishkek");
  expect(regions_by_country["USA"] > 1, "USA has more than one region");
  expect(regions_by_country["MLT"] == 68, "Malta has one region per ADM1 unit (68)");
  expect(regions_by_country["NRU"] == 14, "Nauru has one region per ADM1 unit (14)");
  expect(regions_by_country["HUN"] == 43, "Hungary has its 43 Natural Earth ADM1 units");
  expect(regions_by_country["NER"] == 8, "Niger has its 8 Natural Earth ADM1 units");
  expect(regions_by_country["OMN"] == 11, "Oman has its 11 Natural Earth ADM1 units");
  expect(regions_by_country["KGZ"] == 8, "Kyrgyzstan has its 8 Natural Earth ADM1 units");
  expect(usa_has_population, "USA population is sourced");
  expect(usa_people > 300000000.0 && usa_people < 360000000.0, "USA population is a real national total");
  expect(!vat_has_population, "Holy See has no invented population");
  expect(people > 8000000000.0 && people < 8300000000.0, "roster population is a world total");

  for (const auto& c : result.world->countries) {
    expect(c.debt.has_value(), "debt set for " + c.id);
    expect(c.inflation.has_value(), "inflation set for " + c.id);
    expect(c.tax_revenue_share.has_value(), "tax revenue share set for " + c.id);
    expect(c.government.has_value(), "government set for " + c.id);
    expect(c.leader && !c.leader->empty(), "leader set for " + c.id);
    expect(c.active_personnel && *c.active_personnel >= 0.0,
           "active personnel set for " + c.id);
    expect(c.military_gdp_share && *c.military_gdp_share >= 0.0 &&
               *c.military_gdp_share <= 1.0,
           "military GDP share set for " + c.id);
  }

  // Published orders of magnitude for the 2026 start. Tax is central-government
  // tax revenue / GDP (World Bank), which is lower than general-government tax
  // take. Debt ratio is country.debt / sum of regional game GDP.
  struct Known {
    const char* id;
    double pop_lo, pop_hi;
    double gdp_lo, gdp_hi;
    double u_lo, u_hi;
    double inf_lo, inf_hi;
    double debt_lo, debt_hi;
    double tax_lo, tax_hi;
  };
  const Known known[] = {
      {"USA", 3.2e8, 3.6e8, 4000, 9000, 0.03, 0.07, 0.01, 0.06, 1.00, 1.50, 0.08, 0.16},
      {"CHN", 1.35e9, 1.45e9, 500, 2000, 0.03, 0.08, 0.00, 0.04, 0.70, 1.30, 0.04, 0.15},
      {"IND", 1.35e9, 1.55e9, 80, 400, 0.02, 0.08, 0.02, 0.08, 0.60, 1.10, 0.04, 0.15},
      {"DEU", 7.5e7, 9.0e7, 2500, 6000, 0.02, 0.07, 0.01, 0.05, 0.45, 0.90, 0.08, 0.20},
      {"BRA", 1.9e8, 2.3e8, 400, 1500, 0.04, 0.12, 0.02, 0.08, 0.70, 1.20, 0.10, 0.25},
  };
  for (const auto& expect_country : known) {
    const gsg::data::Country* country = nullptr;
    for (const auto& c : result.world->countries) {
      if (c.id == expect_country.id) {
        country = &c;
      }
    }
    expect(country != nullptr, std::string(expect_country.id) + " present for economy check");
    if (country == nullptr) {
      continue;
    }
    double pop = 0.0;
    double gdp_sum = 0.0;
    int n = 0;
    bool gdp_ok = true;
    bool u_ok = true;
    for (const auto& r : result.world->regions) {
      if (r.country != expect_country.id) {
        continue;
      }
      ++n;
      if (r.population) {
        pop += *r.population;
      }
      if (!r.gdp) {
        gdp_ok = false;
      } else {
        gdp_sum += *r.gdp;
      }
      if (!r.unemployment || *r.unemployment < expect_country.u_lo ||
          *r.unemployment > expect_country.u_hi) {
        u_ok = false;
      }
    }
    const std::string id = expect_country.id;
    expect(n > 0, id + " has regions");
    expect(pop > expect_country.pop_lo && pop < expect_country.pop_hi, id + " population range");
    // Economy stage 3.1: a country has one national game GDP, and its regions
    // share it by population. The regional sum is that national value, which
    // must sit in the same range the per-country bounds always set.
    gdp_ok = gdp_ok && gdp_sum >= expect_country.gdp_lo && gdp_sum <= expect_country.gdp_hi;
    expect(gdp_ok, id + " national game GDP range");
    expect(u_ok, id + " unemployment range");
    expect(country->inflation && *country->inflation >= expect_country.inf_lo &&
               *country->inflation <= expect_country.inf_hi,
           id + " inflation range");
    const double ratio = (gdp_sum > 0.0 && country->debt) ? *country->debt / gdp_sum : -1.0;
    expect(ratio >= expect_country.debt_lo && ratio <= expect_country.debt_hi,
           id + " debt/GDP range");
    expect(country->tax_revenue_share &&
               *country->tax_revenue_share >= expect_country.tax_lo &&
               *country->tax_revenue_share <= expect_country.tax_hi,
           id + " tax revenue share range");
  }

  struct KnownPolitics {
    const char* id;
    gsg::data::GovernmentType government;
    const char* leader;
    double personnel_lo;
    double personnel_hi;
    double share_lo;
    double share_hi;
  };
  const KnownPolitics politics[] = {
      {"USA", gsg::data::GovernmentType::presidential_republic, "Donald Trump",
       1.2e6, 1.6e6, 0.025, 0.040},
      {"CHN", gsg::data::GovernmentType::one_party_state, "Xi Jinping", 2.0e6,
       3.2e6, 0.012, 0.025},
      {"GBR", gsg::data::GovernmentType::constitutional_monarchy, "Andy Burnham",
       1.0e5, 2.5e5, 0.015, 0.035},
      {"DEU", gsg::data::GovernmentType::parliamentary_republic, "Friedrich Merz",
       1.5e5, 2.5e5, 0.015, 0.035},
      {"SAU", gsg::data::GovernmentType::absolute_monarchy, "Mohammed bin Salman",
       2.0e5, 4.0e5, 0.04, 0.10},
      {"IND", gsg::data::GovernmentType::parliamentary_republic, "Narendra Modi",
       2.5e6, 3.5e6, 0.015, 0.035},
  };
  for (const auto& known : politics) {
    const gsg::data::Country* country = nullptr;
    for (const auto& c : result.world->countries) {
      if (c.id == known.id) {
        country = &c;
      }
    }
    const std::string id = known.id;
    expect(country && country->government && *country->government == known.government,
           id + " government");
    expect(country && country->leader &&
               country->leader->find(known.leader) != std::string::npos,
           id + " leader");
    expect(country && country->active_personnel &&
               *country->active_personnel >= known.personnel_lo &&
               *country->active_personnel <= known.personnel_hi,
           id + " active personnel");
    expect(country && country->military_gdp_share &&
               *country->military_gdp_share >= known.share_lo &&
               *country->military_gdp_share <= known.share_hi,
           id + " military GDP share");
  }
  const gsg::data::Country* vatican = nullptr;
  for (const auto& c : result.world->countries) {
    if (c.id == "VAT") {
      vatican = &c;
    }
  }
  expect(vatican && vatican->government &&
             *vatican->government == gsg::data::GovernmentType::absolute_monarchy &&
             vatican->leader &&
             vatican->leader->find("Leo XIV") != std::string::npos &&
             vatican->active_personnel && *vatican->active_personnel == 0.0 &&
             vatican->military_gdp_share && *vatican->military_gdp_share == 0.0,
         "Holy See politics fields");
}

void test_politics_fields(const fs::path& tmp) {
  const auto countries = write_temp(tmp, "pol_country.gsd", R"(
[country]
id = aaa
name = Alpha
iso2 = AA
capital_region = aaa_cap
government = parliamentary_republic
regime = hybrid
leader = Ada Lovelace (Prime Minister)
active_personnel = 1200
military_gdp_share = 0.021
)");
  const auto regions = write_temp(tmp, "pol_region.gsd", R"(
[region]
id = aaa_cap
country = aaa
name = Capital
unrest = 0.1
)");
  const auto result = load_world(countries.string(), regions.string());
  expect(result.ok(), "politics fields load");
  if (!result.world || result.world->countries.empty()) {
    return;
  }
  const auto& country = result.world->countries[0];
  expect(country.government &&
             *country.government == gsg::data::GovernmentType::parliamentary_republic,
         "parsed parliamentary republic");
  expect(country.regime && *country.regime == gsg::data::RegimeType::hybrid, "parsed regime");
  expect(country.leader && *country.leader == "Ada Lovelace (Prime Minister)",
         "parsed leader");
  expect(country.active_personnel && *country.active_personnel == 1200.0,
         "parsed active personnel");
  expect(country.military_gdp_share && *country.military_gdp_share == 0.021,
         "parsed military GDP share");

  const auto bad = write_temp(tmp, "pol_bad.gsd", R"(
[country]
id = aaa
name = Alpha
iso2 = AA
capital_region = aaa_cap
government = junta
regime = theocracy
)");
  const auto bad_result = load_world(bad.string(), regions.string());
  expect(!bad_result.ok(), "unknown government token fails");
  bool saw = false;
  for (const auto& e : bad_result.errors) {
    if (e.message.find("government") != std::string::npos) {
      saw = true;
    }
  }
  expect(saw, "reports government token");
  bool saw_regime = false;
  for (const auto& e : bad_result.errors) {
    if (e.message.find("regime must be") != std::string::npos) {
      saw_regime = true;
    }
  }
  expect(saw_regime, "reports regime token");
}

void test_optional_population(const fs::path& tmp) {
  const auto countries = write_temp(tmp, "pop_country.gsd", R"(
[country]
id = aaa
name = Alpha
iso2 = AA
capital_region = aaa_cap
)");
  const auto regions = write_temp(tmp, "pop_region.gsd", R"(
[region]
id = aaa_cap
country = aaa
name = Capital
unrest = 0.1
population = 2500000
)");
  const auto result = load_world(countries.string(), regions.string());
  expect(result.ok(), "optional population loads");
  if (!result.world || result.world->regions.empty()) {
    return;
  }
  expect(result.world->regions[0].population.has_value(), "population present");
  expect(result.world->regions[0].population &&
             *result.world->regions[0].population == 2500000.0,
         "population value 2500000");
}

void test_optional_infrastructure(const fs::path& tmp) {
  const auto countries = write_temp(tmp, "infra_country.gsd", R"(
[country]
id = aaa
name = Alpha
iso2 = AA
capital_region = aaa_cap
)");
  const auto regions = write_temp(tmp, "infra_region.gsd", R"(
[region]
id = aaa_cap
country = aaa
name = Capital
unrest = 0.1
infrastructure = 0.8
)");
  const auto result = load_world(countries.string(), regions.string());
  expect(result.ok(), "optional infrastructure loads");
  if (!result.world || result.world->regions.empty()) {
    return;
  }
  expect(result.world->regions[0].infrastructure.has_value(),
         "infrastructure present");
  expect(result.world->regions[0].infrastructure &&
             *result.world->regions[0].infrastructure == 0.8,
         "infrastructure value 0.8");
}

void test_optional_debt(const fs::path& tmp) {
  const auto countries = write_temp(tmp, "debt_country.gsd", R"(
[country]
id = aaa
name = Alpha
iso2 = AA
capital_region = aaa_cap
debt = 77.5
)");
  const auto regions = write_temp(tmp, "debt_region.gsd", R"(
[region]
id = aaa_cap
country = aaa
name = Capital
unrest = 0.1
)");
  const auto result = load_world(countries.string(), regions.string());
  expect(result.ok(), "optional debt loads");
  if (!result.world || result.world->countries.empty()) {
    return;
  }
  expect(result.world->countries[0].debt.has_value(), "debt present");
  expect(result.world->countries[0].debt && *result.world->countries[0].debt == 77.5,
         "debt value 77.5");
}

void test_optional_tax_revenue_share(const fs::path& tmp) {
  const auto countries = write_temp(tmp, "tax_country.gsd", R"(
[country]
id = aaa
name = Alpha
iso2 = AA
capital_region = aaa_cap
tax_revenue_share = 0.25
)");
  const auto regions = write_temp(tmp, "tax_region.gsd", R"(
[region]
id = aaa_cap
country = aaa
name = Capital
unrest = 0.1
)");
  const auto result = load_world(countries.string(), regions.string());
  expect(result.ok(), "optional tax_revenue_share loads");
  if (!result.world || result.world->countries.empty()) {
    return;
  }
  expect(result.world->countries[0].tax_revenue_share.has_value(),
         "tax_revenue_share present");
  expect(result.world->countries[0].tax_revenue_share &&
             *result.world->countries[0].tax_revenue_share == 0.25,
         "tax_revenue_share value 0.25");
}

void test_optional_unemployment(const fs::path& tmp) {
  const auto countries = write_temp(tmp, "unemp_country.gsd", R"(
[country]
id = aaa
name = Alpha
iso2 = AA
capital_region = aaa_cap
)");
  const auto regions = write_temp(tmp, "unemp_region.gsd", R"(
[region]
id = aaa_cap
country = aaa
name = Capital
unrest = 0.1
unemployment = 0.09
)");
  const auto result = load_world(countries.string(), regions.string());
  expect(result.ok(), "optional unemployment loads");
  if (!result.world || result.world->regions.empty()) {
    return;
  }
  expect(result.world->regions[0].unemployment.has_value(), "unemployment present");
  expect(result.world->regions[0].unemployment &&
             *result.world->regions[0].unemployment == 0.09,
         "unemployment value 0.09");
}

void test_missing_fields(const fs::path& tmp) {
  const auto countries = write_temp(tmp, "missing_country.gsd", R"(
[country]
id = aaa
name = Alpha
# iso2 missing
capital_region = aaa_cap
)");
  const auto regions = write_temp(tmp, "missing_region.gsd", R"(
[region]
id = aaa_cap
country = aaa
name = Capital
# unrest missing
)");
  const auto result = load_world(countries.string(), regions.string());
  expect(!result.ok(), "missing fields fail load");

  bool saw_iso2 = false;
  bool saw_unrest = false;
  for (const auto& e : result.errors) {
    if (e.message.find("iso2") != std::string::npos) {
      saw_iso2 = true;
      expect(e.line > 0, "iso2 error has line");
      expect(!e.file.empty(), "iso2 error has file");
    }
    if (e.message.find("unrest") != std::string::npos) {
      saw_unrest = true;
      expect(e.line > 0, "unrest error has line");
    }
  }
  expect(saw_iso2, "reports missing iso2");
  expect(saw_unrest, "reports missing unrest");
}

void test_bad_values(const fs::path& tmp) {
  // Bad unrest range and bad iso2.
  {
    const auto countries = write_temp(tmp, "bad_iso.gsd", R"(
[country]
id = aaa
name = Alpha
iso2 = USA
capital_region = aaa_cap
)");
    const auto regions = write_temp(tmp, "bad_unrest.gsd", R"(
[region]
id = aaa_cap
country = aaa
name = Capital
unrest = 1.5
)");
    const auto result = load_world(countries.string(), regions.string());
    expect(!result.ok(), "bad values fail load");

    bool saw_iso = false;
    bool saw_unrest = false;
    for (const auto& e : result.errors) {
      if (e.message.find("iso2") != std::string::npos) {
        saw_iso = true;
        expect(e.line > 0, "bad iso2 has line");
      }
      if (e.message.find("unrest") != std::string::npos) {
        saw_unrest = true;
        expect(e.line > 0, "bad unrest has line");
      }
    }
    expect(saw_iso, "reports bad iso2");
    expect(saw_unrest, "reports unrest out of range");
  }

  // Non-numeric unrest.
  {
    const auto countries = write_temp(tmp, "ok_country.gsd", R"(
[country]
id = aaa
name = Alpha
iso2 = AA
capital_region = aaa_cap
)");
    const auto regions = write_temp(tmp, "nan_unrest.gsd", R"(
[region]
id = aaa_cap
country = aaa
name = Capital
unrest = hot
)");
    const auto result = load_world(countries.string(), regions.string());
    expect(!result.ok(), "non-numeric unrest fails");
    bool saw = false;
    for (const auto& e : result.errors) {
      if (e.message.find("unrest") != std::string::npos &&
          e.message.find("number") != std::string::npos) {
        saw = true;
        expect(e.line > 0, "non-numeric unrest has line");
      }
    }
    expect(saw, "reports non-numeric unrest");
  }

  // Unknown country reference.
  {
    const auto countries = write_temp(tmp, "solo_country.gsd", R"(
[country]
id = aaa
name = Alpha
iso2 = AA
capital_region = aaa_cap
)");
    const auto regions = write_temp(tmp, "orphan_region.gsd", R"(
[region]
id = aaa_cap
country = aaa
name = Capital
unrest = 0.1

[region]
id = zzz_x
country = missing
name = Nowhere
unrest = 0.2
)");
    const auto result = load_world(countries.string(), regions.string());
    expect(!result.ok(), "unknown country ref fails");
    bool saw = false;
    for (const auto& e : result.errors) {
      if (e.message.find("unknown country") != std::string::npos) {
        saw = true;
      }
    }
    expect(saw, "reports unknown country");
  }
}

void test_non_finite_values(const fs::path& tmp) {
  // std::from_chars parses these spellings; none may reach world state.
  const char* spellings[] = {"nan", "NaN", "-nan", "inf", "-inf",
                             "Infinity", "1e400"};
  // One country field and one region field per spelling. The checks are
  // ordered so an accepted non-finite value would pass the range check
  // (NaN compares false against every bound).
  for (const char* bad : spellings) {
    const std::string v(bad);
    const auto countries = write_temp(tmp, "nonfinite_country.gsd",
                                      "[country]\nid = aaa\nname = Alpha\n"
                                      "iso2 = AA\ncapital_region = aaa_cap\n"
                                      "debt = " + v + "\n");
    const auto regions = write_temp(tmp, "nonfinite_region.gsd",
                                    "[region]\nid = aaa_cap\ncountry = aaa\n"
                                    "name = Capital\nunrest = 0.1\n"
                                    "population = " + v + "\n");
    const auto result = load_world(countries.string(), regions.string());
    expect(!result.ok(), "non-finite '" + v + "' fails load");
    bool saw_debt = false;
    bool saw_population = false;
    for (const auto& e : result.errors) {
      if (e.message.find("debt must be a number") != std::string::npos) {
        saw_debt = true;
        expect(e.line == 6, "non-finite debt '" + v + "' points at its line");
      }
      if (e.message.find("population must be a number") != std::string::npos) {
        saw_population = true;
        expect(e.line == 6,
               "non-finite population '" + v + "' points at its line");
      }
    }
    expect(saw_debt, "reports non-finite debt '" + v + "'");
    expect(saw_population, "reports non-finite population '" + v + "'");
  }

  // NaN in a [0, 1] field: a NaN would slip past "< 0 || > 1".
  {
    const auto countries = write_temp(tmp, "nan_corruption.gsd", R"(
[country]
id = aaa
name = Alpha
iso2 = AA
capital_region = aaa_cap
corruption = nan
approval = inf
)");
    const auto regions = write_temp(tmp, "nan_unrest_value.gsd", R"(
[region]
id = aaa_cap
country = aaa
name = Capital
unrest = nan
)");
    const auto result = load_world(countries.string(), regions.string());
    expect(!result.ok(), "NaN in a [0, 1] field fails load");
    int number_errors = 0;
    for (const auto& e : result.errors) {
      if (e.message.find("must be a number") != std::string::npos) {
        ++number_errors;
      }
    }
    expect(number_errors == 3,
           "corruption, approval and unrest each report non-finite input");
  }
}

void test_roster_text_encoding() {
  const fs::path root = roster_root();
  const auto result =
      load_world((root / "countries.gsd").string(), (root / "regions.gsd").string());
  if (!result.world) {
    expect(false, "roster loads for encoding checks");
    return;
  }
  bool saw_ago = false;
  for (const auto& c : result.world->countries) {
    if (c.id == "AGO") {
      saw_ago = true;
      // UTF-8 bytes pass through the loader unchanged.
      expect(c.leader.has_value() &&
                 *c.leader == "Jo\xC3\xA3o Louren\xC3\xA7o (President)",
             "AGO leader keeps its UTF-8 bytes");
    }
  }
  expect(saw_ago, "AGO present for encoding check");

  // "Ã" followed by a continuation-range character is UTF-8 that was
  // decoded as Latin-1 upstream ("RegiÃ³n" for "Región").
  int mojibake = 0;
  for (const auto& r : result.world->regions) {
    const auto at = r.name.find("\xC3\x83");
    if (at != std::string::npos) {
      ++mojibake;
      std::cerr << "  mojibake region name: " << r.name << '\n';
    }
  }
  expect(mojibake == 0, "no double-encoded region names in the roster");
}

}  // namespace

int main() {
  const fs::path tmp = fs::temp_directory_path() / "gsg_data_tests";
  fs::create_directories(tmp);

  test_successful_load();
  test_roster_load();
  test_politics_fields(tmp);
  test_optional_population(tmp);
  test_optional_infrastructure(tmp);
  test_optional_debt(tmp);
  test_optional_tax_revenue_share(tmp);
  test_optional_unemployment(tmp);
  test_missing_fields(tmp);
  test_bad_values(tmp);
  test_non_finite_values(tmp);
  test_roster_text_encoding();

  if (g_failed != 0) {
    std::cerr << g_failed << " assertion(s) failed\n";
    return 1;
  }
  std::cout << "all data loader tests passed\n";
  return 0;
}
