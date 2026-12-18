// Five unrest stages (DESIGN.md "Stability and rebellion"): grumbling ->
// protests -> strikes/riots -> insurgency -> civil war, then secession.

#include "gsg/sim/report.hpp"
#include "gsg/sim/world_state.hpp"
#include "test_harness.hpp"

#include <cmath>
#include <cstdint>
#include <string>

namespace {

using P = gsg::EconomyParams;
using gsg::UnrestStage;

[[nodiscard]] bool nearly_equal(double a, double b) {
  return std::fabs(a - b) < 1e-12;
}

gsg::RegionState make_region(const char* id, const char* country, double unrest) {
  gsg::RegionState r;
  r.id = id;
  r.country = country;
  r.name = id;
  r.unrest = unrest;
  r.baseline_unrest = unrest;
  r.gdp = 1000.0;
  r.population = P::k_default_region_population;
  return r;
}

// One country, two equally populated regions: "hot" (index 0) and "calm".
gsg::WorldState make_pair(double hot_unrest) {
  gsg::WorldState world;
  gsg::CountryState c;
  c.id = "land";
  c.name = "Land";
  c.iso2 = "LA";
  c.capital_region = "calm";
  c.treasury = 100.0;
  c.debt = 40.0;
  c.army_strength = 20.0;
  c.approval = 0.5;
  world.set_countries({c});
  world.set_regions({make_region("hot", "land", hot_unrest), make_region("calm", "land", 0.10)});
  return world;
}

void force_rebelling(gsg::RegionState& region, std::uint32_t days) {
  region.unrest = 0.80;
  region.high_unrest_days = P::k_rebellion_days_required;
  region.rebelling = true;
  region.rebelling_days = days;
}

} // namespace

GSG_TEST(unrest_stage_reads_thresholds_in_order) {
  gsg::RegionState r = make_region("r", "c", 0.0);
  GSG_EXPECT(gsg::unrest_stage(r) == UnrestStage::Calm);
  r.unrest = P::k_grumbling_unrest_threshold - 1e-9;
  GSG_EXPECT(gsg::unrest_stage(r) == UnrestStage::Calm);
  r.unrest = P::k_grumbling_unrest_threshold;
  GSG_EXPECT(gsg::unrest_stage(r) == UnrestStage::Grumbling);
  r.unrest = P::k_protest_unrest_threshold;
  GSG_EXPECT(gsg::unrest_stage(r) == UnrestStage::Protests);
  r.unrest = P::k_rebellion_unrest_threshold;
  GSG_EXPECT(gsg::unrest_stage(r) == UnrestStage::StrikesRiots);
  force_rebelling(r, 0);
  GSG_EXPECT(gsg::unrest_stage(r) == UnrestStage::Insurgency);
  // Insurgency holds while rebelling even after unrest eases toward 0.40.
  r.unrest = 0.45;
  GSG_EXPECT(gsg::unrest_stage(r) == UnrestStage::Insurgency);
  r.rebelling_days = P::k_civil_war_rebelling_days;
  GSG_EXPECT(gsg::unrest_stage(r) == UnrestStage::CivilWar);
}

GSG_TEST(unrest_stage_names_are_stable) {
  GSG_EXPECT(gsg::unrest_stage_name(UnrestStage::Calm) == "calm");
  GSG_EXPECT(gsg::unrest_stage_name(UnrestStage::Grumbling) == "grumbling");
  GSG_EXPECT(gsg::unrest_stage_name(UnrestStage::Protests) == "protests");
  GSG_EXPECT(gsg::unrest_stage_name(UnrestStage::StrikesRiots) == "strikes and riots");
  GSG_EXPECT(gsg::unrest_stage_name(UnrestStage::Insurgency) == "insurgency");
  GSG_EXPECT(gsg::unrest_stage_name(UnrestStage::CivilWar) == "civil war");
}

