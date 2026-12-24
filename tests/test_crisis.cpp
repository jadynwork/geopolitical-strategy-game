// The player's answers to a crisis (crisis.hpp, D-045).
#include "gsg/sim/crisis.hpp"
#include "gsg/sim/forces.hpp"
#include "gsg/sim/save.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/sim/world_state.hpp"
#include "test_harness.hpp"

#include <algorithm>
#include <cmath>
#include <string>

namespace {

using gsg::CrisisEnd;
using gsg::CrisisMove;
using gsg::CrisisParams;
using gsg::ForcesParams;

// aaa_cap - aaa_2 - bbb_2 - bbb_cap ; ccc_cap touches aaa_2.
constexpr const char* k_map_csv =
    "region_id,lat,lon,area_km2,terrain,neighbors,oil,gas,minerals,farmland,timber\n"
    "aaa_cap,10.0,10.0,20000,plains,aaa_2,0,0,0,0,0\n"
    "aaa_2,10.0,10.5,20000,plains,aaa_cap;bbb_2;ccc_cap,0,0,0,0,0\n"
    "bbb_2,10.0,11.0,20000,plains,aaa_2;bbb_cap,0,0,0,0,0\n"
    "bbb_cap,10.0,11.5,20000,urban,bbb_2,0,0,0,0,0\n"
    "ccc_cap,10.5,10.5,20000,mountain,aaa_2,0,0,0,0,0\n";

constexpr std::uint64_t k_start = 419;  // one of bbb's monthly turns
constexpr std::uint32_t k_id = 7;

void add_companies(gsg::WorldState& w, const char* country, const char* region, int n) {
  gsg::UnitCounts u{};
  u[static_cast<std::size_t>(gsg::UnitKind::Rifle)] = 3;
  w.find_country(country)->treasury = 1.0e6;
  for (int i = 0; i < n; ++i) {
    const auto id = gsg::purchase_company(w, country, region, u).company;
    w.forces().find_company(id)->training_days = 0;
  }
}

/// bbb, five times as strong, threatens aaa over a hostile border: the crisis
/// opened today, day k_start. The player is `player`.
gsg::WorldState make_crisis(const char* player = "aaa") {
  gsg::WorldState w;
  const auto country = [](const char* id, const char* cap) {
    gsg::CountryState c;
    c.id = id;
    c.name = id;
    c.iso2 = std::string(id).substr(0, 2);
    c.capital_region = cap;
    c.treasury = 1.0e6;
    c.army_strength = 2.0;
    c.approval = 0.6;
    c.politics.personality = static_cast<std::uint8_t>(gsg::GovernmentPersonality::growth);
    c.inertia.seeded = true;
    c.inertia.institutional_trust = 0.5;
    c.government.political_capital = 5.0;
    return c;
  };
  const auto region = [](const char* id, const char* owner) {
    gsg::RegionState r;
    r.id = id;
    r.country = owner;
    r.name = id;
    r.population = 1.0e6;
    r.gdp = 1000.0;
    return r;
  };
  w.set_countries({country("aaa", "aaa_cap"), country("bbb", "bbb_cap"), country("ccc", "ccc_cap")});
  w.set_regions({region("aaa_cap", "aaa"), region("aaa_2", "aaa"), region("bbb_2", "bbb"),
                 region("bbb_cap", "bbb"), region("ccc_cap", "ccc")});
  w.forces().set_map(gsg::parse_region_map(k_map_csv));
  w.set_player_country(player);
  add_companies(w, "bbb", "bbb_cap", 3);
  w.find_country("bbb")->army_strength = 10.0;
  (void)w.set_relation("aaa", "bbb", -0.8);
  auto& f = w.forces();
  f.set_counters(f.next_company_id(), f.next_engagement_id(), k_start);
  f.grievances().push_back({"bbb", "aaa", gsg::WarReason::BorderHostility, 1.0});
  f.crises().push_back({k_id, "bbb", "aaa", gsg::WarReason::BorderHostility, k_start,
                        k_start + ForcesParams::k_crisis_days, 1.0});
  return w;
}

const gsg::Crisis& crisis(const gsg::WorldState& w) { return *gsg::find_crisis(w, k_id); }

const gsg::CrisisOption* option(const std::vector<gsg::CrisisOption>& all, CrisisMove move) {
  const auto it = std::find_if(all.begin(), all.end(),
                               [&](const auto& o) { return o.move == move; });
  return it == all.end() ? nullptr : &*it;
}

bool near(double a, double b, double eps = 1e-9) { return std::abs(a - b) <= eps; }

void run_days(gsg::WorldState& w, int days) {
  for (int i = 0; i < days; ++i) gsg::apply_forces_day(w);
}

} // namespace

