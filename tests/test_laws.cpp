#include <string>
#include "gsg/sim/laws.hpp"
#include "gsg/sim/world_state.hpp"
#include "test_harness.hpp"

#include <cmath>

namespace {

[[nodiscard]] bool nearly(double a, double b) { return std::fabs(a - b) < 1e-12; }

[[nodiscard]] gsg::GovernmentState with_capital(double capital) {
  gsg::GovernmentState gov;
  gov.political_capital = capital;
  return gov;
}

gsg::WorldState law_world() {
  gsg::WorldState world;
  gsg::CountryState c;
  c.id = "aaa";
  c.name = "aaa";
  c.iso2 = "aa";
  c.capital_region = "aaa_1";
  gsg::CountryState d = c;
  d.id = "bbb";
  d.name = "bbb";
  d.iso2 = "bb";
  d.capital_region = "bbb_1";
  gsg::RegionState r;
  r.id = "aaa_1";
  r.country = "aaa";
  r.name = "aaa_1";
  gsg::RegionState s = r;
  s.id = "bbb_1";
  s.country = "bbb";
  s.name = "bbb_1";
  world.set_countries({c, d});
  world.set_regions({r, s});
  (void)world.seed_starting_programs({});
  for (auto& country : world.countries()) {
    country.government.political_capital = 10.0;
  }
  return world;
}

void days(gsg::WorldState& w, int n) {
  gsg::DeterministicRng rng(3);
  for (int i = 0; i < n; ++i) {
    w.advance_day(rng);
  }
}

} // namespace

GSG_TEST(law_catalogue_has_three_laws_per_engine) {
  int per_engine[3] = {0, 0, 0};
  for (const auto& law : gsg::law_catalogue()) {
    GSG_EXPECT(law.engine < 3);
    ++per_engine[law.engine];
    GSG_EXPECT(gsg::find_law(law.id) == &law);
    GSG_EXPECT(law.political_capital_cost > 0.0);
    GSG_EXPECT(law.gain_multiplier >= 1.0);
  }
  GSG_EXPECT(per_engine[0] == 3 && per_engine[1] == 3 && per_engine[2] == 3);
  GSG_EXPECT(gsg::find_law("nope") == nullptr);
}

GSG_TEST(enacting_a_law_spends_capital_and_starts_the_cooldown) {
  auto gov = with_capital(5.0);
  const auto* law = gsg::find_law("universal_healthcare");
  GSG_EXPECT(law != nullptr);
  GSG_EXPECT(gsg::enact_on(gov, *law, 0.5, 0.5) == gsg::LawError::None);
  GSG_EXPECT(nearly(gov.political_capital, 2.0));
  GSG_EXPECT(gsg::is_adopted(gov, "universal_healthcare"));
  GSG_EXPECT(gov.cooldown_days == gsg::law_cooldown_days(0.5, 0.5));
  GSG_EXPECT(gov.days_since_change == 0);
  // Parliament is busy: nothing else until the cooldown ends.
  GSG_EXPECT(gsg::enact_on(gov, *gsg::find_law("conscription"), 0.5, 0.5) ==
             gsg::LawError::Cooldown);
}

GSG_TEST(enacting_fails_and_changes_nothing_when_capital_is_short_or_in_force) {
  auto gov = with_capital(1.0);
  const auto* law = gsg::find_law("universal_healthcare");
  GSG_EXPECT(gsg::can_enact(gov, *law) == gsg::LawError::NotEnoughCapital);
  GSG_EXPECT(gsg::enact_on(gov, *law, 0.5, 0.5) == gsg::LawError::NotEnoughCapital);
  GSG_EXPECT(nearly(gov.political_capital, 1.0));
  GSG_EXPECT(gov.adopted.empty());
  gov = with_capital(10.0);
  GSG_EXPECT(gsg::enact_on(gov, *law, 0.5, 0.5) == gsg::LawError::None);
  gov.cooldown_days = 0;
  GSG_EXPECT(gsg::enact_on(gov, *law, 0.5, 0.5) == gsg::LawError::AlreadyInForce);
}

GSG_TEST(big_countries_and_low_trust_wait_longer_between_laws) {
  GSG_EXPECT(gsg::law_cooldown_days(1.0, 0.5) > gsg::law_cooldown_days(0.0, 0.5));
  GSG_EXPECT(gsg::law_cooldown_days(0.5, 0.1) > gsg::law_cooldown_days(0.5, 0.9));
  GSG_EXPECT(gsg::law_cooldown_days(0.0, 1.0) == 58);
  GSG_EXPECT(gsg::law_cooldown_days(1.0, 0.0) == 202);
}

