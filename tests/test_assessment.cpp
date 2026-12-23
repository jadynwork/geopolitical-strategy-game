// P2f: national gravity, AI pair assessment, war readiness and durable
// alliances (assessment.hpp).
#include "gsg/sim/assessment.hpp"
#include "gsg/sim/inertia.hpp"
#include "gsg/sim/world_state.hpp"
#include "test_harness.hpp"

#include <cmath>
#include <string>

namespace {

[[nodiscard]] bool near(double a, double b, double tol = 1e-12) { return std::fabs(a - b) <= tol; }

void seed(gsg::CountryState& c, double mass, double depth, double trust, double doctrine) {
  auto& n = c.inertia;
  n.seeded = true;
  n.mass = mass;
  n.industrial_depth = depth;
  n.institutional_trust = trust;
  n.doctrine = doctrine;
  n.anchor = {depth, trust, doctrine};
  n.gravity_slow = gsg::national_gravity(n);
  n.gravity_start = n.gravity_slow;
}

gsg::WorldState make_world() {
  gsg::WorldState world;
  auto country = [](const char* id, double weight) {
    gsg::CountryState c;
    c.id = id;
    c.name = id;
    c.iso2 = std::string(id).substr(0, 2);
    c.army_strength = 2.0;
    c.readiness = 0.6;
    c.external.world_weight = weight;
    seed(c, 0.5, 0.3, 0.5, 0.3);
    return c;
  };
  world.set_countries({country("aaa", 1.0), country("bbb", 1.0), country("ccc", 2.0)});
  return world;
}

gsg::CountryState& at(gsg::WorldState& w, const char* id) { return *w.find_country(id); }

} // namespace

GSG_TEST(assessment_gravity_weighs_mass_and_the_three_stocks) {
  gsg::InertiaState n;
  GSG_EXPECT(near(gsg::national_gravity(n), 0.0));
  n.seeded = true;
  n.mass = 0.6;
  n.industrial_depth = 0.3;
  n.institutional_trust = 0.6;
  n.doctrine = 0.9;
  GSG_EXPECT(near(gsg::national_gravity(n), 0.6 * 0.6));
}

GSG_TEST(assessment_unchanged_world_leaves_every_stance_at_zero) {
  auto w = make_world();
  const auto a = gsg::assess_pair(w, "aaa", "ccc");
  GSG_EXPECT(near(a.stance, 0.0));
  GSG_EXPECT(a.reason == gsg::StanceReason::None);
  w.apply_ai_assessment(gsg::land_neighbours(w));
  for (const double s : w.stances()) {
    GSG_EXPECT(near(s, 0.0));
  }
}

GSG_TEST(assessment_trust_gain_draws_a_friendlier_stance_for_trust) {
  auto w = make_world();
  at(w, "ccc").inertia.institutional_trust = 0.7;
  const auto a = gsg::assess_pair(w, "aaa", "ccc");
  GSG_EXPECT(near(a.trust, 0.2));
  GSG_EXPECT(a.stance > 0.15);
  GSG_EXPECT(a.reason == gsg::StanceReason::Trust);
  GSG_EXPECT(gsg::stance_reason_name(a.reason) == "trust");
  w.apply_ai_assessment(gsg::land_neighbours(w));
  GSG_EXPECT(near(w.stance_toward("aaa", "ccc"), a.stance));
  GSG_EXPECT(near(w.stance_toward("aaa", "bbb"), 0.0));
}

GSG_TEST(assessment_industrial_depth_gain_reads_as_trade) {
  auto w = make_world();
  at(w, "ccc").inertia.industrial_depth = 0.5;
  const auto a = gsg::assess_pair(w, "aaa", "ccc");
  // ccc has half of world dollar GDP: 0.5 × (0.5 × 0.7 − 0.3 × 0.7).
  GSG_EXPECT(near(a.dependency, 0.5 * 0.2 * 0.7));
  GSG_EXPECT(a.reason == gsg::StanceReason::Trade);
  GSG_EXPECT(a.stance > 0.0);
}

GSG_TEST(assessment_military_reads_as_security_far_away_and_threat_next_door) {
  auto w = make_world();
  auto& c = at(w, "ccc");
  c.inertia.doctrine = 0.5;
  c.government.adopted.push_back("forward_basing");
  const auto far = gsg::assess_pair(w, at(w, "aaa"), c, false, 0.5);
  GSG_EXPECT(far.reason == gsg::StanceReason::Security);
  GSG_EXPECT(far.stance > 0.0);
  GSG_EXPECT(far.threat > 0.0 && far.threat < 0.2);  // projected, so a little threat
  const auto near_door = gsg::assess_pair(w, at(w, "aaa"), c, true, 0.5);
  GSG_EXPECT(near_door.reason == gsg::StanceReason::RisingPower ||
             near_door.reason == gsg::StanceReason::Threat);
  GSG_EXPECT(near_door.stance < 0.0);
  // An ally is not a threat.
  GSG_EXPECT(w.set_alliance("aaa", "ccc", true));
  GSG_EXPECT(near(gsg::assess_pair(w, at(w, "aaa"), c, true, 0.5).threat, 0.0));
}

