// Page contents that need a live world: the country menu, the start screens and
// the politics line.
#include "gsg/data/loader.hpp"
#include "gsg/game/menus.hpp"
#include "gsg/game/play_pages.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/text/raster.hpp"

#include <algorithm>
#include <iostream>
#include <string>
#include <string_view>

using namespace gsg::game;

namespace {

int g_failed = 0;

void expect(bool ok, std::string_view what) {
  if (!ok) {
    std::cerr << "FAIL: " << what << '\n';
    ++g_failed;
  }
}

const gsg::ui::CountryMenuEntry* entry(const std::vector<gsg::ui::CountryMenuEntry>& all,
                                       gsg::DiploAction action) {
  const auto it = std::find_if(all.begin(), all.end(), [&](const auto& e) {
    return e.action == static_cast<int>(action);
  });
  return it == all.end() ? nullptr : &*it;
}

void test_country_menu(gsg::WorldState& world) {
  using A = gsg::DiploAction;
  auto menu = country_menu_entries(world, "FRA");
  expect(entry(menu, A::DeclareWar) && entry(menu, A::DeclareWar)->enabled, "war can be declared");
  expect(entry(menu, A::SendAid) != nullptr, "aid can be sent in peace");
  expect(!entry(menu, A::MakePeace), "no peace offer without a war");
  for (const auto& e : menu) {
    expect(!e.detail.empty() && e.detail.size() <= 40, "each line says what it does, briefly");
    expect(!e.header, "the menu is one short list");
  }

  expect(world.set_war("USA", "FRA", true), "war starts");
  menu = country_menu_entries(world, "FRA");
  expect(country_menu_summary(world, "FRA") == "At war with you", "the menu says so");
  expect(entry(menu, A::MakePeace) != nullptr, "peace is offered in war");
  expect(!entry(menu, A::SendAid) && !entry(menu, A::SellFood) && !entry(menu, A::ProposeAlliance),
         "closed and pointless actions are left out");
  (void)world.set_war("USA", "FRA", false);
}

void test_offers(gsg::WorldState& world) {
  auto hud = gsg::ui::build_play_hud(1280, 720);
  using K = gsg::OfferKind;
  using R = gsg::OfferReason;
  // Every kind with every reason reads as short, whole sentences.
  for (int k = 0; k < static_cast<int>(K::Count); ++k) {
    for (int r = 0; r < static_cast<int>(R::Count); ++r) {
      gsg::DiploOffer o;
      o.id = 9;
      o.from = "CAN";
      o.third = "RUS";
      o.kind = static_cast<K>(k);
      o.reason = static_cast<R>(r);
      o.day_ends = world.forces().day() + 1;
      const auto view = offer_view(world, o);
      expect(view.who == "Canada" && view.when == "1 day to answer", "the card names the sender");
      expect(!view.title.empty() && !view.reason.empty() && view.reason.size() <= 60,
             "an offer says what and why");
      expect(view.lines.size() >= 2 && view.lines.size() <= gsg::ui::k_decision_lines,
             "an offer says what it brings");
    }
  }
  gsg::DiploOffer o;
  o.id = 9;
  o.from = "CAN";
  o.kind = K::TradeAgreement;
  o.day_ends = world.forces().day() + 60;
  world.offers().open = {o};
  expect(unseen_offer(world) == 9u, "a new offer is waiting");
  world.forces().crises().push_back({1, "RUS", "USA", gsg::WarReason::BorderHostility, 0, 60, 1.0});
  expect(!unseen_offer(world), "a threat to the player comes first");
  o.kind = K::Peace;
  world.offers().open = {o};
  expect(unseen_offer(world) == 9u, "peace does not wait for the threat to pass");
  world.forces().crises().clear();
  // Peace over land each side took: the card says what happens to it.
  const double relation = world.relation_between("USA", "CAN");
  std::vector<std::string> theirs;
  for (auto& r : world.regions()) {
    if (r.country == "CAN" && theirs.size() < 2) theirs.push_back(r.id);
  }
  (void)world.set_war("USA", "CAN", true);
  for (auto& r : world.regions()) {
    if (r.id == theirs[0] || r.id == theirs[1]) (void)gsg::capture_region(world, r, "USA");
  }
  o.terms.ceded = {theirs[0]};
  world.offers().open = {o};
  const auto peace = offer_view(world, o);
  expect(peace.lines[0].text.starts_with("You keep ") &&
             peace.lines[1].text.starts_with("You give back "),
         "a peace card says who gets what");
  expect(show_offer(hud, world, 9) &&
             answer_offer(hud, world, true) == "You are at peace with Canada" &&
             !world.at_war("USA", "CAN"),
         "making peace ends the war");
  for (auto& r : world.regions()) {
    if (r.id == theirs[0]) r.country = "CAN";
  }
  (void)world.set_relation("USA", "CAN", relation);
  o.kind = K::TradeAgreement;
  o.terms = {};
  world.offers().open = {o};
  expect(show_offer(hud, world, 9) && hud.decision.open && !unseen_offer(world), "shown once");
  refresh_offers(hud, world);
  expect(hud.decision.open, "the card stays while the offer does");
  expect(answer_offer(hud, world, true) == "Trade agreement signed with Canada" &&
             world.trade_pact("USA", "CAN") && !hud.decision.open,
         "accepting signs it and closes the card");
  world.offers().open = {o};
  expect(show_offer(hud, world, 9), "shown again");
  world.offers().open.clear();
  refresh_offers(hud, world);
  expect(!hud.decision.open, "the card closes when its offer is gone");
  (void)world.set_trade_pact("USA", "CAN", false);
}

void test_politics_line(gsg::WorldState& world) {
  auto* country = world.find_country("USA");
  expect(country != nullptr, "player exists");
  if (!country) return;
  country->politics.seeded = true;
  country->politics.regime = gsg::Regime::Democracy;
  country->politics.next_election_day = world.forces().day() + 150;
  country->approval = 0.8;
  expect(politics_line(world, *country).text == "Election in 5 months, you would win",
         "an election ahead shows the forecast");
  country->approval = 0.1;
  const auto losing = politics_line(world, *country);
  expect(losing.text.ends_with("you would lose") && losing.tone == gsg::ui::TextStyle::Warning,
         "a losing forecast is a warning");
  country->politics.regime = gsg::Regime::Autocracy;
  country->politics.coup_risk_days = 0;
  expect(politics_line(world, *country).text.empty(), "nothing to say while the army is content");
  country->politics.coup_risk_days = 1;
  expect(!politics_line(world, *country).text.empty(), "an unhappy army is a warning");
}

void test_start_screens() {
  for (const auto& [w, h] : {std::pair{1024, 640}, std::pair{1280, 720}, std::pair{1920, 1080}}) {
    auto pick = build_country_select(w, h);
    const double scale = pick.ui.scale();
    const auto inside = [&](gsg::ui::WidgetId id) {
      const auto* b = pick.ui.find(id);
      return b && b->bounds.x >= 0 && b->bounds.y >= 0 &&
             (b->bounds.x + b->bounds.width) * scale <= w &&
             (b->bounds.y + b->bounds.height) * scale <= h;
    };
    for (const auto id : pick.country_buttons) expect(inside(id), "country button is on screen");
    expect(inside(pick.back) && inside(pick.next), "page buttons are on screen");

    const auto menu = build_main_menu(w, h);
    const auto* quit = menu.ui.find(menu.quit);
    expect(quit && (quit->bounds.y + quit->bounds.height) * scale <= h, "start menu fits");
  }
  auto pick = build_country_select(1280, 720);
  std::vector<CountryChoice> choices;
  for (int i = 0; i < k_country_page_size + 1; ++i) {
    choices.push_back({"C" + std::to_string(i), "", "Country " + std::to_string(i)});
  }
  const auto matches = match_countries(choices, "");
  refresh_country_page(pick, choices, matches, "", 0);
  expect(!pick.ui.find(pick.prev)->visible && pick.ui.find(pick.next)->visible,
         "the first page only goes forward");
  refresh_country_page(pick, choices, matches, "", 1);
  expect(pick.ui.find(pick.prev)->visible && !pick.ui.find(pick.next)->visible,
         "the last page only goes back");
}

}  // namespace

int main() {
  const std::string data = GSG_DATA_ROOT_DIR;
  (void)gsg::text::load_font_file((data + "/fonts/Inter-Variable.ttf").c_str());
  test_start_screens();
  const auto loaded = gsg::data::load_world(data + "/world/roster/countries.gsd",
                                            data + "/world/roster/regions.gsd");
  if (!loaded.ok() || !loaded.world) {
    std::cerr << "could not load the world roster\n";
    return 1;
  }
  gsg::Simulation sim{};
  sim.load_world_data(*loaded.world);
  expect(sim.world().set_player_country("USA"), "player country is set");
  test_country_menu(sim.world());
  test_offers(sim.world());
  test_politics_line(sim.world());
  if (g_failed != 0) {
    std::cerr << g_failed << " assertion(s) failed\n";
    return 1;
  }
  std::cout << "all game page tests passed\n";
  return 0;
}
