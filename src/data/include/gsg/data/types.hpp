#pragma once

#include <optional>
#include <string>
#include <vector>

namespace gsg::data {

/// A sovereign country entry loaded from world data.
///
/// Optional national seeds for live sim state (PLACEHOLDER).
/// When absent: debt → 0; corruption → 0.3; approval → 0.5; inflation → 0.02;
/// interest_rate → 0.04.
struct Country {
  std::string id;              ///< Stable modder id, e.g. "usa"
  std::string name;            ///< Display name
  std::string iso2;            ///< ISO-3166-1 alpha-2 style code (identifier)
  std::string capital_region;  ///< Region id of the capital
  std::optional<double> debt;          ///< Optional PLACEHOLDER national debt ≥ 0
  std::optional<double> corruption;    ///< Optional PLACEHOLDER corruption in [0, 1]
  std::optional<double> approval;      ///< Optional PLACEHOLDER approval in [0, 1]
  std::optional<double> inflation;     ///< Optional PLACEHOLDER yearly inflation in [-0.05, 1]
  std::optional<double> interest_rate; ///< Optional PLACEHOLDER yearly interest rate in [0, 1]
};

/// A subnational region. Regions are the unit of unrest / regional mood.
///
/// Optional seeds for live sim state (PLACEHOLDER).
/// When absent: population → 1,000,000; infrastructure → 0.5; unemployment → 0.05;
/// food / energy / materials → 100; education / healthcare → 0.4; crime → 0.3; gdp → 1000.
struct Region {
  std::string id;       ///< Stable modder id, e.g. "usa_dc"
  std::string country;  ///< Owning country id
  std::string name;     ///< Display name
  double unrest = 0.0;  ///< Placeholder unrest in [0, 1]
  std::optional<double> population;      ///< Optional PLACEHOLDER population seed
  std::optional<double> infrastructure;  ///< Optional PLACEHOLDER infrastructure in [0, 1]
  std::optional<double> unemployment;    ///< Optional PLACEHOLDER unemployment in [0, 1]
  std::optional<double> food;            ///< Optional PLACEHOLDER food stock ≥ 0
  std::optional<double> energy;          ///< Optional PLACEHOLDER energy stock ≥ 0
  std::optional<double> materials;       ///< Optional PLACEHOLDER materials stock ≥ 0
  std::optional<double> education;       ///< Optional PLACEHOLDER education in [0, 1]
  std::optional<double> healthcare;      ///< Optional PLACEHOLDER healthcare in [0, 1]
  std::optional<double> crime;           ///< Optional PLACEHOLDER crime in [0, 1]
  std::optional<double> gdp;             ///< Optional PLACEHOLDER regional GDP ≥ 0
};

/// Full world content snapshot produced by the loader.
struct WorldData {
  std::vector<Country> countries;
  std::vector<Region> regions;
};

}  // namespace gsg::data