GSG_TEST(unrest_stages_escalate_day_by_day_to_secession) {
  // Hold one region at 0.80: riots at once, insurgency after 30 days, civil
  // war 30 rebelling days later, secession at 60 rebelling days.
  auto world = make_pair(0.80);
  std::uint32_t day = 0;
  auto step = [&]() {
    world.regions()[0].unrest = 0.80;
    world.regions()[1].unrest = 0.10;
    world.apply_rebellion_day();
    ++day;
  };
  step();
  GSG_EXPECT(gsg::unrest_stage(world.regions()[0]) == UnrestStage::StrikesRiots);
  while (day < P::k_rebellion_days_required) {
    GSG_EXPECT(gsg::unrest_stage(world.regions()[0]) == UnrestStage::StrikesRiots);
    step();
  }
  GSG_EXPECT(gsg::unrest_stage(world.regions()[0]) == UnrestStage::Insurgency);
  // The day rebellion starts counts as its first rebelling day.
  while (world.regions()[0].rebelling_days < P::k_civil_war_rebelling_days) {
    GSG_EXPECT(gsg::unrest_stage(world.regions()[0]) == UnrestStage::Insurgency);
    step();
  }
  GSG_EXPECT(gsg::unrest_stage(world.regions()[0]) == UnrestStage::CivilWar);
  GSG_EXPECT(world.country_count() == 1);
  while (world.country_count() == 1 && day < 365) {
    GSG_EXPECT(gsg::unrest_stage(world.regions()[0]) == UnrestStage::CivilWar);
    step();
  }
  GSG_EXPECT(world.country_count() == 2);
  GSG_EXPECT(day == P::k_rebellion_days_required - 1 + P::k_secession_rebelling_days_required);
  GSG_EXPECT(world.regions()[0].country == "s_hot");
}

GSG_TEST(unrest_grumbling_is_a_warning_only) {
  auto world = make_pair(0.50);
  world.apply_rebellion_day();
  GSG_EXPECT(gsg::unrest_stage(world.regions()[0]) == UnrestStage::Grumbling);
  GSG_EXPECT(nearly_equal(world.countries()[0].approval, 0.5));
  GSG_EXPECT(nearly_equal(world.countries()[0].army_strength, 20.0));
  GSG_EXPECT(nearly_equal(world.regions()[0].gdp, 1000.0));
  GSG_EXPECT(nearly_equal(world.regions()[1].unrest, 0.10));
}

GSG_TEST(unrest_protests_lower_approval_by_population_share) {
  auto world = make_pair(0.65);
  world.apply_rebellion_day();
  GSG_EXPECT(gsg::unrest_stage(world.regions()[0]) == UnrestStage::Protests);
  GSG_EXPECT(nearly_equal(world.countries()[0].approval,
                          0.5 - 0.5 * P::k_protest_approval_penalty_share));
  // Protests do not stop output, spread, or tie down the army.
  GSG_EXPECT(nearly_equal(world.regions()[0].gdp, 1000.0));
  GSG_EXPECT(nearly_equal(world.regions()[1].unrest, 0.10));
  GSG_EXPECT(nearly_equal(world.countries()[0].army_strength, 20.0));
}

GSG_TEST(unrest_protest_penalty_scales_with_population_not_region_count) {
  auto small = make_pair(0.65);
  small.regions()[0].population = 1.0e5;
  small.regions()[1].population = 9.0e5;
  small.apply_rebellion_day();
  GSG_EXPECT(nearly_equal(small.countries()[0].approval,
                          0.5 - 0.1 * P::k_protest_approval_penalty_share));
}

GSG_TEST(unrest_strikes_and_riots_cut_output_spread_and_lower_approval) {
  auto world = make_pair(0.80);
  world.apply_rebellion_day();
  GSG_EXPECT(gsg::unrest_stage(world.regions()[0]) == UnrestStage::StrikesRiots);
  GSG_EXPECT(!world.regions()[0].rebelling);
  GSG_EXPECT(nearly_equal(world.regions()[0].gdp, 1000.0 * (1.0 - P::k_riot_gdp_loss_rate)));
  GSG_EXPECT(nearly_equal(world.regions()[1].gdp, 1000.0));
  GSG_EXPECT(nearly_equal(world.regions()[0].unrest, 0.80)); // no self-spread
  GSG_EXPECT(nearly_equal(world.regions()[1].unrest,
                          0.10 + 0.5 * P::k_riot_spread_unrest_share));
  GSG_EXPECT(nearly_equal(world.countries()[0].approval,
                          0.5 - 0.5 * P::k_riot_approval_penalty_share));
  // Riots are not yet an armed revolt: no army tied down.
  GSG_EXPECT(nearly_equal(world.countries()[0].army_strength, 20.0));
  GSG_EXPECT(nearly_equal(world.countries()[0].last_army_tied_down, 0.0));
}