GSG_TEST(crisis_outlook_reads_the_chance_of_war) {
  auto w = make_crisis();
  const auto o = gsg::crisis_outlook(w, crisis(w));
  GSG_EXPECT(o.reason_holds && o.can_fight && !o.deterred);
  GSG_EXPECT(o.days_left == ForcesParams::k_crisis_days);
  // Two more monthly reviews: 1.0 + 2 * 0.25, the full chance.
  GSG_EXPECT(near(o.grievance_end, 1.5));
  GSG_EXPECT(near(o.war_chance, ForcesParams::k_crisis_war_chance));
  // Its army is 10, and 2:1 over aaa's 2 is 4.
  GSG_EXPECT(near(o.defence, 0.4));
  GSG_EXPECT(gsg::crisis_against(w, "aaa") == &crisis(w));
  GSG_EXPECT(gsg::crisis_against(w, "bbb") == nullptr);
}

GSG_TEST(crisis_an_aggressor_that_cannot_fight_is_no_risk) {
  auto w = make_crisis();
  w.forces().companies().clear();
  GSG_EXPECT(gsg::crisis_outlook(w, crisis(w)).war_chance == 0.0);
  const auto all = gsg::crisis_options(w, "aaa", crisis(w));
  GSG_EXPECT(option(all, CrisisMove::CallBluff)->war_chance == 0.0);
}

GSG_TEST(crisis_each_side_gets_its_own_options) {
  auto w = make_crisis();
  const auto mine = gsg::crisis_options(w, "aaa", crisis(w));
  GSG_EXPECT(mine.size() == 4);
  for (const auto& o : mine) GSG_EXPECT(o.available && o.why_not.empty());
  const auto third = gsg::crisis_options(w, "ccc", crisis(w));
  GSG_EXPECT(third.size() == 2);
  GSG_EXPECT(option(third, CrisisMove::Mediate) && option(third, CrisisMove::Guarantee));
  GSG_EXPECT(gsg::crisis_options(w, "bbb", crisis(w)).empty());
  GSG_EXPECT(!gsg::perform_crisis_move(w, "ccc", k_id, CrisisMove::Deal).done);
  GSG_EXPECT(!gsg::perform_crisis_move(w, "aaa", 999, CrisisMove::Talks).done);
}

GSG_TEST(crisis_option_forecasts_match_what_happens) {
  for (const auto move : {CrisisMove::Talks, CrisisMove::Deal, CrisisMove::StandFirm}) {
    auto w = make_crisis();
    const double forecast = option(gsg::crisis_options(w, "aaa", crisis(w)), move)->war_chance;
    GSG_EXPECT(gsg::perform_crisis_move(w, "aaa", k_id, move).done);
    GSG_EXPECT(near(gsg::crisis_outlook(w, crisis(w)).war_chance, forecast));
  }
  for (const auto move : {CrisisMove::Mediate, CrisisMove::Guarantee}) {
    auto w = make_crisis("ccc");
    w.find_country("ccc")->army_strength = 12.0;
    const double forecast = option(gsg::crisis_options(w, "ccc", crisis(w)), move)->war_chance;
    GSG_EXPECT(forecast < gsg::crisis_outlook(w, crisis(w)).war_chance);
    GSG_EXPECT(gsg::perform_crisis_move(w, "ccc", k_id, move).done);
    GSG_EXPECT(near(gsg::crisis_outlook(w, crisis(w)).war_chance, forecast));
  }
}