GSG_TEST(an_early_repeal_costs_trust_and_a_late_one_does_not) {
  const auto* law = gsg::find_law("fiscal_rule");
  auto gov = with_capital(10.0);
  GSG_EXPECT(gsg::enact_on(gov, *law, 0.5, 0.5) == gsg::LawError::None);
  gov.cooldown_days = 0;
  gov.days_in_force[0] = 100;
  GSG_EXPECT(gsg::repeal_on(gov, *law, 0.5, 0.5) == gsg::LawError::None);
  GSG_EXPECT(nearly(gov.political_capital, 10.0 - 3.0 - 1.5));
  GSG_EXPECT(nearly(gov.pending_trust_hit, gsg::LawParams::k_early_repeal_trust));
  GSG_EXPECT(!gsg::is_adopted(gov, "fiscal_rule"));
  GSG_EXPECT(gov.days_in_force.empty());
  GSG_EXPECT(gsg::repeal_on(gov, *law, 0.5, 0.5) == gsg::LawError::NotInForce);

  auto late = with_capital(10.0);
  GSG_EXPECT(gsg::enact_on(late, *law, 0.5, 0.5) == gsg::LawError::None);
  late.cooldown_days = 0;
  late.days_in_force[0] = 400;
  GSG_EXPECT(gsg::repeal_on(late, *law, 0.5, 0.5) == gsg::LawError::None);
  GSG_EXPECT(nearly(late.pending_trust_hit, 0.0));
}

GSG_TEST(law_totals_multiply_gains_and_sum_approval) {
  auto gov = with_capital(0.0);
  gov.adopted = {"civil_service_reform", "universal_healthcare", "conscription", "not_a_law"};
  const auto t = gsg::law_totals(gov);
  GSG_EXPECT(nearly(t.gain[1], 1.30 * 1.10));
  GSG_EXPECT(nearly(t.gain[2], 1.10));
  GSG_EXPECT(nearly(t.gain[0], 1.0));
  GSG_EXPECT(nearly(t.lag, 0.85));
  GSG_EXPECT(nearly(t.approval_daily, 0.0002 - 0.0005));
  GSG_EXPECT(nearly(gsg::law_totals(gsg::GovernmentState{}).lag, 1.0));
}

GSG_TEST(political_capital_is_clamped_to_the_cap) {
  auto gov = with_capital(9.5);
  gsg::add_political_capital(gov, 2.0, 10.0);
  GSG_EXPECT(nearly(gov.political_capital, 10.0));
  gsg::add_political_capital(gov, -20.0, 10.0);
  GSG_EXPECT(nearly(gov.political_capital, 0.0));
}

GSG_TEST(a_law_holds_its_slider_band) {
  auto w = law_world();
  GSG_EXPECT(w.enact_law("aaa", "universal_healthcare") == gsg::LawError::None);
  GSG_EXPECT(w.find_country("aaa")->healthcare_investment >= 0.40);
  (void)w.set_healthcare_investment("aaa", 0.0);
  days(w, 1);
  GSG_EXPECT(nearly(w.find_country("aaa")->healthcare_investment, 0.40));
  // The other country is unbound.
  (void)w.set_healthcare_investment("bbb", 0.0);
  days(w, 1);
  GSG_EXPECT(nearly(w.find_country("bbb")->healthcare_investment, 0.0));
  GSG_EXPECT(w.enact_law("zzz", "universal_healthcare") == gsg::LawError::UnknownCountry);
  GSG_EXPECT(w.enact_law("aaa", "nope") == gsg::LawError::UnknownLaw);
}

GSG_TEST(changing_a_law_unsettles_regions_for_thirty_days) {
  auto w = law_world();
  GSG_EXPECT(w.enact_law("aaa", "conscription") == gsg::LawError::None);
  days(w, 1);
  const auto law_line = static_cast<std::size_t>(gsg::UnrestCause::LawChange);
  GSG_EXPECT(w.regions()[0].unrest_causes[law_line] > 0.0);
  GSG_EXPECT(w.regions()[1].unrest_causes[law_line] == 0.0);
  days(w, 30);
  GSG_EXPECT(w.regions()[0].unrest_causes[law_line] == 0.0);
}

GSG_TEST(a_reform_law_builds_trust_faster) {
  auto plain = law_world();
  auto reform = law_world();
  GSG_EXPECT(reform.enact_law("aaa", "civil_service_reform") == gsg::LawError::None);
  for (auto* w : {&plain, &reform}) {
    (void)w->set_education_investment("aaa", 1.0);
    (void)w->set_stability_spending("aaa", 1.0);
    (void)w->set_anti_corruption_spending("aaa", 0.2);
  }
  days(plain, 365);
  days(reform, 365);
  const auto* a = plain.find_country("aaa");
  const auto* b = reform.find_country("aaa");
  GSG_EXPECT(b->inertia.institutional_trust > a->inertia.institutional_trust);
}

