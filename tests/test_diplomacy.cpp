#include "gsg/sim/assessment.hpp"
#include "gsg/sim/diplomacy.hpp"
#include "gsg/sim/forces.hpp"
#include "gsg/sim/inertia.hpp"
#include "gsg/sim/save.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/sim/world_state.hpp"
#include "test_harness.hpp"

#include <algorithm>
#include <cmath>
#include <string>

namespace {

using gsg::DiploAction;

constexpr double k_pop = 1'000'000.0;
// Daily use per region: pop * 0.0001 = 100 units.
constexpr double k_daily_use = k_pop * gsg::EconomyParams::k_food_consumption_per_population;

gsg::WorldState make_world(double a_days = 90.0, double b_days = 90.0) {
  gsg::WorldState world;
  auto country = [](const char* id, const char* name) {
    gsg::CountryState c;
    c.id = id;
    c.name = name;
    c.iso2 = std::string(id).substr(0, 2);
    c.capital_region = std::string(id) + "_cap";
    c.army_strength = 0.0;
    c.treasury = 1000.0;
    return c;
  };
  auto region = [](const char* id, const char* owner, double days) {
    gsg::RegionState r;
    r.id = id;
    r.country = owner;
    r.name = id;
    r.population = k_pop;
    r.gdp = 1000.0;
    r.food = k_daily_use * days;
    r.energy = k_daily_use * days;
    r.materials = k_daily_use * days;
    return r;
  };
  world.set_countries({country("aaa", "Alpha"), country("bbb", "Beta"), country("ccc", "Gamma")});
  world.set_regions({region("aaa_cap", "aaa", a_days), region("bbb_cap", "bbb", b_days),
                     region("ccc_cap", "ccc", 90.0)});
  (void)world.set_player_country("aaa");
  return world;
}

// Seed the inertia stocks so the AI's monthly assessment runs for everyone.
void seed_all(gsg::WorldState& world) {
  for (auto& c : world.countries()) {
    auto& n = c.inertia;
    n.seeded = true;
    n.mass = 0.5;
    n.industrial_depth = 0.3;
    n.institutional_trust = 0.5;
    n.doctrine = 0.3;
    n.anchor = {0.3, 0.5, 0.3};
    n.gravity_slow = gsg::national_gravity(n);
    n.gravity_start = n.gravity_slow;
  }
}

// Days of relations with the AI's reassessment every 30 days.
void run_days(gsg::WorldState& world, int days) {
  const auto neighbours = gsg::land_neighbours(world);
  for (int d = 1; d <= days; ++d) {
    world.apply_relations_day();
    if (d % 30 == 0) world.apply_ai_assessment(neighbours);
  }
}

const gsg::DiploOption* find(const std::vector<gsg::DiploOption>& opts, DiploAction a) {
  const auto it = std::find_if(opts.begin(), opts.end(),
                               [&](const gsg::DiploOption& o) { return o.action == a; });
  return it == opts.end() ? nullptr : &*it;
}

}  // namespace

GSG_TEST(diplomacy_options_empty_for_self_or_unknown) {
  const auto world = make_world();
  GSG_EXPECT(gsg::diplomacy_options(world, "aaa", "aaa").empty());
  GSG_EXPECT(gsg::diplomacy_options(world, "aaa", "zzz").empty());
}

