#include "gsg/data/statistics.hpp"
#include "../test_harness.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

namespace {

const std::string k_header =
    "iso3,indicator,value,unit,year,status,provider,source_code,license,retrieved,note\n";

}  // namespace

GSG_TEST(statistics_parses_sourced_estimated_and_missing_rows) {
  const std::string text = k_header +
      "AFG,gdp_usd,1000.5,current US$,2024,sourced,worldbank_wdi,NY.GDP,CC-BY-4.0,2026-12-17,\n"
      "AFG,inflation_cpi_pct,3.0,percent,2025,estimated,imf_weo,PCPI,CC-BY,2026-12-17,IMF projection\n"
      "AFG,central_gov_debt_pct_gdp,,percent of GDP,,missing,worldbank_wdi,GC.DOD,CC-BY-4.0,2026-12-17,provider publishes no value for this country\n";
  std::string error;
  const auto rows = gsg::data::parse_statistics_csv(text, error);
  GSG_EXPECT(error.empty());
  GSG_EXPECT(rows.size() == 3);
  GSG_EXPECT(rows.size() == 3 && rows[0].status == gsg::data::StatStatus::Sourced);
  GSG_EXPECT(rows.size() == 3 && rows[0].value.has_value() && *rows[0].value == 1000.5);
  GSG_EXPECT(rows.size() == 3 && rows[0].year.has_value() && *rows[0].year == 2024);
  GSG_EXPECT(rows.size() == 3 && rows[1].status == gsg::data::StatStatus::Estimated);
  GSG_EXPECT(rows.size() == 3 && rows[2].status == gsg::data::StatStatus::Missing);
  GSG_EXPECT(rows.size() == 3 && !rows[2].value.has_value());
  GSG_EXPECT(rows.size() == 3 && !rows[2].year.has_value());
  GSG_EXPECT(rows.size() == 3 && rows[2].note == "provider publishes no value for this country");
}

GSG_TEST(statistics_handles_quoted_fields_with_commas_and_quotes) {
  const std::string text = k_header +
      "FRA,gdp_usd,5,\"billion current US$, rounded\",2023,sourced,imf_weo,NGDPD,CC-BY,2026-12-17,\"said \"\"ok\"\", then left\"\n";
  std::string error;
  const auto rows = gsg::data::parse_statistics_csv(text, error);
  GSG_EXPECT(error.empty());
  GSG_EXPECT(rows.size() == 1);
  GSG_EXPECT(rows.size() == 1 && rows[0].unit == "billion current US$, rounded");
  GSG_EXPECT(rows.size() == 1 && rows[0].note == "said \"ok\", then left");
}

GSG_TEST(statistics_rejects_a_wrong_header_and_bad_rows) {
  std::string error;
  const auto wrong = gsg::data::parse_statistics_csv("iso3,indicator\nAFG,x\n", error);
  GSG_EXPECT(wrong.empty());
  GSG_EXPECT(!error.empty());

  error.clear();
  const auto short_row = gsg::data::parse_statistics_csv(
      k_header + "AFG,gdp_usd,1,unit\n", error);
  GSG_EXPECT(short_row.empty());
  GSG_EXPECT(!error.empty());

  error.clear();
  const auto open_quote = gsg::data::parse_statistics_csv(
      k_header + "AFG,\"gdp_usd,1,unit,2024,sourced,p,c,l,r,n\n", error);
  GSG_EXPECT(open_quote.empty());
  GSG_EXPECT(!error.empty());
}

GSG_TEST(statistics_non_finite_values_are_not_numbers) {
  const std::string text = k_header +
      "AFG,gdp_usd,nan,unit,2024,sourced,p,c,l,r,\n";
  std::string error;
  const auto rows = gsg::data::parse_statistics_csv(text, error);
  GSG_EXPECT(error.empty());
  GSG_EXPECT(rows.size() == 1 && !rows[0].value.has_value());
}

GSG_TEST(statistics_status_words_round_trip) {
  GSG_EXPECT(gsg::data::parse_stat_status("sourced") == gsg::data::StatStatus::Sourced);
  GSG_EXPECT(gsg::data::parse_stat_status("estimated") == gsg::data::StatStatus::Estimated);
  GSG_EXPECT(gsg::data::parse_stat_status("missing") == gsg::data::StatStatus::Missing);
  GSG_EXPECT(gsg::data::parse_stat_status("SOURCED") == gsg::data::StatStatus::Unknown);
  GSG_EXPECT(gsg::data::stat_status_word(gsg::data::StatStatus::Estimated) == "estimated");
}

GSG_TEST(statistics_committed_csv_parses_every_row) {
  const char* root = std::getenv("GSG_DATA_ROOT");
  if (!root) {
    return;  // Needs the repository data folder; run with GSG_DATA_ROOT set.
  }
  const auto path = std::filesystem::path(root) / "world" / "statistics" / "indicators.csv";
  std::ifstream in(path, std::ios::binary);
  GSG_EXPECT(in.good());
  std::stringstream buffer;
  buffer << in.rdbuf();
  std::string error;
  const auto rows = gsg::data::parse_statistics_csv(buffer.str(), error);
  GSG_EXPECT(error.empty());
  GSG_EXPECT(rows.size() == 8385);
}
