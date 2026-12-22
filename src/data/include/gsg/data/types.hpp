#pragma once

#include <optional>
#include <string>
#include <vector>

namespace gsg::data {

/// De jure system, collapsed to five tokens. See data/world/roster/SOURCES.md.
/// Not a live simulation field and not written into the save.
enum class GovernmentType {
  presidential_republic,
  parliamentary_republic,
  constitutional_monarchy,
  absolute_monarchy,
  one_party_state,
};

/// How power actually works, where it differs from the formal government
/// (fix log item 20): an electoral autocracy is a republic on paper.
enum class RegimeType {
  democracy,
  hybrid,
  autocracy,
};

/// A sovereign country entry loaded from world data.
///
/// Optional national seeds for live sim state.
/// When absent the simulation uses its placeholder: debt → 0; corruption → 0.3;
/// approval → 0.5; inflation → 0.02; interest_rate → 0.04.
/// The roster sets corruption, debt, and inflation where a source exists.
/// `tax_revenue_share`, `government`, and `leader` are loaded for the roster
/// and are not live sim fields. `active_personnel` seeds army strength
/// (10,000 people per point). `military_gdp_share` seeds the military slider
/// (0.02 of GDP is the default 0.25). Absent either field, the live army
/// still starts at 10 and the slider at 0.25. Approval and interest rate
/// stay absent on the roster.
struct Country {
  std::string id;              ///< Stable modder id, e.g. "usa"
  std::string name;            ///< Display name
  std::string iso2;            ///< ISO-3166-1 alpha-2 style code (identifier)
  std::string capital_region;  ///< Region id of the capital
  std::optional<double> debt;          ///< Optional national debt ≥ 0
  std::optional<double> corruption;    ///< Optional corruption in [0, 1]
  std::optional<double> approval;      ///< Optional approval in [0, 1]
  std::optional<double> inflation;     ///< Optional yearly inflation in [-0.05, 1]
  std::optional<double> interest_rate; ///< Optional yearly interest rate in [0, 1]
  /// Central-government tax revenue divided by GDP, in [0, 1].
  /// Not copied into the live tax rate (that slider stays at its default).
  std::optional<double> tax_revenue_share;
  std::optional<GovernmentType> government;
  /// Optional override of the regime the government type implies.
  std::optional<RegimeType> regime;
  /// Head of state or government, "Name (office)".
  std::optional<std::string> leader;
  /// Active armed-forces personnel. Zero is a published or documented figure.
  std::optional<double> active_personnel;
  /// Military spending divided by GDP, as a fraction in [0, 1].
  /// Seeds the live military_spending slider when present.
  std::optional<double> military_gdp_share;
};

/// A subnational region. Regions are the unit of unrest / regional mood.
///
/// Optional seeds for live sim state.
/// When absent the simulation uses its placeholder: population → 1,000,000;
/// infrastructure → 0.5; unemployment → 0.05; food / energy / materials → 100;
/// education / healthcare → 0.4; crime → 0.3; gdp → 1000.
/// The roster fills population, gdp, unemployment, and healthcare where an
/// open source exists, and leaves the others absent.
struct Region {
  std::string id;       ///< Stable modder id, e.g. "usa_dc"
  std::string country;  ///< Owning country id
  std::string name;     ///< Display name
  double unrest = 0.0;  ///< Unrest in [0, 1]; not a sourced statistic
  std::optional<double> population;      ///< Optional population (people)
  std::optional<double> infrastructure;  ///< Optional infrastructure in [0, 1]
  std::optional<double> unemployment;    ///< Optional unemployment in [0, 1]
  std::optional<double> food;            ///< Optional food stock ≥ 0
  std::optional<double> energy;          ///< Optional energy stock ≥ 0
  std::optional<double> materials;       ///< Optional materials stock ≥ 0
  std::optional<double> education;       ///< Optional education in [0, 1]
  std::optional<double> healthcare;      ///< Optional healthcare in [0, 1]
  std::optional<double> crime;           ///< Optional crime in [0, 1]
  std::optional<double> gdp;             ///< Optional regional GDP ≥ 0
};

/// Full world content snapshot produced by the loader.
struct WorldData {
  std::vector<Country> countries;
  std::vector<Region> regions;
};

}  // namespace gsg::data