GSG_TEST(diplomacy_options_list_every_group_with_reasons) {
  const auto world = make_world();
  const auto opts = gsg::diplomacy_options(world, "aaa", "bbb");
  GSG_EXPECT(find(opts, DiploAction::ImproveRelations) != nullptr);
  GSG_EXPECT(find(opts, DiploAction::ProposeTradePact) != nullptr);
  GSG_EXPECT(find(opts, DiploAction::ProposeTradePact)->available);
  GSG_EXPECT(find(opts, DiploAction::SendAid)->available);
  GSG_EXPECT(find(opts, DiploAction::ImposeSanctions) != nullptr);
  GSG_EXPECT(find(opts, DiploAction::DeclareWar) != nullptr);
  // Not applicable in this state: left out.
  GSG_EXPECT(find(opts, DiploAction::LiftSanctions) == nullptr);
  GSG_EXPECT(find(opts, DiploAction::MakePeace) == nullptr);
  GSG_EXPECT(find(opts, DiploAction::CancelTradePact) == nullptr);
  // Alliance needs friendly relations: listed, refused, with the reason.
  const auto* ally = find(opts, DiploAction::ProposeAlliance);
  GSG_EXPECT(ally != nullptr && !ally->available);
  GSG_EXPECT(ally->detail.find("need") != std::string::npos);
  for (const auto& o : opts) {
    GSG_EXPECT(!o.label.empty());
    GSG_EXPECT(!o.detail.empty());
  }
}

GSG_TEST(trade_pact_builds_relations_and_pays_both) {
  auto world = make_world();
  const auto r = gsg::perform_diplomacy(world, "aaa", "bbb", DiploAction::ProposeTradePact);
  GSG_EXPECT(r.done);
  GSG_EXPECT(world.trade_pact("aaa", "bbb"));
  GSG_EXPECT(world.trade_pact("bbb", "aaa"));
  GSG_EXPECT(!world.trade_pact("aaa", "ccc"));

  const double t_a = world.countries()[0].treasury;
  const double t_b = world.countries()[1].treasury;
  const double t_c = world.countries()[2].treasury;
  for (int d = 0; d < 100; ++d) {
    world.apply_relations_day();
    world.apply_international_trade_day();
  }
  // Relation climbed (no stances, so without the pact it would stay at 0).
  GSG_EXPECT(world.relation_between("aaa", "bbb") > 0.09);
  GSG_EXPECT(world.relation_between("aaa", "ccc") == 0.0);
  // Both partners earned the same income; the outsider earned nothing.
  const double expected = 100.0 * gsg::EconomyParams::k_pact_income_rate * 1000.0 /
                          gsg::MacroParams::k_days_per_year;
  GSG_EXPECT(std::fabs((world.countries()[0].treasury - t_a) - expected) < 1e-9);
  GSG_EXPECT(std::fabs((world.countries()[1].treasury - t_b) - expected) < 1e-9);
  GSG_EXPECT(world.countries()[2].treasury == t_c);
  GSG_EXPECT(world.countries()[0].trade_pact_count == 1);
}

GSG_TEST(trade_pact_lifts_the_relation_target) {
  auto world = make_world();
  GSG_EXPECT(world.set_trade_pact("aaa", "bbb", true));
  for (int d = 0; d < 300; ++d) world.apply_relations_day();
  // No stances: the agreement alone holds relations at the lift.
  GSG_EXPECT(std::fabs(world.relation_between("aaa", "bbb") -
                       gsg::EconomyParams::k_pact_relation_lift) < 1e-9);
  // Working on relations as well reaches the agreement's ceiling.
  GSG_EXPECT(world.set_stance("aaa", "bbb", 1.0));
  for (int d = 0; d < 300; ++d) world.apply_relations_day();
  GSG_EXPECT(std::fabs(world.relation_between("aaa", "bbb") -
                       gsg::EconomyParams::k_pact_relation_target) < 1e-9);
  GSG_EXPECT(gsg::pact_relation_target(0.9) == 0.9);
  GSG_EXPECT(std::fabs(gsg::pact_relation_target(-0.2) - 0.1) < 1e-12);
}

