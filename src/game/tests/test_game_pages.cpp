// Page contents that need a live world: the country menu, the start screens and
// the politics line.
#include "gsg/data/loader.hpp"
#include "gsg/game/market.hpp"
#include "gsg/game/menus.hpp"
#include "gsg/game/play_pages.hpp"
#include "gsg/sim/market.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/text/raster.hpp"

#include <algorithm>
#include <iostream>
#include <optional>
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

void test_market(gsg::WorldState world) {
  using Click = gsg::ui::MarketClick;
  using W = Click::What;
  auto hud = gsg::ui::build_play_hud(1280, 720);
  const auto& page = hud.market;
  const auto text = [&](gsg::ui::WidgetId id) { return hud.ui.find(id)->text; };
  const auto hidden = [&](gsg::ui::WidgetId id) {
    return std::find(hud.content_hidden.begin(), hud.content_hidden.end(), id) !=
           hud.content_hidden.end();
  };
  gsg::ui::set_play_tab(hud, gsg::ui::PlayTab::Trade);
  MarketFocus focus;
  focus.aisle = MarketAisle::Troops;

  // The country menu leads here with that country first.
  const auto menu = country_menu_entries(world, "CAN");
  expect(std::any_of(menu.begin(), menu.end(),
                     [](const auto& e) { return e.action == k_open_market_action; }),
         "the country menu opens the market");
  expect(world.set_trade_pact("USA", "CAN", true), "a trade agreement is signed");
  focus.partner = "CAN";
  refresh_market(hud, world, focus);
  expect(text(page.rows[0].who) == "Canada" && !hidden(page.rows[0].button),
         "a partner's company is for hire");

  const double before = world.find_country("USA")->treasury;
  expect(!click_market(world, focus, {W::Row, 0}).empty(), "hiring says what happened");
  expect(world.market().hired.size() == 1 && world.find_country("USA")->treasury < before,
         "the company is hired and paid for");
  refresh_market(hud, world, focus);
  expect(!hidden(page.deals[0].text) && text(page.deals[0].text).ends_with("from Canada"),
         "the contract is listed");
  expect(!click_market(world, focus, {W::Deal, 0}).empty() && world.market().hired.empty(),
         "a hired company can be sent home");

  // Without the agreement the row says what is missing.
  (void)world.set_trade_pact("USA", "CAN", false);
  const double stance = world.stance_toward("CAN", "USA");
  (void)world.set_stance("CAN", "USA", 0.0);
  (void)world.set_stance("USA", "CAN", 0.0);
  refresh_market(hud, world, focus);
  expect(hidden(page.rows[0].button) && text(page.rows[0].reason) == "Needs a trade agreement",
         "a closed row says what would open it");
  expect(click_market(world, focus, {W::Row, 0}).empty() && world.market().hired.empty(),
         "a closed row does nothing");
  (void)world.set_stance("CAN", "USA", stance);

  // Goods: one click moves them and the money.
  focus = {};
  (void)click_market(world, focus, {W::Aisle, static_cast<std::size_t>(MarketAisle::Goods)});
  expect(focus.aisle == MarketAisle::Goods, "an aisle is opened");
  refresh_market(hud, world, focus);
  if (!hidden(page.rows[0].button)) {
    const double money = world.find_country("USA")->treasury;
    expect(click_market(world, focus, {W::Row, 0}).starts_with("Bought food from "),
           "buying says what was bought");
    expect(world.find_country("USA")->treasury < money, "and it is paid for");
  } else {
    expect(false, "somebody sells food");
  }
  expect(click_market(world, focus, {W::More, 0}).empty(), "More only turns the page");

  // Equipment: bought at a markup from the start, and listed until it comes.
  auto& industry = world.find_country("CHN")->inertia;
  industry.seeded = true;
  industry.industrial_depth = industry.mass = 0.7;
  focus = {};
  expect(focus.aisle == MarketAisle::Gear, "the page opens on weapons and vehicles");
  refresh_market(hud, world, focus);
  expect(!hidden(page.items[5].button) && !hidden(page.rows[0].button), "modern sets are for sale");
  expect(click_market(world, focus, {W::Row, 0}).starts_with("Ordered 3 sets of modern"),
         "ordering says what was ordered");
  expect(world.market().orders.size() == 1, "the order is on its way");
  refresh_market(hud, world, focus);
  expect(text(page.deals[0].text).starts_with("3 x Modern"), "and is listed under what is agreed");
  world.market().orders.clear();

  // Technology: closed to strangers, with the reason.
  (void)click_market(world, focus, {W::Aisle, static_cast<std::size_t>(MarketAisle::Tech)});
  refresh_market(hud, world, focus);
  expect(hidden(page.rows[0].button) && text(page.rows[0].reason) == "Needs an alliance",
         "licences are for allies");

  // Every aisle, buying and selling, says something for each card.
  for (std::size_t aisle = 0; aisle < gsg::ui::k_market_aisles; ++aisle) {
    for (const auto side : {W::Buy, W::Sell}) {
      (void)click_market(world, focus, {W::Aisle, aisle});
      (void)click_market(world, focus, {side, 0});
      refresh_market(hud, world, focus);
      for (const auto& item : page.items) {
        expect(hidden(item.button) || (!text(item.have).empty() && !text(item.from).empty()),
               "a card says what you have and who deals");
      }
      expect(!hidden(page.rows[0].who) || !text(page.none).empty(), "an empty counter says why");
    }
  }

  using B = gsg::MarketBlock;
  for (int b = static_cast<int>(B::War); b <= static_cast<int>(B::TooMany); ++b) {
    for (const bool selling : {false, true}) {
      const auto why = market_block_text(static_cast<B>(b), selling);
      expect(!why.empty() && why.size() <= 32, "each reason is short");
    }
  }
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

void test_peace_card(gsg::WorldState& world) {
  using A = gsg::DiploAction;
  namespace ui = gsg::ui;
  const auto owner = [&](const std::string& id) {
    for (const auto& r : world.regions()) {
      if (r.id == id) return r.country;
    }
    return std::string();
  };
  const auto take = [&](const std::string& captor, const std::string& from, std::size_t count) {
    std::vector<std::string> taken;
    const auto capital = world.find_country(from)->capital_region;
    for (auto& r : world.regions()) {
      if (taken.size() < count && r.country == from && r.id != capital) {
        (void)gsg::capture_region(world, r, captor);
        taken.push_back(r.id);
      }
    }
    return taken;
  };
  auto hud = ui::build_play_hud(1280, 720);
  PlaceSelection pick;
  pick.place.found = true;
  pick.place.iso = "FRA";
  const std::optional<PlaceSelection> selection = pick;
  const auto show = [&] {
    ui::set_play_tab(hud, ui::PlayTab::Diplomacy);
    refresh_diplomacy(hud, world, selection);
    ui::layout_play_hud(hud, 1280, 720);
  };
  const auto on = [&](ui::WidgetId id) { return hud.ui.find(id)->visible; };
  const auto text = [&](ui::WidgetId id) { return hud.ui.find(id)->text; };

  show();
  expect(!on(hud.peace.panel) && !on(hud.peace_btn), "no peace card without a war");
  expect(world.set_war("USA", "FRA", true), "war starts");
  world.find_country("USA")->army_strength = 50.0;
  world.find_country("FRA")->army_strength = 1.0;
  world.find_country("FRA")->inertia.war_exhaustion = gsg::ForcesParams::k_peace_exhaustion;
  const auto mine = take("USA", "FRA", 7);
  show();
  expect(on(hud.peace.panel) && on(hud.peace_btn), "terms they accept can be offered");
  expect(text(hud.peace.answer).starts_with("France accepts: "), "the card gives their answer");
  expect(on(hud.peace.more_btn), "more regions than rows can be paged");
  ui::set_offers(hud, {{"France: peace", "60 days"}, {"Cuba: peace", "41 days"},
                       {"Canada: trade agreement", "30 days"}});
  ui::layout_play_hud(hud, 1280, 720);
  const auto peace_box = hud.ui.find(hud.peace.panel)->bounds;
  const auto offers_box = hud.ui.find(hud.offers.panel)->bounds;
  expect(offers_box.y + offers_box.height <= 720 && offers_box.x >= peace_box.x + peace_box.width,
         "offers move beside a long peace card rather than off the window");
  ui::set_offers(hud, {});
  expect(!on(hud.peace.best_btn), "the card starts on the best deal");
  expect(peace_card_click(hud, world, "FRA", hud.peace.more_btn), "paging is a card click");
  show();
  expect(!hud.peace.rows[1].region.empty() && hud.peace.rows[2].region.empty(),
         "the second page shows the other two");
  // Ask for everything: too much. Best deal goes back.
  for (int page = 0; page < 2; ++page) {
    for (const auto& row : hud.peace.rows) {
      if (!row.region.empty()) (void)peace_card_click(hud, world, "FRA", row.keep_btn);
    }
    (void)peace_card_click(hud, world, "FRA", hud.peace.more_btn);
    show();
  }
  expect(peace_card_terms(hud, world, "FRA").ceded.size() == mine.size(), "all seven are asked for");
  expect(!on(hud.peace_btn) && on(hud.peace.best_btn) &&
             text(hud.peace.answer) == "France refuses: you ask for too much",
         "an ask over their limit is refused before it is made");
  expect(peace_card_click(hud, world, "FRA", hud.peace.best_btn), "best deal is a card click");
  // Hand back the first row's region, and sign.
  show();
  const auto freed = hud.peace.rows[0].region;
  expect(peace_card_click(hud, world, "FRA", hud.peace.rows[0].back_btn), "a region is given back");
  show();
  const auto terms = peace_card_terms(hud, world, "FRA");
  auto menu = country_menu_entries(world, "FRA");
  const auto* menu_peace = entry(menu, A::MakePeace);
  expect(menu_peace && menu_peace->enabled, "the country menu can sign too");
  expect(offer_peace_card(hud, world, "FRA").starts_with("Peace signed. "), "peace is signed");
  expect(owner(freed) == "FRA" && !world.at_war("USA", "FRA"), "the region goes back");
  for (const auto& id : terms.ceded) expect(owner(id) == "USA", "ceded land stays");
  show();
  expect(!on(hud.peace.panel), "the card leaves with the war");

  // A losing player is not made to sign land away by one click.
  expect(world.set_war("USA", "FRA", true), "war starts again");
  world.find_country("FRA")->inertia.war_exhaustion = 0.0;
  world.find_country("FRA")->army_strength = 500.0;
  const auto lost = take("FRA", "USA", 2);
  show();
  expect(peace_card_terms(hud, world, "FRA").ceded.empty(), "own land is not offered unasked");
  expect(!on(hud.peace_btn) && on(hud.peace.best_btn), "their price is one click away");
  menu = country_menu_entries(world, "FRA");
  const auto* blocked = entry(menu, A::MakePeace);
  expect(blocked && !blocked->enabled &&
             blocked->detail == "No, it wants to keep 2 of your regions",
         "the country menu names the price and does not sign");
  (void)peace_card_click(hud, world, "FRA", hud.peace.best_btn);
  show();
  expect(on(hud.peace_btn), "their price can be paid");
  (void)offer_peace_card(hud, world, "FRA");
  for (const auto& id : lost) expect(owner(id) == "FRA", "paid with the land they took");
}

/// Belgium against the Netherlands, then a crisis between two others.
void test_crisis_card() {
  const std::string data = GSG_DATA_ROOT_DIR;
  const auto loaded = gsg::data::load_world(data + "/world/roster/countries.gsd",
                                            data + "/world/roster/regions.gsd");
  gsg::Simulation sim{};
  sim.load_world_data(*loaded.world);
  auto& world = sim.world();
  (void)world.seed_starting_programs({});
  expect(world.set_player_country("BEL"), "player country is set");
  auto& f = world.forces();
  f.set_counters(1, 1, 400);
  world.find_country("BEL")->treasury = 1.0e9;
  world.find_country("BEL")->government.political_capital = 3.0;

  auto hud = gsg::ui::build_play_hud(1280, 720);
  std::optional<PlaceSelection> none;
  CrisisFocus focus;
  refresh_crisis_card(hud, world, none, focus);
  expect(!hud.crisis.on, "no card in a calm world");
  expect(!refresh_crisis_notice(hud, world), "no tag either");

  f.crises().push_back({1, "HRV", "SVN", gsg::WarReason::Opportunism, 400, 460, 1.0});
  refresh_crisis_card(hud, world, none, focus);
  expect(hud.crisis.on && focus.shown == 1, "someone else's crisis can be seen");
  expect(!refresh_crisis_notice(hud, world), "but does not raise the tag");

  f.crises().push_back({2, "NLD", "BEL", gsg::WarReason::BorderHostility, 400, 460, 1.0});
  expect(new_threat_since(world, 399) && !new_threat_since(world, 400),
         "a new threat is noticed once");
  refresh_crisis_card(hud, world, none, focus);
  expect(focus.shown == 2 && focus.others.size() == 1, "a threat against the player comes first");
  expect(refresh_crisis_notice(hud, world) && hud.notice_is_crisis, "and raises the tag");
  expect(hud.ui.find(hud.crisis.title)->text == "Netherlands threatens you", "it says who");

  // The list switches crisis, and the tag leads back.
  expect(click_crisis_card(hud, world, none, focus, hud.crisis.others[0]), "the list is clickable");
  expect(focus.shown == 1, "it opens the other crisis");
  focus_on_threat(world, none, focus);
  refresh_crisis_card(hud, world, none, focus);
  expect(focus.shown == 2, "the tag leads to the threat");

  const double before = f.crises()[1].grievance;
  expect(click_crisis_card(hud, world, none, focus, hud.crisis.actions[0][0].button),
         "talks can be held");
  expect(f.crises()[1].grievance < before, "talks ease the crisis");
  expect(!focus.reply.empty() && hud.ui.find(hud.crisis.reply)->text == focus.reply,
         "the card says how it went");
  expect(!hud.ui.find(hud.crisis.actions[0][0].button)->visible, "one round at a time");
  expect(!click_crisis_card(hud, world, none, focus, hud.menu_btn), "other buttons are not ours");

  // With no army ready to march they are bluffing, and calling it settles it.
  expect(click_crisis_card(hud, world, none, focus, hud.crisis.actions[1][1].button),
         "the bluff can be called");
  expect(!gsg::find_crisis(world, 2) && focus.shown == 1, "the crisis is settled");
  expect(refresh_crisis_notice(hud, world) && !hud.notice_is_crisis, "the tag says how it ended");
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
  test_crisis_card();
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
  gsg::seed_starting_forces(sim.world());
  test_market(sim.world());
  test_offers(sim.world());
  test_politics_line(sim.world());
  (void)sim.world().seed_starting_programs({});
  test_peace_card(sim.world());
  if (g_failed != 0) {
    std::cerr << g_failed << " assertion(s) failed\n";
    return 1;
  }
  std::cout << "all game page tests passed\n";
  return 0;
}