GSG_TEST(crisis_talks_work_through_trust_and_take_time) {
  auto w = make_crisis();
  auto weak = make_crisis();
  weak.find_country("aaa")->inertia.institutional_trust = 0.1;
  auto stubborn = make_crisis();
  stubborn.find_country("bbb")->politics.personality =
      static_cast<std::uint8_t>(gsg::GovernmentPersonality::militarist);
  for (auto* world : {&w, &weak, &stubborn}) {
    GSG_EXPECT(gsg::perform_crisis_move(*world, "aaa", k_id, CrisisMove::Talks).done);
  }
  GSG_EXPECT(near(crisis(w).grievance, 1.0 - 0.3));
  GSG_EXPECT(near(w.forces().grievances()[0].value, crisis(w).grievance));
  GSG_EXPECT(crisis(weak).grievance > crisis(w).grievance);
  GSG_EXPECT(crisis(stubborn).grievance > crisis(w).grievance);
  GSG_EXPECT(near(w.find_country("aaa")->government.political_capital,
                  5.0 - CrisisParams::k_talks_capital));
  // One round a month.
  GSG_EXPECT(!gsg::perform_crisis_move(w, "aaa", k_id, CrisisMove::Talks).done);
  run_days(w, static_cast<int>(CrisisParams::k_talks_wait_days));
  GSG_EXPECT(gsg::perform_crisis_move(w, "aaa", k_id, CrisisMove::Talks).done);
  GSG_EXPECT(gsg::crisis_outlook(w, crisis(w)).war_chance == 0.0);
  run_days(w, 40);
  GSG_EXPECT(!w.at_war("aaa", "bbb"));
  GSG_EXPECT(gsg::find_crisis(w, k_id) == nullptr);
  GSG_EXPECT(w.forces().crisis_outcomes().size() == 1);
  const auto& o = w.forces().crisis_outcomes()[0];
  GSG_EXPECT(o.how == CrisisEnd::Talks);
  GSG_EXPECT(gsg::crisis_outcome_text(w, o) == "bbb and aaa talked it out");
  GSG_EXPECT(gsg::crisis_outcome_text(w, o, "aaa") == "You talked bbb down");
  // It leaves aaa alone for a while, though the border is still hostile.
  GSG_EXPECT(gsg::in_respite(w, "bbb", "aaa"));
  run_days(w, 90);
  GSG_EXPECT(w.forces().grievances().empty() && w.forces().crises().empty());
}

GSG_TEST(crisis_talks_need_political_capital) {
  auto w = make_crisis();
  w.find_country("aaa")->government.political_capital = 0.1;
  const auto all = gsg::crisis_options(w, "aaa", crisis(w));
  GSG_EXPECT(!option(all, CrisisMove::Talks)->available);
  GSG_EXPECT(!option(all, CrisisMove::StandFirm)->available);
  GSG_EXPECT(option(all, CrisisMove::Deal)->available);
  const auto before = w;
  GSG_EXPECT(!gsg::perform_crisis_move(w, "aaa", k_id, CrisisMove::Talks).done);
  GSG_EXPECT(w == before);
}

GSG_TEST(crisis_a_deal_costs_money_and_approval_and_brings_them_back_sooner) {
  auto w = make_crisis();
  const double gdp = w.national_gdp("aaa");
  const double treasury = w.find_country("aaa")->treasury;
  const double theirs = w.find_country("bbb")->treasury;
  GSG_EXPECT(gsg::perform_crisis_move(w, "aaa", k_id, CrisisMove::Deal).done);
  GSG_EXPECT(near(w.find_country("aaa")->treasury, treasury - 0.01 * gdp, 1e-6));
  GSG_EXPECT(w.find_country("bbb")->treasury > theirs);
  GSG_EXPECT(near(w.find_country("aaa")->approval, 0.6 - CrisisParams::k_deal_approval));
  GSG_EXPECT(!gsg::perform_crisis_move(w, "aaa", k_id, CrisisMove::Deal).done);
  run_days(w, static_cast<int>(ForcesParams::k_crisis_days) + 1);
  GSG_EXPECT(!w.forces().crisis_outcomes().empty());
  GSG_EXPECT(w.forces().crisis_outcomes()[0].how == CrisisEnd::Deal);
  GSG_EXPECT(!gsg::in_respite(w, "bbb", "aaa"));
  GSG_EXPECT(w.forces().grievances().size() == 1);
  GSG_EXPECT(w.forces().grievances()[0].value >= CrisisParams::k_deal_memory);
}