GSG_TEST(trade_pact_refused_when_cold_and_ended_by_war_or_sanctions) {
  auto world = make_world();
  (void)world.set_relation("aaa", "bbb", -0.3);
  const auto opts = gsg::diplomacy_options(world, "aaa", "bbb");
  GSG_EXPECT(!find(opts, DiploAction::ProposeTradePact)->available);
  const auto r = gsg::perform_diplomacy(world, "aaa", "bbb", DiploAction::ProposeTradePact);
  GSG_EXPECT(!r.done);
  GSG_EXPECT(r.message.find("refuse") != std::string::npos);
  GSG_EXPECT(!world.trade_pact("aaa", "bbb"));

  (void)world.set_relation("aaa", "bbb", 0.0);
  GSG_EXPECT(gsg::perform_diplomacy(world, "aaa", "bbb", DiploAction::ProposeTradePact).done);
  GSG_EXPECT(world.set_sanction("bbb", "aaa", true));
  GSG_EXPECT(!world.trade_pact("aaa", "bbb"));
  GSG_EXPECT(!world.set_trade_pact("aaa", "bbb", true));

  (void)world.set_sanction("bbb", "aaa", false);
  GSG_EXPECT(world.set_trade_pact("aaa", "bbb", true));
  GSG_EXPECT(world.set_war("aaa", "bbb", true));
  GSG_EXPECT(!world.trade_pact("aaa", "bbb"));
}

GSG_TEST(cancel_trade_pact_costs_relation) {
  auto world = make_world();
  GSG_EXPECT(world.set_trade_pact("aaa", "bbb", true));
  (void)world.set_relation("aaa", "bbb", 0.3);
  const auto r = gsg::perform_diplomacy(world, "aaa", "bbb", DiploAction::CancelTradePact);
  GSG_EXPECT(r.done);
  GSG_EXPECT(!world.trade_pact("aaa", "bbb"));
  GSG_EXPECT(std::fabs(world.relation_between("aaa", "bbb") -
                       (0.3 - gsg::EconomyParams::k_pact_cancel_penalty)) < 1e-12);
}

GSG_TEST(sell_food_moves_stock_money_and_relation) {
  auto world = make_world(/*a_days=*/90.0, /*b_days=*/40.0);
  const auto deal = gsg::plan_resource_deal(world, "aaa", "bbb", gsg::DealGood::Food);
  // Buyer room is 60 - 40 = 20 days; seller spare 30 days; cap 30 days.
  GSG_EXPECT(std::fabs(deal.quantity - 20.0 * k_daily_use) < 1e-6);
  // 20 days of a year's 4% of GDP 1000, relation 0, no pact.
  const double expected_price = 20.0 / 365.0 * 0.04 * 1000.0;
  GSG_EXPECT(std::fabs(deal.price - expected_price) < 1e-9);

  const double food_a = world.regions()[0].food;
  const double food_b = world.regions()[1].food;
  const auto r = gsg::perform_diplomacy(world, "aaa", "bbb", DiploAction::SellFood);
  GSG_EXPECT(r.done);
  GSG_EXPECT(std::fabs(world.regions()[0].food - (food_a - deal.quantity)) < 1e-6);
  GSG_EXPECT(std::fabs(world.regions()[1].food - (food_b + deal.quantity)) < 1e-6);
  GSG_EXPECT(std::fabs(world.countries()[0].treasury - (1000.0 + expected_price)) < 1e-9);
  GSG_EXPECT(std::fabs(world.countries()[1].treasury - (1000.0 - expected_price)) < 1e-9);
  GSG_EXPECT(std::fabs(world.relation_between("aaa", "bbb") -
                       gsg::DiplomacyParams::k_deal_relation_bonus) < 1e-12);

  // Buyer is now full: the next sale is listed but refused, with a reason.
  const auto opts = gsg::diplomacy_options(world, "aaa", "bbb");
  const auto* sell = find(opts, DiploAction::SellFood);
  GSG_EXPECT(sell != nullptr && !sell->available);
  GSG_EXPECT(sell->detail.find("full") != std::string::npos);
  GSG_EXPECT(!gsg::perform_diplomacy(world, "aaa", "bbb", DiploAction::SellFood).done);
}