GSG_TEST(unrest_riots_do_not_spread_across_countries) {
  auto world = make_pair(0.80);
  gsg::CountryState other;
  other.id = "other";
  other.name = "Other";
  other.iso2 = "OT";
  other.capital_region = "far";
  other.approval = 0.5;
  auto countries = world.countries();
  countries.push_back(other);
  world.set_countries(countries);
  auto regions = world.regions();
  regions.push_back(make_region("far", "other", 0.10));
  world.set_regions(regions);
  world.apply_rebellion_day();
  GSG_EXPECT(nearly_equal(world.regions()[2].unrest, 0.10));
  GSG_EXPECT(nearly_equal(world.countries()[1].approval, 0.5));
}

GSG_TEST(unrest_civil_war_ties_down_twice_the_army_of_insurgency) {
  auto insurgency = make_pair(0.80);
  force_rebelling(insurgency.regions()[0], 1);
  auto civil_war = make_pair(0.80);
  force_rebelling(civil_war.regions()[0], P::k_civil_war_rebelling_days);
  insurgency.apply_rebellion_day();
  civil_war.apply_rebellion_day();
  GSG_EXPECT(gsg::unrest_stage(insurgency.regions()[0]) == UnrestStage::Insurgency);
  GSG_EXPECT(gsg::unrest_stage(civil_war.regions()[0]) == UnrestStage::CivilWar);
  GSG_EXPECT(nearly_equal(insurgency.countries()[0].last_army_tied_down,
                          0.5 * P::k_rebellion_army_tie_down_share));
  GSG_EXPECT(nearly_equal(civil_war.countries()[0].last_army_tied_down,
                          0.5 * (P::k_rebellion_army_tie_down_share +
                                 P::k_civil_war_army_tie_down_share)));
  GSG_EXPECT(nearly_equal(civil_war.regions()[1].unrest,
                          0.10 + 0.5 * (P::k_rebellion_spread_unrest_share +
                                        P::k_civil_war_spread_unrest_share)));
  GSG_EXPECT(civil_war.countries()[0].army_strength <
             insurgency.countries()[0].army_strength);
  // Approval falls by the rebellion penalty only; civil war adds none.
  GSG_EXPECT(nearly_equal(civil_war.countries()[0].approval,
                          insurgency.countries()[0].approval));
}

GSG_TEST(unrest_stage_is_derived_so_identical_state_gives_identical_stage) {
  auto a = make_pair(0.80);
  force_rebelling(a.regions()[0], P::k_civil_war_rebelling_days + 3);
  auto b = a;
  for (int i = 0; i < 10; ++i) {
    a.apply_rebellion_day();
    b.apply_rebellion_day();
  }
  GSG_EXPECT(a.regions() == b.regions());
  GSG_EXPECT(gsg::unrest_stage(a.regions()[0]) == gsg::unrest_stage(b.regions()[0]));
}

GSG_TEST(unrest_report_counts_regions_by_stage_and_names_the_worst) {
  auto world = make_pair(0.65);
  const auto report = gsg::make_country_report(world, gsg::CalendarDate{2026, 1, 10}, "land");
  GSG_EXPECT(report.has_value());
  GSG_EXPECT(report->worst_stage == UnrestStage::Protests);
  GSG_EXPECT(report->regions_by_stage[static_cast<std::size_t>(UnrestStage::Calm)] == 1);
  GSG_EXPECT(report->regions_by_stage[static_cast<std::size_t>(UnrestStage::Protests)] == 1);
  const std::string text = gsg::format_country_report(*report);
  GSG_EXPECT(text.find("worst_unrest_stage=protests") != std::string::npos);
  GSG_EXPECT(text.find("regions_by_stage=calm:1,grumbling:0,protests:1,") != std::string::npos);
  const auto summary = gsg::make_country_summary(world, gsg::CalendarDate{2026, 1, 10}, "land");
  GSG_EXPECT(summary.has_value());
  GSG_EXPECT(summary->worst_stage == UnrestStage::Protests);
}