GSG_TEST(crisis_a_small_country_cannot_buy_off_a_giant) {
  auto even = make_crisis();
  auto giant = make_crisis();
  for (auto& r : giant.regions()) {
    if (r.country == "bbb") r.gdp *= 100.0;
  }
  GSG_EXPECT(gsg::perform_crisis_move(even, "aaa", k_id, CrisisMove::Deal).done);
  GSG_EXPECT(gsg::perform_crisis_move(giant, "aaa", k_id, CrisisMove::Deal).done);
  GSG_EXPECT(crisis(giant).deal_relief < 0.5 * crisis(even).deal_relief);
}

GSG_TEST(crisis_standing_firm_deters_only_with_the_army_to_back_it) {
  auto weak = make_crisis();
  GSG_EXPECT(gsg::perform_crisis_move(weak, "aaa", k_id, CrisisMove::StandFirm).done);
  GSG_EXPECT(crisis(weak).grievance > 1.0);
  GSG_EXPECT(gsg::crisis_outlook(weak, crisis(weak)).war_chance > ForcesParams::k_crisis_war_chance);

  auto strong = make_crisis();
  strong.find_country("aaa")->army_strength = 4.0;  // 8 of 10 before, 12 after
  GSG_EXPECT(!gsg::crisis_outlook(strong, crisis(strong)).deterred);
  GSG_EXPECT(gsg::perform_crisis_move(strong, "aaa", k_id, CrisisMove::StandFirm).done);
  const auto o = gsg::crisis_outlook(strong, crisis(strong));
  GSG_EXPECT(o.deterred && o.defence > 1.0 && o.war_chance == 0.0);
  run_days(strong, static_cast<int>(ForcesParams::k_crisis_days) + 1);
  GSG_EXPECT(!strong.at_war("aaa", "bbb"));
  GSG_EXPECT(strong.forces().crisis_outcomes()[0].how == CrisisEnd::Deterred);
}

GSG_TEST(crisis_calling_a_bluff_settles_it_today) {
  int wars = 0;
  int days = 0;
  double chance = 0.0;
  for (std::uint64_t d = 0; d < 60; ++d) {
    auto w = make_crisis();
    auto& f = w.forces();
    f.set_counters(f.next_company_id(), f.next_engagement_id(), k_start + d);
    chance = option(gsg::crisis_options(w, "aaa", crisis(w)), CrisisMove::CallBluff)->war_chance;
    GSG_EXPECT(gsg::perform_crisis_move(w, "aaa", k_id, CrisisMove::CallBluff).done);
    GSG_EXPECT(gsg::find_crisis(w, k_id) == nullptr);
    const bool war = w.at_war("aaa", "bbb");
    GSG_EXPECT(w.forces().crisis_outcomes()[0].how ==
               (war ? CrisisEnd::War : CrisisEnd::BluffCalled));
    GSG_EXPECT(gsg::in_respite(w, "bbb", "aaa") == !war);
    if (war) {
      GSG_EXPECT(w.forces().war_declarations().size() == 1);
      GSG_EXPECT(w.forces().war_goals()[0].aggressor == "bbb");
    } else {
      GSG_EXPECT(w.find_country("aaa")->approval > 0.6);
    }
    wars += war ? 1 : 0;
    ++days;
  }
  // 2.5 times what it needs: worse odds than waiting, and it happens about
  // that often.
  GSG_EXPECT(chance > ForcesParams::k_crisis_war_chance && chance < 1.0);
  GSG_EXPECT(std::abs(static_cast<double>(wars) / days - chance) < 0.2);
}