GSG_TEST(an_early_repeal_lowers_trust_the_next_day) {
  auto w = law_world();
  GSG_EXPECT(w.enact_law("aaa", "fiscal_rule") == gsg::LawError::None);
  w.find_country("aaa")->government.cooldown_days = 0;
  const double before = w.find_country("aaa")->inertia.institutional_trust;
  GSG_EXPECT(w.repeal_law("aaa", "fiscal_rule") == gsg::LawError::None);
  days(w, 1);
  const double after = w.find_country("aaa")->inertia.institutional_trust;
  GSG_EXPECT(after < before - 0.9 * gsg::LawParams::k_early_repeal_trust);
  GSG_EXPECT(w.find_country("aaa")->government.pending_trust_hit == 0.0);
}

GSG_TEST(ai_law_choice_answers_a_need_before_its_favourite) {
  auto gov = with_capital(3.0);
  gsg::AiLawView v;
  v.favourite = "fiscal_rule";
  // Its favourite waits until there is capital to spare.
  GSG_EXPECT(gsg::ai_law_to_enact(gov, v).empty());
  gov.political_capital = 3.0 + gsg::LawParams::k_ai_law_reserve;
  GSG_EXPECT(gsg::ai_law_to_enact(gov, v) == "fiscal_rule");
  // War and a cut-off trade come first, and may spend the reserve.
  gov.political_capital = 3.0;
  v.trade_shock = 0.10;
  GSG_EXPECT(gsg::ai_law_to_enact(gov, v) == "strategic_reserves_act");
  v.at_war = true;
  GSG_EXPECT(gsg::ai_law_to_enact(gov, v) == "conscription");
  v.approval = 0.2;
  GSG_EXPECT(gsg::ai_law_to_enact(gov, v) == "professional_army");
  // A broke government takes on no professional army; a busy one nothing.
  v.risk_premium = 0.10;
  v.trade_shock = 0.0;
  GSG_EXPECT(gsg::ai_law_to_enact(gov, v).empty());
  v = {};
  v.favourite = "fiscal_rule";
  gov.political_capital = 10.0;
  gov.cooldown_days = 5;
  GSG_EXPECT(gsg::ai_law_to_enact(gov, v).empty());
}

GSG_TEST(ai_repeals_a_law_once_its_need_has_passed_but_never_early) {
  auto gov = with_capital(5.0);
  gov.adopted = {"conscription"};
  gov.days_in_force = {gsg::LawParams::k_early_repeal_days - 1};
  gsg::AiLawView v;
  GSG_EXPECT(gsg::ai_law_to_repeal(gov, v).empty());
  gov.days_in_force = {gsg::LawParams::k_early_repeal_days};
  GSG_EXPECT(gsg::ai_law_to_repeal(gov, v) == "conscription");
  v.at_war = true;
  GSG_EXPECT(gsg::ai_law_to_repeal(gov, v).empty());
  gov.adopted = {"universal_healthcare"};
  GSG_EXPECT(gsg::ai_law_to_repeal(gov, v).empty());
  v.risk_premium = gsg::LawParams::k_ai_law_premium_bad;
  GSG_EXPECT(gsg::ai_law_to_repeal(gov, v) == "universal_healthcare");
}

GSG_TEST(ai_governments_legislate_but_never_for_the_player_or_a_scripted_country) {
  auto w = law_world();
  w.set_player_country("aaa");
  w.apply_ai_governments();
  GSG_EXPECT(w.find_country("aaa")->government.adopted.empty());
  GSG_EXPECT(w.find_country("bbb")->government.adopted.size() == 1);
  auto x = law_world();
  x.set_player_country("aaa");
  x.set_scripted_laws("bbb");
  x.apply_ai_governments();
  GSG_EXPECT(x.find_country("bbb")->government.adopted.empty());
}

GSG_TEST(every_law_says_what_it_does) {
  for (const auto& law : gsg::law_catalogue()) {
    const auto text = gsg::law_effect_text(law);
    GSG_EXPECT(text.find("% faster") != std::string::npos);
    GSG_EXPECT(text.size() < 110);
  }
  GSG_EXPECT(gsg::law_effect_text(*gsg::find_law("civil_service_reform")) ==
             "Trust builds 30% faster, all programs 15% sooner, anti-corruption at least 20%");
}