GSG_TEST(goods_sent_back_and_forth_win_nobody_over) {
  // A country with nothing left is grateful for the first shipment.
  auto world = make_world(/*a_days=*/120.0, /*b_days=*/0.0);
  world.countries()[0].treasury = 1.0e6;
  world.countries()[1].treasury = 1.0e6;
  GSG_EXPECT(gsg::perform_diplomacy(world, "aaa", "bbb", DiploAction::SellFood).done);
  GSG_EXPECT(std::fabs(world.relation_between("aaa", "bbb") -
                       gsg::DiplomacyParams::k_deal_relation_bonus) < 1e-12);
  // With stores that hold more than a seller keeps, goods can go round and round.
  const double target = gsg::DiplomacyParams::k_deal_buyer_target_days;
  gsg::DiplomacyParams::k_deal_buyer_target_days = 120.0;
  // Two well stocked ones can trade the same goods all day and stay strangers,
  // and neither makes money on it.
  world = make_world(/*a_days=*/110.0, /*b_days=*/70.0);
  const double before = world.countries()[0].treasury;
  int deals = 0;
  for (int i = 0; i < 20; ++i) {
    deals += gsg::perform_diplomacy(world, "aaa", "bbb", DiploAction::SellFood).done;
    deals += gsg::perform_diplomacy(world, "aaa", "bbb", DiploAction::BuyFood).done;
  }
  gsg::DiplomacyParams::k_deal_buyer_target_days = target;
  GSG_EXPECT(deals == 40);
  GSG_EXPECT(world.relation_between("aaa", "bbb") == 0.0);
  GSG_EXPECT(std::fabs(world.countries()[0].treasury - before) < 1e-6);
}

GSG_TEST(trade_agreements_with_everyone_do_not_add_up) {
  gsg::WorldState world;
  std::vector<gsg::CountryState> countries;
  std::vector<gsg::RegionState> regions;
  for (int i = 0; i < 40; ++i) {
    gsg::CountryState c;
    c.id = "c" + std::to_string(i);
    c.capital_region = c.id + "_cap";
    gsg::RegionState r;
    r.id = c.capital_region;
    r.country = c.id;
    r.population = k_pop;
    r.gdp = 1000.0;
    countries.push_back(c);
    regions.push_back(r);
  }
  world.set_countries(countries);
  world.set_regions(regions);
  const double first = world.trade_pact_yearly_income("c0", "c1");
  GSG_EXPECT(std::fabs(first - gsg::EconomyParams::k_pact_income_rate * 1000.0) < 1e-9);
  double total = 0.0;
  for (int i = 1; i < 40; ++i) {
    const std::string id = "c" + std::to_string(i);
    const double adds = world.trade_pact_yearly_income("c0", id);
    GSG_EXPECT(world.set_trade_pact("c0", id, true));
    // Ending it loses what signing it added.
    GSG_EXPECT(std::fabs(world.trade_pact_yearly_income("c0", id) - adds) < 1e-9);
    total += adds;
  }
  GSG_EXPECT(total < first / (1.0 - gsg::EconomyParams::k_pact_next_share) + 1e-9);
  world.apply_international_trade_day();
  GSG_EXPECT(world.countries()[0].trade_pact_count == 39);
  GSG_EXPECT(std::fabs(world.countries()[0].last_pact_income * gsg::MacroParams::k_days_per_year -
                       total) < 1e-9);
}

GSG_TEST(diplomats_can_only_court_a_few_countries) {
  auto world = make_world();
  const double base = gsg::DiplomacyParams::k_outreach_base;
  gsg::DiplomacyParams::k_outreach_base = 1.0;
  GSG_EXPECT(gsg::max_outreach(world, "aaa") == 1);
  GSG_EXPECT(gsg::perform_diplomacy(world, "aaa", "bbb", DiploAction::ImproveRelations).done);
  const auto r = gsg::perform_diplomacy(world, "aaa", "ccc", DiploAction::ImproveRelations);
  GSG_EXPECT(!r.done && r.message.find("diplomats") != std::string::npos);
  // An ally needs no more courting, which frees them for the next one.
  GSG_EXPECT(gsg::form_alliance(world, "aaa", "bbb"));
  GSG_EXPECT(gsg::running_outreach(world, "aaa") == 0);
  GSG_EXPECT(gsg::perform_diplomacy(world, "aaa", "ccc", DiploAction::ImproveRelations).done);
  gsg::DiplomacyParams::k_outreach_base = base;
}