GSG_TEST(crisis_a_bluff_without_risk_impresses_nobody) {
  auto w = make_crisis();
  w.find_country("bbb")->army_strength = 0.0;
  GSG_EXPECT(option(gsg::crisis_options(w, "aaa", crisis(w)), CrisisMove::CallBluff)->war_chance ==
             0.0);
  const double before = w.find_country("aaa")->approval;
  GSG_EXPECT(gsg::perform_crisis_move(w, "aaa", k_id, CrisisMove::CallBluff).done);
  GSG_EXPECT(w.find_country("aaa")->approval == before);
}

GSG_TEST(crisis_backing_a_country_deters_or_brings_you_into_its_war) {
  auto w = make_crisis("ccc");
  w.find_country("ccc")->army_strength = 12.0;
  const double before = w.relation_between("aaa", "ccc");
  GSG_EXPECT(gsg::perform_crisis_move(w, "ccc", k_id, CrisisMove::Guarantee).done);
  GSG_EXPECT(w.relation_between("aaa", "ccc") > before);
  GSG_EXPECT(!gsg::perform_crisis_move(w, "ccc", k_id, CrisisMove::Guarantee).done);
  run_days(w, static_cast<int>(ForcesParams::k_crisis_days) + 1);
  GSG_EXPECT(w.forces().crisis_outcomes()[0].how == CrisisEnd::Deterred);
  GSG_EXPECT(w.forces().crisis_outcomes()[0].guarantor == "ccc");
  GSG_EXPECT(!w.at_war("bbb", "ccc"));

  // Too weak to scare anyone: the war comes, and the promise holds.
  auto lost = make_crisis("ccc");
  GSG_EXPECT(gsg::perform_crisis_move(lost, "ccc", k_id, CrisisMove::Guarantee).done);
  GSG_EXPECT(gsg::ai_declare_war(
      lost, {lost.forces().day(), "bbb", "aaa", gsg::WarReason::BorderHostility}));
  run_days(lost, 1);
  GSG_EXPECT(lost.at_war("bbb", "aaa"));
  GSG_EXPECT(lost.at_war("ccc", "bbb"));
  GSG_EXPECT(lost.forces().crises().empty());
}

GSG_TEST(crisis_the_target_can_strike_first) {
  auto w = make_crisis();
  w.forces().crises()[0].guarantor = "ccc";
  GSG_EXPECT(gsg::declare_war(w, "aaa", "bbb"));
  run_days(w, 1);
  GSG_EXPECT(w.forces().crises().empty());
  const auto& o = w.forces().crisis_outcomes()[0];
  GSG_EXPECT(o.how == CrisisEnd::TargetStruck);
  GSG_EXPECT(gsg::crisis_outcome_text(w, o, "aaa") == "You attacked bbb first");
  // The promise was to defend.
  GSG_EXPECT(!w.at_war("ccc", "bbb"));
}

GSG_TEST(crisis_left_alone_ends_in_war_or_passes) {
  auto w = make_crisis();
  run_days(w, static_cast<int>(ForcesParams::k_crisis_days));
  GSG_EXPECT(gsg::find_crisis(w, k_id) == nullptr);
  GSG_EXPECT(w.forces().crisis_outcomes().size() == 1);
  const auto& o = w.forces().crisis_outcomes()[0];
  GSG_EXPECT(o.how == (w.at_war("aaa", "bbb") ? CrisisEnd::War : CrisisEnd::Passed));
  // Nobody answered it, so it buys no quiet.
  GSG_EXPECT(o.respite_until == 0);
}

GSG_TEST(crisis_answers_survive_a_save) {
  gsg::Simulation sim{};
  sim.world() = make_crisis();
  GSG_EXPECT(gsg::perform_crisis_move(sim.world(), "aaa", k_id, CrisisMove::Talks).done);
  GSG_EXPECT(gsg::perform_crisis_move(sim.world(), "aaa", k_id, CrisisMove::Deal).done);
  GSG_EXPECT(gsg::perform_crisis_move(sim.world(), "aaa", k_id, CrisisMove::StandFirm).done);
  sim.world().forces().crises()[0].guarantor = "ccc";
  sim.world().forces().crisis_outcomes().push_back(
      {390, "bbb", "ccc", gsg::WarReason::Opportunism, CrisisEnd::BluffCalled, 755, ""});
  gsg::Simulation loaded{};
  gsg::deserialize_simulation(loaded, gsg::serialize_simulation(sim));
  GSG_EXPECT(loaded.world().forces() == sim.world().forces());
  GSG_EXPECT(crisis(loaded.world()) == crisis(sim.world()));
  GSG_EXPECT(loaded.world().forces().crisis_outcomes() == sim.world().forces().crisis_outcomes());
}

