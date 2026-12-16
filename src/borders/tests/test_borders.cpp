#include "gsg/borders/borders.hpp"

#include <exception>
#include <iostream>
#include <string>

#ifndef GSG_BORDERS_DATA_DIR
#error "GSG_BORDERS_DATA_DIR must be defined"
#endif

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

std::size_t total_rings(const gsg::borders::Country& c) {
  std::size_t n = c.rings.size();
  for (const auto& r : c.regions) {
    n += r.rings.size();
  }
  return n;
}

std::size_t total_points(const gsg::borders::Country& c) {
  std::size_t n = 0;
  for (const auto& ring : c.rings) {
    n += ring.points.size();
  }
  for (const auto& region : c.regions) {
    for (const auto& ring : region.rings) {
      n += ring.points.size();
    }
  }
  return n;
}

}  // namespace

int main() {
  const std::string data_dir = GSG_BORDERS_DATA_DIR;
  const std::string manifest = data_dir + "/manifest.gsgbm";

  try {
    const auto dataset = gsg::borders::load_manifest(manifest);

    expect(!dataset.snapshot.empty(), "snapshot id recorded");
    expect(dataset.countries.size() == 233, "ADM0 country count is 233");

    std::size_t regions = 0;
    for (const auto& c : dataset.countries) {
      regions += c.regions.size();
    }
    expect(regions == 3243, "ADM1 region count is 3243");
    std::cout << "info: countries=" << dataset.countries.size()
              << " regions=" << regions
              << " snapshot=" << dataset.snapshot << '\n';

    const auto* usa = gsg::borders::find_country(dataset, "USA");
    expect(usa != nullptr, "USA present");
    if (usa) {
      expect(!usa->rings.empty(), "USA has ADM0 rings");
      expect(usa->regions.size() >= 1, "USA has at least one ADM1 region");
      expect(total_points(*usa) > 1000, "USA has substantial vertex data");
      expect(total_rings(*usa) >= 1, "USA ring tally");
      std::cout << "info: USA name=" << usa->name
                << " adm0_rings=" << usa->rings.size()
                << " adm1_regions=" << usa->regions.size()
                << " points=" << total_points(*usa) << '\n';
    }

    // File-error reporting: missing path should throw with useful text.
    bool threw = false;
    try {
      (void)gsg::borders::load_pack(data_dir + "/packs/does-not-exist.gsgb");
    } catch (const std::exception& ex) {
      threw = true;
      const std::string msg = ex.what();
      expect(msg.find("borders:") != std::string::npos,
             "error prefix present");
      expect(msg.find("could not open") != std::string::npos,
             "open failure message");
    }
    expect(threw, "missing pack throws");

  } catch (const std::exception& ex) {
    std::cerr << "FAIL: exception while loading borders: " << ex.what() << '\n';
    return 1;
  }

  if (g_failed > 0) {
    std::cerr << g_failed << " assertion(s) failed\n";
    return 1;
  }
  std::cout << "all borders tests passed\n";
  return 0;
}
