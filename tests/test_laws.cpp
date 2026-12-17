#include "gsg/sim/laws.hpp"
#include "test_harness.hpp"

#include <cmath>

namespace {

[[nodiscard]] bool nearly(double a, double b) {
  return std::fabs(a - b) < 1e-12;
}

}  // namespace

GSG_TEST(adopting_a_law_spends_its_capital) {
  gsg::GovernmentState gov{.political_capital = 5.0, .adopted = {}};
  const auto* law = gsg::find_law("universal_healthcare");
  GSG_EXPECT(law != nullptr);
  GSG_EXPECT(gsg::adopt_law(gov, *law));
  GSG_EXPECT(nearly(gov.political_capital, 2.0));
  GSG_EXPECT(gsg::is_adopted(gov, "universal_healthcare"));
}

GSG_TEST(adopting_fails_and_changes_nothing_when_capital_is_short) {
  gsg::GovernmentState gov{.political_capital = 1.0, .adopted = {}};
  const auto* law = gsg::find_law("universal_healthcare");
  GSG_EXPECT(law != nullptr);
  GSG_EXPECT(!gsg::can_adopt(gov, *law));
  GSG_EXPECT(!gsg::adopt_law(gov, *law));
  GSG_EXPECT(nearly(gov.political_capital, 1.0));
  GSG_EXPECT(gov.adopted.empty());
}

GSG_TEST(a_law_cannot_be_adopted_twice) {
  gsg::GovernmentState gov{.political_capital = 10.0, .adopted = {}};
  const auto* law = gsg::find_law("public_sector_austerity");
  GSG_EXPECT(law != nullptr);
  GSG_EXPECT(gsg::adopt_law(gov, *law));
  GSG_EXPECT(!gsg::adopt_law(gov, *law));
  GSG_EXPECT(nearly(gov.political_capital, 9.0));
  GSG_EXPECT(gov.adopted.size() == 1);
}

GSG_TEST(repealing_removes_the_law_without_refund) {
  gsg::GovernmentState gov{.political_capital = 5.0, .adopted = {}};
  const auto* law = gsg::find_law("defence_pact_reform");
  GSG_EXPECT(law != nullptr);
  GSG_EXPECT(gsg::adopt_law(gov, *law));
  GSG_EXPECT(gsg::repeal_law(gov, "defence_pact_reform"));
  GSG_EXPECT(!gsg::is_adopted(gov, "defence_pact_reform"));
  GSG_EXPECT(nearly(gov.political_capital, 3.0));
  GSG_EXPECT(!gsg::repeal_law(gov, "defence_pact_reform"));
}

GSG_TEST(total_effects_sums_adopted_laws_and_ignores_unknown_ids) {
  gsg::GovernmentState gov{.political_capital = 10.0, .adopted = {}};
  GSG_EXPECT(gsg::adopt_law(gov, *gsg::find_law("universal_healthcare")));
  GSG_EXPECT(gsg::adopt_law(gov, *gsg::find_law("public_sector_austerity")));
  gov.adopted.emplace_back("not_a_law");
  const auto sum = gsg::total_effects(gov);
  GSG_EXPECT(nearly(sum.tax_rate_delta, 0.0));
  GSG_EXPECT(nearly(sum.social_spending_delta, 0.0));
  GSG_EXPECT(nearly(sum.approval_daily_delta, -0.001));
  GSG_EXPECT(nearly(sum.security_spending_delta, 0.0));
}

GSG_TEST(no_laws_means_no_effects) {
  const gsg::GovernmentState gov{};
  const auto sum = gsg::total_effects(gov);
  GSG_EXPECT(nearly(sum.tax_rate_delta, 0.0));
  GSG_EXPECT(nearly(sum.approval_daily_delta, 0.0));
}

GSG_TEST(political_capital_is_clamped_to_the_cap) {
  gsg::GovernmentState gov{.political_capital = 9.5, .adopted = {}};
  gsg::add_political_capital(gov, 2.0, 10.0);
  GSG_EXPECT(nearly(gov.political_capital, 10.0));
  gsg::add_political_capital(gov, -20.0, 10.0);
  GSG_EXPECT(nearly(gov.political_capital, 0.0));
}

GSG_TEST(find_law_returns_null_for_unknown_ids) {
  GSG_EXPECT(gsg::find_law("nope") == nullptr);
  GSG_EXPECT(gsg::placeholder_laws().size() == 3);
}