GSG_TEST(ai_countries_answer_a_threat_by_their_character) {
  using gsg::GovernmentPersonality;
  const auto answer = [](GovernmentPersonality p, double army) {
    auto w = make_crisis("ccc");
    auto* a = w.find_country("aaa");
    a->politics.personality = static_cast<std::uint8_t>(p);
    a->army_strength = army;
    return gsg::ai_crisis_answer(w, *a, crisis(w));
  };
  // Far outgunned, mobilising only provokes them: most talk.
  GSG_EXPECT(answer(GovernmentPersonality::austerity, 2.0) == CrisisMove::Talks);
  // One that mobilising saves (4 * 1.5 * 2 against 10) stands firm.
  GSG_EXPECT(answer(GovernmentPersonality::militarist, 4.0) == CrisisMove::StandFirm);
  GSG_EXPECT(answer(GovernmentPersonality::populist, 4.0) == CrisisMove::StandFirm);
  // Already deterred: nothing to answer.
  GSG_EXPECT(!answer(GovernmentPersonality::growth, 6.0));
}

GSG_TEST(ai_country_answers_once_and_pays_for_it) {
  auto w = make_crisis("ccc");
  w.find_country("aaa")->politics.personality =
      static_cast<std::uint8_t>(gsg::GovernmentPersonality::austerity);
  const double before = gsg::crisis_outlook(w, crisis(w)).war_chance;
  const double capital = w.find_country("aaa")->government.political_capital;
  gsg::ai_answer_crises(w, "aaa");
  GSG_EXPECT(crisis(w).talks_relief > 0.0);
  GSG_EXPECT(gsg::crisis_outlook(w, crisis(w)).war_chance < before);
  GSG_EXPECT(near(w.find_country("aaa")->government.political_capital,
                  capital - CrisisParams::k_talks_capital));
  const auto answered = crisis(w);
  gsg::ai_answer_crises(w, "aaa");
  GSG_EXPECT(crisis(w) == answered);

  // No political capital and no money: nothing it can do.
  auto poor = make_crisis("ccc");
  poor.find_country("aaa")->government.political_capital = 0.0;
  poor.find_country("aaa")->treasury = 0.0;
  GSG_EXPECT(!gsg::ai_crisis_answer(poor, *poor.find_country("aaa"), crisis(poor)));
}

GSG_TEST(ai_ally_backs_the_player_only_when_that_stops_the_attack) {
  auto w = make_crisis("aaa");
  GSG_EXPECT(!gsg::ai_crisis_answer(w, *w.find_country("ccc"), crisis(w))); // no ally
  (void)w.set_alliance("aaa", "ccc", true);
  // Half of 2 counts already; the promise adds another half: 2 + 1 + 1 of 5.
  GSG_EXPECT(!gsg::crisis_outlook(w, crisis(w)).deterred);
  GSG_EXPECT(!gsg::ai_crisis_answer(w, *w.find_country("ccc"), crisis(w)));
  // An army of 3.2: 2 + 1.6 falls short of 5, and 2 + 1.6 + 1.6 holds.
  w.find_country("ccc")->army_strength = 3.2;
  GSG_EXPECT(!gsg::crisis_outlook(w, crisis(w)).deterred);
  GSG_EXPECT(gsg::ai_crisis_answer(w, *w.find_country("ccc"), crisis(w)) ==
             CrisisMove::Guarantee);
  gsg::ai_answer_crises(w, "ccc");
  GSG_EXPECT(crisis(w).guarantor == "ccc" && gsg::crisis_outlook(w, crisis(w)).deterred);
}