GSG_TEST(buy_refused_without_treasury_or_spare_stock) {
  auto world = make_world(/*a_days=*/50.0, /*b_days=*/50.0);
  // Seller keeps 60 days: nothing spare.
  auto opts = gsg::diplomacy_options(world, "aaa", "bbb");
  GSG_EXPECT(!find(opts, DiploAction::BuyFood)->available);
  GSG_EXPECT(!find(opts, DiploAction::SellFood)->available);

  world = make_world(/*a_days=*/50.0, /*b_days=*/100.0);
  world.countries()[0].treasury = 0.0;
  opts = gsg::diplomacy_options(world, "aaa", "bbb");
  const auto* buy = find(opts, DiploAction::BuyEnergy);
  GSG_EXPECT(buy != nullptr && !buy->available);
  GSG_EXPECT(buy->detail.find("Treasury") != std::string::npos);
  world.countries()[0].treasury = 1000.0;
  GSG_EXPECT(gsg::perform_diplomacy(world, "aaa", "bbb", DiploAction::BuyEnergy).done);
  GSG_EXPECT(world.regions()[0].energy > 50.0 * k_daily_use);
}

GSG_TEST(pact_discount_lowers_deal_price) {
  auto world = make_world(90.0, 40.0);
  const double plain = gsg::plan_resource_deal(world, "aaa", "bbb", gsg::DealGood::Food).price;
  GSG_EXPECT(world.set_trade_pact("aaa", "bbb", true));
  const double partner = gsg::plan_resource_deal(world, "aaa", "bbb", gsg::DealGood::Food).price;
  GSG_EXPECT(partner < plain);
}

GSG_TEST(alliance_needs_friendly_relations_and_survives_the_day) {
  auto world = make_world();
  auto r = gsg::perform_diplomacy(world, "aaa", "bbb", DiploAction::ProposeAlliance);
  GSG_EXPECT(!r.done);
  GSG_EXPECT(!world.allied("aaa", "bbb"));

  (void)world.set_relation("aaa", "bbb", 0.55);
  r = gsg::perform_diplomacy(world, "aaa", "bbb", DiploAction::ProposeAlliance);
  GSG_EXPECT(r.done);
  world.apply_relations_day();
  GSG_EXPECT(world.allied("aaa", "bbb"));

  r = gsg::perform_diplomacy(world, "aaa", "bbb", DiploAction::LeaveAlliance);
  GSG_EXPECT(r.done);
  world.apply_relations_day();
  GSG_EXPECT(!world.allied("aaa", "bbb"));
}

GSG_TEST(stance_actions_and_hostile_toggles) {
  auto world = make_world();
  GSG_EXPECT(gsg::perform_diplomacy(world, "aaa", "bbb", DiploAction::ImproveRelations).done);
  GSG_EXPECT(world.stance_toward("aaa", "bbb") == 1.0);
  auto opts = gsg::diplomacy_options(world, "aaa", "bbb");
  GSG_EXPECT(find(opts, DiploAction::ImproveRelations) == nullptr);
  GSG_EXPECT(find(opts, DiploAction::StopImproving) != nullptr);

  GSG_EXPECT(gsg::perform_diplomacy(world, "aaa", "bbb", DiploAction::ImposeSanctions).done);
  GSG_EXPECT(world.sanctioning("aaa", "bbb"));
  opts = gsg::diplomacy_options(world, "aaa", "bbb");
  GSG_EXPECT(find(opts, DiploAction::LiftSanctions) != nullptr);
  GSG_EXPECT(!find(opts, DiploAction::ProposeTradePact)->available);
  GSG_EXPECT(!find(opts, DiploAction::SellFood)->available);

  GSG_EXPECT(gsg::perform_diplomacy(world, "aaa", "bbb", DiploAction::DeclareWar).done);
  opts = gsg::diplomacy_options(world, "aaa", "bbb");
  GSG_EXPECT(find(opts, DiploAction::MakePeace) != nullptr);
  GSG_EXPECT(!find(opts, DiploAction::ProposeAlliance)->available);
  GSG_EXPECT(find(opts, DiploAction::ProposeAlliance)->detail == "At war");
  // A stale menu cannot break the rules.
  GSG_EXPECT(!gsg::perform_diplomacy(world, "aaa", "bbb", DiploAction::ProposeTradePact).done);
  // Just attacked, they fight on; once exhausted they take the offer.
  GSG_EXPECT(!find(opts, DiploAction::MakePeace)->available);
  GSG_EXPECT(!gsg::perform_diplomacy(world, "aaa", "bbb", DiploAction::MakePeace).done);
  GSG_EXPECT(world.at_war("aaa", "bbb"));
  world.find_country("bbb")->inertia.war_exhaustion = gsg::ForcesParams::k_peace_exhaustion;
  GSG_EXPECT(gsg::perform_diplomacy(world, "aaa", "bbb", DiploAction::MakePeace).done);
  GSG_EXPECT(!world.at_war("aaa", "bbb"));
}