GSG_TEST(assessment_rising_neighbour_raises_the_military_target) {
  auto w = make_world();
  std::vector<std::vector<std::size_t>> neighbours{{2}, {}, {0}};
  GSG_EXPECT(near(gsg::rising_power_military(w, 0, neighbours), 0.0));
  auto& c = at(w, "ccc");
  c.inertia.doctrine = 0.6;  // gravity well above its one-year average
  const auto a = gsg::assess_pair(w, at(w, "aaa"), c, true, 0.5);
  GSG_EXPECT(a.rising);
  GSG_EXPECT(a.reason == gsg::StanceReason::RisingPower);
  GSG_EXPECT(near(gsg::rising_power_military(w, 0, neighbours),
                  gsg::AssessmentParams::k_rising_military));
  // Once its average catches up, it is no longer rising.
  c.inertia.gravity_slow = gsg::national_gravity(c.inertia);
  GSG_EXPECT(near(gsg::rising_power_military(w, 0, neighbours), 0.0));
}

GSG_TEST(assessment_war_readiness_counts_allies_and_credible_deterrence) {
  auto w = make_world();
  at(w, "aaa").army_strength = 4.5;
  at(w, "bbb").army_strength = 2.0;
  at(w, "ccc").army_strength = 2.0;
  auto r = gsg::war_readiness(w, at(w, "aaa"), at(w, "bbb"));
  GSG_EXPECT(!r.deterred);
  GSG_EXPECT(near(r.ratio_needed, gsg::ForcesParams::k_ai_war_strength_ratio));
  // An ally's army adds half its strength to the defence.
  GSG_EXPECT(w.set_alliance("bbb", "ccc", true));
  r = gsg::war_readiness(w, at(w, "aaa"), at(w, "bbb"));
  GSG_EXPECT(near(r.defence, 3.0));
  GSG_EXPECT(r.deterred);
  // Without the ally, a credible deterrent asks for a 3:1 margin.
  GSG_EXPECT(w.set_alliance("bbb", "ccc", false));
  at(w, "bbb").inertia.ratchet_tier[static_cast<std::size_t>(gsg::Ratchet::CredibleDeterrent)] = 1;
  r = gsg::war_readiness(w, at(w, "aaa"), at(w, "bbb"));
  GSG_EXPECT(near(r.ratio_needed, gsg::InertiaParams::k_deterrent_ratio));
  GSG_EXPECT(r.deterred);
}

GSG_TEST(assessment_trusted_alliances_outlast_a_dip_in_stance) {
  for (const double trust : {0.0, 0.8}) {
    auto w = make_world();
    at(w, "aaa").inertia.institutional_trust = trust;
    at(w, "bbb").inertia.institutional_trust = trust;
    GSG_EXPECT(w.set_stance("aaa", "bbb", 0.6));
    GSG_EXPECT(w.set_stance("bbb", "aaa", 0.6));
    w.apply_relations_day();
    GSG_EXPECT(w.allied("aaa", "bbb"));
    GSG_EXPECT(w.set_stance("aaa", "bbb", 0.4));
    w.apply_relations_day();
    GSG_EXPECT(w.allied("aaa", "bbb") == (trust > 0.5));
  }
}

GSG_TEST(assessment_key_supplier_is_costly_to_attack_until_trade_is_cut) {
  auto w = make_world();
  at(w, "aaa").army_strength = 5.0;
  at(w, "bbb").army_strength = 2.0;
  GSG_EXPECT(!gsg::war_readiness(w, at(w, "aaa"), at(w, "bbb")).deterred);
  at(w, "bbb")
      .inertia.ratchet_tier[static_cast<std::size_t>(gsg::Ratchet::IndispensableSupplier)] = 1;
  auto r = gsg::war_readiness(w, at(w, "aaa"), at(w, "bbb"));
  GSG_EXPECT(near(r.ratio_needed, gsg::AssessmentParams::k_supplier_ratio));
  GSG_EXPECT(r.deterred);
  // With no trade to lose, nothing holds the attacker back.
  GSG_EXPECT(w.set_sanction("aaa", "bbb", true));
  GSG_EXPECT(!gsg::war_readiness(w, at(w, "aaa"), at(w, "bbb")).deterred);
}

// D-057: military reach guards allies and trade routes.
GSG_TEST(assessment_forward_basing_guards_allies_and_trade_routes) {
  auto w = make_world();
  at(w, "aaa").army_strength = 100.0;
  at(w, "bbb").army_strength = 1.0;
  at(w, "ccc").army_strength = 10.0;
  GSG_EXPECT(gsg::route_guardian(w, at(w, "bbb")) == nullptr);
  const double alone = gsg::immediate_diversion(w, at(w, "bbb"));
  at(w, "ccc").government.adopted.push_back("forward_basing");
  // Reach helps only the country itself and its allies.
  GSG_EXPECT(gsg::route_guardian(w, at(w, "ccc")) == &at(w, "ccc"));
  GSG_EXPECT(gsg::immediate_diversion(w, at(w, "bbb")) == alone);
  GSG_EXPECT(w.set_alliance("bbb", "ccc", true));
  GSG_EXPECT(gsg::route_guardian(w, at(w, "bbb")) == &at(w, "ccc"));
  GSG_EXPECT(near(gsg::immediate_diversion(w, at(w, "bbb")),
                  alone + gsg::LawParams::k_corridor_diversion));
  GSG_EXPECT(near(gsg::war_readiness(w, at(w, "aaa"), at(w, "bbb")).defence,
                  1.0 + gsg::AssessmentParams::k_allied_projection_far * 10.0));
}