GSG_TEST(relation_summary_names_state) {
  auto world = make_world();
  (void)world.set_trade_pact("aaa", "bbb", true);
  const auto s = gsg::relation_summary(world, "aaa", "bbb");
  GSG_EXPECT(s.find("Relations +0.00") != std::string::npos);
  GSG_EXPECT(s.find("Trade agreement") != std::string::npos);
}

GSG_TEST(trade_pacts_save_load_round_trip) {
  auto world = make_world();
  GSG_EXPECT(world.set_trade_pact("aaa", "ccc", true));
  gsg::Simulation original{};
  {
    gsg::GameClock clock{gsg::CalendarDate{2026, 1, 1}};
    gsg::DeterministicRng rng{0xBEEFULL};
    original.replace_state(std::move(clock), std::move(rng), std::move(world));
  }
  const auto text = gsg::serialize_simulation(original);
  GSG_EXPECT(text.find("trade_pact_count=1") != std::string::npos);
  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, text);
  GSG_EXPECT(restored.world().trade_pact("aaa", "ccc"));
  GSG_EXPECT(!restored.world().trade_pact("aaa", "bbb"));
  GSG_EXPECT(restored.world() == original.world());

  // A save without the block (made before trade agreements) loads with none.
  std::string old = text;
  const auto pos = old.find("trade_pact_count=1");
  old.erase(pos, std::string("trade_pact_count=1\n").size());
  gsg::Simulation older{};
  gsg::deserialize_simulation(older, old);
  GSG_EXPECT(!older.world().trade_pact("aaa", "ccc"));
}

GSG_TEST(money_crossing_borders_keeps_its_dollar_value) {
  auto world = make_world(90.0, 100.0);
  // Same game GDP (1000) but Alpha is a $4,000 economy and Beta a $1,000 one:
  // one Alpha unit is worth four Beta units.
  world.countries()[0].usd_per_unit = 4.0;
  world.countries()[1].usd_per_unit = 1.0;
  GSG_EXPECT(std::fabs(world.usd_per_gdp_unit("aaa") - 4.0) < 1e-12);
  GSG_EXPECT(std::fabs(world.convert_treasury("aaa", "bbb", 10.0) - 40.0) < 1e-12);
  GSG_EXPECT(world.convert_treasury("aaa", "ccc", 10.0) == 10.0);  // no rate: raw

  // Aid: 10 Alpha units arrive as 40 Beta units.
  GSG_EXPECT(world.send_aid("aaa", "bbb", 10.0));
  GSG_EXPECT(std::fabs(world.countries()[0].treasury - 990.0) < 1e-9);
  GSG_EXPECT(std::fabs(world.countries()[1].treasury - 1040.0) < 1e-9);

  // Sale: Beta pays in its units, Alpha receives a quarter as many of its own.
  const auto deal = gsg::plan_resource_deal(world, "aaa", "bbb", gsg::DealGood::Food);
  GSG_EXPECT(std::fabs(deal.proceeds - deal.price / 4.0) < 1e-12);

  // Agreement income: the smaller economy is Beta ($1,000). Beta earns the
  // rate on its own GDP; Alpha earns the same dollars, a quarter in its units.
  const double rate = gsg::EconomyParams::k_pact_income_rate;
  GSG_EXPECT(std::fabs(world.trade_pact_yearly_income("bbb", "aaa") - rate * 1000.0) < 1e-9);
  GSG_EXPECT(std::fabs(world.trade_pact_yearly_income("aaa", "bbb") - rate * 250.0) < 1e-9);
}

GSG_TEST(dollar_rate_is_fixed_and_inherited) {
  auto world = make_world();
  // Losing GDP later does not change what a unit of money is worth abroad.
  world.countries()[0].usd_per_unit = 2.0;
  world.regions()[0].gdp = 100.0;
  GSG_EXPECT(world.usd_per_gdp_unit("aaa") == 2.0);
  gsg::Simulation original{};
  {
    gsg::GameClock clock{gsg::CalendarDate{2026, 1, 1}};
    gsg::DeterministicRng rng{0xBEEFULL};
    original.replace_state(std::move(clock), std::move(rng), std::move(world));
  }
  const auto text = gsg::serialize_simulation(original);
  gsg::Simulation restored{};
  gsg::deserialize_simulation(restored, text);
  GSG_EXPECT(restored.world().usd_per_gdp_unit("aaa") == 2.0);
}

GSG_TEST(trade_pact_survives_the_ai_monthly_reassessment) {
  auto world = make_world();
  seed_all(world);
  GSG_EXPECT(gsg::perform_diplomacy(world, "aaa", "bbb", DiploAction::ProposeTradePact).done);
  run_days(world, 150);
  // The partner's own stance now carries the agreement, so the relation keeps
  // climbing instead of being pulled back to zero each month.
  GSG_EXPECT(std::fabs(world.stance_toward("bbb", "aaa") -
                       gsg::AssessmentParams::k_trade_pact) < 1e-12);
  GSG_EXPECT(gsg::assess_pair(world, "bbb", "aaa").reason == gsg::StanceReason::Trade);
  // Target: mean stance 0.1 lifted by 0.3.
  GSG_EXPECT(world.relation_between("aaa", "bbb") > 0.25);
  GSG_EXPECT(world.relation_between("aaa", "ccc") == 0.0);
  GSG_EXPECT(world.stance_toward("ccc", "aaa") == 0.0);
}

GSG_TEST(player_alliance_survives_the_ai_monthly_reassessment) {
  auto world = make_world();
  seed_all(world);
  (void)world.set_relation("aaa", "bbb", 0.55);
  GSG_EXPECT(gsg::perform_diplomacy(world, "aaa", "bbb", DiploAction::ProposeAlliance).done);
  run_days(world, 150);
  GSG_EXPECT(world.allied("aaa", "bbb"));
  GSG_EXPECT(world.stance_toward("bbb", "aaa") >=
             gsg::EconomyParams::k_relation_friendly_threshold);
}

GSG_TEST(ai_that_distrusts_the_player_refuses_and_leaves_alliance) {
  auto world = make_world();
  seed_all(world);
  (void)world.set_relation("aaa", "bbb", 0.55);
  // The player's institutions lost trust since the start: the AI reads it as
  // a reason to keep away.
  world.find_country("aaa")->inertia.institutional_trust = 0.3;
  GSG_EXPECT(gsg::assess_pair(world, "bbb", "aaa").stance < 0.0);
  const auto opts = gsg::diplomacy_options(world, "aaa", "bbb");
  const auto* ally = find(opts, DiploAction::ProposeAlliance);
  GSG_EXPECT(ally != nullptr && !ally->available);
  GSG_EXPECT(ally->detail.find("distrust") != std::string::npos);

  // An existing alliance lapses once the AI's reading turns negative.
  world.find_country("aaa")->inertia.institutional_trust = 0.5;
  GSG_EXPECT(gsg::perform_diplomacy(world, "aaa", "bbb", DiploAction::ProposeAlliance).done);
  world.find_country("aaa")->inertia.institutional_trust = 0.3;
  run_days(world, 31);
  GSG_EXPECT(!world.allied("aaa", "bbb"));
}

GSG_TEST(aid_goodwill_follows_the_gift_size_for_the_recipient) {
  auto world = make_world();
  // Small donor GDP: the aid floor (10) is 1% of Beta's GDP 1000: +0.2 capped
  // at +0.05 a gift.
  const double before = world.relation_between("aaa", "bbb");
  const auto r = gsg::perform_diplomacy(world, "aaa", "bbb", DiploAction::SendAid);
  GSG_EXPECT(r.done);
  GSG_EXPECT(std::fabs(world.relation_between("aaa", "bbb") - before -
                       gsg::DiplomacyParams::k_aid_relation_cap) < 1e-12);
  GSG_EXPECT(std::fabs(world.countries()[1].treasury - 1010.0) < 1e-9);
  // A tiny gift against a big economy buys little.
  world.regions()[2].gdp = 1e6;
  const double c_before = world.relation_between("aaa", "ccc");
  GSG_EXPECT(gsg::perform_diplomacy(world, "aaa", "ccc", DiploAction::SendAid).done);
  GSG_EXPECT(world.relation_between("aaa", "ccc") - c_before < 0.001);
}

// D-071: a small country can ask a giant for money. It costs goodwill and
// political capital, and nobody else is offered it.
GSG_TEST(diplomacy_small_country_can_ask_a_giant_for_aid) {
  auto world = make_world();
  world.regions()[1].gdp = 200'000.0;
  world.countries()[1].treasury = 10'000.0;
  GSG_EXPECT(find(gsg::diplomacy_options(world, "aaa", "ccc"), DiploAction::AskForAid) == nullptr);
  GSG_EXPECT(find(gsg::diplomacy_options(world, "bbb", "aaa"), DiploAction::AskForAid) == nullptr);

  auto& capital = world.countries()[0].government.political_capital;
  capital = 1.5;
  // 2% of its GDP would be 20, but one gift stops at k_ask_max_musd.
  const double gift = gsg::DiplomacyParams::k_ask_max_musd * gsg::money_per_musd(world, "aaa");
  GSG_EXPECT(gift > 0.0 && gift < 20.0);
  GSG_EXPECT(!gsg::perform_diplomacy(world, "aaa", "bbb", DiploAction::AskForAid).done);
  (void)world.set_relation("aaa", "bbb", 0.4);
  GSG_EXPECT(gsg::perform_diplomacy(world, "aaa", "bbb", DiploAction::AskForAid).done);
  GSG_EXPECT(std::fabs(world.countries()[0].treasury - 1000.0 - gift) < 1e-9);
  GSG_EXPECT(std::fabs(world.countries()[1].treasury - 10'000.0 + gift) < 1e-9);
  GSG_EXPECT(std::fabs(world.relation_between("aaa", "bbb") - 0.3) < 1e-9);
  GSG_EXPECT(std::fabs(capital - 0.5) < 1e-9);
  // Relations would still do, but not the political capital.
  GSG_EXPECT(!gsg::perform_diplomacy(world, "aaa", "bbb", DiploAction::AskForAid).done);
  GSG_EXPECT(std::fabs(world.countries()[0].treasury - 1000.0 - gift) < 1e-9);
}

// One package is a small share of GDP, not everything a poor country has.
GSG_TEST(diplomacy_aid_from_a_poor_country_is_small) {
  auto world = make_world();
  world.regions()[0].gdp = 20.0;
  world.countries()[0].treasury = 1.0;
  GSG_EXPECT(gsg::aid_amount(world, "aaa") == 1.0);  // no real money: the floor applies
  world.countries()[0].usd_per_unit = 1.0e6;
  GSG_EXPECT(std::fabs(gsg::aid_amount(world, "aaa") - 0.1) < 1e-9);
}
