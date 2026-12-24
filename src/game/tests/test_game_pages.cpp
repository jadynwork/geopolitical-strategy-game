// Page contents that need a live world: the country menu, the start screens and
// the politics line.
#include "gsg/data/loader.hpp"
#include "gsg/game/market.hpp"
#include "gsg/game/menus.hpp"
#include "gsg/game/play_pages.hpp"
#include "gsg/sim/equipment.hpp"
#include "gsg/sim/market.hpp"
#include "gsg/sim/missiles.hpp"
#include "gsg/sim/reputation.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/sim/vehicle_design.hpp"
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

/// Bought missiles are launched from the country menu.
void test_missiles(gsg::WorldState world) {
  const std::string data = GSG_DATA_ROOT_DIR;
  world.forces().set_map(gsg::load_region_map(data + "/world/roster/region_geo.csv"));
  const auto line = [](const std::vector<gsg::ui::CountryMenuEntry>& all, int which) {
    const auto it = std::find_if(all.begin(), all.end(), [&](const auto& e) {
      return e.action == k_launch_action + which;
    });
    return it == all.end() ? nullptr : &*it;
  };
  std::string mexican;
  for (const auto& r : world.regions()) {
    if (r.country == "MEX" && r.name == "Chihuahua") mexican = r.id;
  }
  expect(!mexican.empty(), "a region next to the player");
  expect(!line(country_menu_entries(world, "MEX", mexican), 0), "no missiles, no line");
  expect(gsg::add_to_arsenal(world, "USA", "smart_missiles", 3, true), "missiles arrive");
  auto menu = country_menu_entries(world, "MEX", mexican);
  expect(line(menu, 0) && !line(menu, 0)->enabled && line(menu, 0)->detail == "Only in war",
         "in peace it says what they need");
  expect(world.set_war("USA", "MEX", true), "war starts");
  menu = country_menu_entries(world, "MEX", mexican);
  expect(line(menu, 0) && line(menu, 0)->enabled &&
             line(menu, 0)->detail == "At Chihuahua, 3 ready" && !line(menu, 1),
         "in war they can be launched at the state clicked on");
  menu = country_menu_entries(world, "MEX");
  expect(!line(menu, 0)->enabled && line(menu, 0)->detail == "Right-click a state to aim",
         "without a state it asks for one");
  const auto reply = launch_from_menu(world, k_launch_action, mexican);
  expect(reply.done && reply.text.starts_with("Hit ") &&
             gsg::arsenal_sets(world, "USA", "smart_missiles") == 2,
         "the launch says what it hit");

  // An enemy on the player's own land can be aimed at too.
  gsg::borders::LookupResult place;
  place.found = place.has_region = true;
  place.iso = "USA";
  for (auto& r : world.regions()) {
    if (r.country == "USA" && place.region_id.empty()) {
      place.region_id = r.id;
      expect(menu_country(world, place).empty(), "no menu for one's own land");
      r.country = "MEX";
    }
  }
  expect(menu_country(world, place) == "MEX", "unless the enemy holds it");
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

  // Goods: one click moves them and the money. The player is short of food.
  for (auto& r : world.regions()) {
    if (r.country == "USA") r.food /= 3.0;
  }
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

  // A vehicle somebody designed is a row on the card of its type.
  const auto design =
      gsg::design_spec("CHN", {gsg::UnitKind::Tank, gsg::k_generation_modern, 5, 3, 2}, 1);
  world.forces().designs().push_back({design.id, "CHN", 1.0, false});
  focus.item = 2;
  refresh_market(hud, world, focus);
  expect(text(page.items[2].name) == "Modern tanks" &&
             text(page.rows[0].what).starts_with("3 x " + design.name + ", +"),
         "the best design heads the list");
  expect(click_market(world, focus, {W::Row, 0}).starts_with("Ordered 3 sets of " + design.name),
         "and can be ordered");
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
    expect(menu.resume == gsg::ui::k_invalid_id, "nothing to continue before a game");
    const auto open = build_main_menu(w, h, /*game_open=*/true);
    const auto* status = open.ui.find(open.status);
    expect(open.ui.find(open.resume) && status &&
               (status->bounds.y + status->bounds.height) * scale <= h,
           "with a game open the menu offers Continue and still fits");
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

/// The Intelligence topic, from building a network to hearing how an operation
/// went.
void test_intel_card() {
  namespace ui = gsg::ui;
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
  auto hud = ui::build_play_hud(1280, 720);
  std::optional<PlaceSelection> none;
  PlaceSelection picked;
  picked.place.found = true;
  picked.place.iso = "NLD";
  const std::optional<PlaceSelection> dutch = picked;
  const auto& card = hud.topic_card;
  const auto text = [&](ui::WidgetId id) { return hud.ui.find(id)->text; };
  IntelFocus focus;

  expect(!click_intel(hud, world, focus, card.actions[0].button), "nothing to click yet");
  expect(click_intel(hud, world, focus, hud.topic_buttons[1]) &&
             hud.topic == ui::DiploTopic::Intelligence,
         "the strip opens the topic");
  refresh_intel(hud, world, none, focus);
  expect(text(card.title) == "Intelligence" && focus.orders.empty(), "the service, no orders");
  refresh_intel(hud, world, dutch, focus);
  expect(text(card.title) == "Netherlands" && focus.orders.size() == 1, "one thing to do");
  expect(click_intel(hud, world, focus, card.actions[0].button) &&
             gsg::find_network(world, "BEL", "NLD"),
         "the button builds a network");
  refresh_intel(hud, world, dutch, focus);
  expect(text(card.reply) == focus.reply && !focus.reply.empty(), "the card answers");
  expect(focus.orders.size() == 5 && !hud.ui.find(card.actions[2].button)->visible,
         "operations wait for reach");

  // Early warning, then an operation and its news.
  world.espionage().networks[0].reach = 0.6;
  f.grievances().push_back({"NLD", "BEL", gsg::WarReason::BorderHostility, 0.5});
  refresh_intel(hud, world, dutch, focus);
  expect(text(card.lines[0].text) == "They are preparing a crisis: about 60 days",
         "a network warns before the crisis");
  expect(!refresh_intel_notice(hud, world), "no news yet");
  ui::set_play_tab(hud, ui::PlayTab::Diplomacy);
  expect(hud.ui.find(card.actions[2].button)->visible, "sabotage is open");
  expect(click_intel(hud, world, focus, card.actions[2].button) &&
             world.espionage().networks[0].op == gsg::SpyOp::Sabotage,
         "the third button sabotages");
  refresh_intel(hud, world, dutch, focus);
  expect(focus.orders.size() == 1, "busy agents take no more orders");
  f.set_counters(1, 1, 460);
  gsg::apply_espionage_day(world);
  expect(!world.espionage().reports.empty() && refresh_intel_notice(hud, world),
         "the tag says how it went");
  refresh_intel(hud, world, none, focus);
  expect(text(card.meters[2].label) == "Netherlands", "the overview lists the network");
}

/// The Nuclear topic: a program, a warning, and the two clicks a strike takes.
void test_nuclear_card() {
  namespace ui = gsg::ui;
  const std::string data = GSG_DATA_ROOT_DIR;
  const auto loaded = gsg::data::load_world(data + "/world/roster/countries.gsd",
                                            data + "/world/roster/regions.gsd");
  gsg::Simulation sim{};
  sim.load_world_data(*loaded.world);
  auto& world = sim.world();
  (void)world.seed_starting_programs({});
  expect(world.set_player_country("DEU"), "player country is set");
  world.forces().set_counters(1, 1, 400);
  auto* me = world.find_country("DEU");
  me->treasury = 1.0e9;
  me->government.political_capital = 9.0;
  me->inertia.industrial_depth = 0.6;
  auto hud = ui::build_play_hud(1280, 720);
  std::optional<PlaceSelection> none;
  PlaceSelection picked;
  picked.place.found = true;
  picked.place.iso = "FRA";
  const std::optional<PlaceSelection> french = picked;
  const auto& card = hud.topic_card;
  const auto text = [&](ui::WidgetId id) { return hud.ui.find(id)->text; };
  using Order = NuclearFocus::Order;
  NuclearFocus focus;
  ui::set_diplo_topic(hud, ui::DiploTopic::Nuclear);
  refresh_nuclear(hud, world, none, focus);
  expect(text(card.meters[1].label) == "Russia" && text(card.meters[1].value) == "4,400",
         "the largest arsenal leads the list");
  expect(focus.orders == std::vector<Order>{Order::Start}, "a program can start");
  expect(click_nuclear(hud, world, focus, card.actions[0].button) &&
             gsg::find_arsenal(world, "DEU"),
         "the button starts it");
  refresh_nuclear(hud, world, none, focus);
  expect(text(card.meters[1].label) == "Your program" && !focus.reply.empty(), "it has a meter");
  expect(!refresh_nuclear_notice(hud, world), "and stays secret");

  for (auto& a : world.nuclear().arsenals) {
    if (a.country == "DEU") a = {"DEU", 50.0, gsg::NuclearPosture::Hold, 0.0, false, true};
  }
  refresh_nuclear(hud, world, french, focus);
  expect(text(card.title) == "France" && focus.orders == std::vector<Order>{Order::Warn},
         "no strike in peace");
  expect(world.set_war("DEU", "FRA", true), "war starts");
  refresh_nuclear(hud, world, french, focus);
  expect(focus.orders.size() == 2 && text(card.actions[1].effect) == "They will answer in kind",
         "it says who answers");
  expect(click_nuclear(hud, world, focus, card.actions[1].button) &&
             world.nuclear().events.empty(),
         "one click launches nothing");
  refresh_nuclear(hud, world, french, focus);
  expect(text(card.actions[1].button) == "Confirm the strike", "it asks again");
  refresh_nuclear(hud, world, none, focus);
  refresh_nuclear(hud, world, french, focus);
  expect(text(card.actions[1].button) == "Launch a nuclear strike", "looking away calls it off");
  (void)click_nuclear(hud, world, focus, card.actions[1].button);
  refresh_nuclear(hud, world, french, focus);
  (void)click_nuclear(hud, world, focus, card.actions[1].button);
  expect(world.nuclear().events.size() == 2 && refresh_nuclear_notice(hud, world),
         "the second click launches, and the world hears");
}

/// The UN, IMF topic: a case, a vote the player lobbies, sanctions, a loan.
void test_bodies_card() {
  namespace ui = gsg::ui;
  const std::string data = GSG_DATA_ROOT_DIR;
  const auto loaded = gsg::data::load_world(data + "/world/roster/countries.gsd",
                                            data + "/world/roster/regions.gsd");
  gsg::Simulation sim{};
  sim.load_world_data(*loaded.world);
  auto& world = sim.world();
  (void)world.seed_starting_programs({});
  expect(world.set_player_country("DEU"), "player country is set");
  auto* me = world.find_country("DEU");
  me->treasury = 1.0e9;
  me->government.political_capital = 9.0;
  auto hud = ui::build_play_hud(1280, 720);
  const std::optional<PlaceSelection> none;
  PlaceSelection picked;
  picked.place.found = true;
  picked.place.iso = "IRN";
  const std::optional<PlaceSelection> iran = picked;
  const auto& card = hud.topic_card;
  const auto text = [&](ui::WidgetId id) { return hud.ui.find(id)->text; };
  using Order = BodiesFocus::Order;
  BodiesFocus focus;
  ui::set_diplo_topic(hud, ui::DiploTopic::Bodies);
  refresh_bodies(hud, world, none, focus);
  expect(text(card.title) == "UN Security Council" && text(card.seats[4].text) == "USA",
         "the overview shows the council");
  expect(text(card.meters[0].value) == "None" && focus.orders == (std::vector<Order>{Order::Run, Order::Loan}),
         "a clean country can run for a seat");
  expect(!refresh_bodies_notice(hud, world), "nothing to tell yet");
  refresh_bodies(hud, world, iran, focus);
  expect(focus.orders.empty() && text(card.meters[0].note) == "They have done nothing wrong",
         "no case, nothing to ask for");

  gsg::NuclearEvent strike;
  strike.kind = gsg::NuclearEventKind::Struck;
  strike.country = "IRN";
  strike.target = "ISR";
  world.nuclear().events.push_back(strike);
  refresh_bodies(hud, world, iran, focus);
  expect(focus.orders == (std::vector<Order>{Order::Condemn, Order::Sanction, Order::Authorise}) &&
             text(card.meters[2].note) == "Passes",
         "with one it says how each vote would go");
  expect(click_bodies(hud, world, focus, card.actions[1].button) && world.bodies().floor.size() == 1,
         "the button brings it to the council");
  refresh_bodies(hud, world, none, focus);
  expect(text(card.title) == "Sanctions on Iran" && text(card.meters[0].label) == "Votes for",
         "the overview turns to the vote");
  world.forces().set_counters(1, 1, gsg::WorldBodiesParams::k_floor_days);
  gsg::apply_world_bodies_day(world);
  expect(refresh_bodies_notice(hud, world), "the player is told to join");
  refresh_bodies(hud, world, iran, focus);
  expect(!focus.orders.empty() && focus.orders.back() == Order::Join, "and can on the card");
  expect(click_bodies(hud, world, focus, card.actions[focus.orders.size() - 1].button) &&
             world.sanctioning("DEU", "IRN"),
         "the button joins them");

  me->treasury = 0.0;
  refresh_bodies(hud, world, none, focus);
  expect(focus.orders.back() == Order::Loan &&
             click_bodies(hud, world, focus, card.actions[focus.orders.size() - 1].button) &&
             me->treasury > 0.0,
         "a country in need gets its loan");
  me->spending_level = 0.9;
  refresh_bodies(hud, world, none, focus);
  expect(text(card.meters[1].label) == "IMF loan" &&
             text(card.meters[1].note) == "Taxes 50% or more, spending 45% or less",
         "the terms show when they are not met");
}

/// Reputation on the overview, and the price of an unprovoked war.
void test_reputation(gsg::WorldState& world) {
  auto hud = gsg::ui::build_play_hud(1280, 720);
  const std::optional<PlaceSelection> none;
  refresh_diplomacy(hud, world, none);
  const auto value = [&] { return hud.ui.find(hud.diplo_reputation.value)->text; };
  expect(value() == "Clean", "a new game starts with a clean name");
  gsg::record_deed(world, "USA", gsg::Deed::AttackedPartner, "CAN");
  refresh_diplomacy(hud, world, none);
  expect(value() == "Distrusted" &&
             hud.ui.find(hud.diplo_reputation.note)->text == "Attacked a partner",
         "it says what was done");
  world.reputation().records.clear();
  const auto menu = country_menu_entries(world, "DEU");
  expect(entry(menu, gsg::DiploAction::DeclareWar)->detail == "Ends trade, hurts your reputation",
         "the menu warns first");
}

/// Text the player has to read is whole, stays long enough, and leads somewhere.
void test_messages(gsg::WorldState& world, const gsg::data::WorldData& roster) {
  namespace ui = gsg::ui;
  auto hud = ui::build_play_hud(1280, 720);
  const auto text = [&](ui::WidgetId id) { return hud.ui.find(id)->text; };
  const auto hidden = [&](ui::WidgetId id) {
    return std::find(hud.content_hidden.begin(), hud.content_hidden.end(), id) !=
           hud.content_hidden.end();
  };

  // At month speed a result used to go after a thirtieth of a second.
  ui::SimTimeController time(gsg::CalendarDate{2026, 1, 1});
  time.set_speed_days_per_second(ui::SimTimeController::k_speed_month);
  time.resume();
  refresh_top_bar(hud, world, time);
  (void)hud.ui.set_label_text(hud.message_label, "Game saved");
  refresh_top_bar(hud, world, time);
  for (int day = 0; day < 90; ++day) time.finish_day();
  refresh_top_bar(hud, world, time);
  expect(text(hud.message_label) == "Game saved", "a message stays for seconds, not for a day");
  for (int day = 0; day < 90; ++day) time.finish_day();
  refresh_top_bar(hud, world, time);
  expect(text(hud.message_label).empty(), "and then it goes");

  // Every country's leader reads whole in the narrowest card.
  const StatIndex none;
  ui::set_play_tab(hud, ui::PlayTab::Globe);
  for (const auto& c : roster.countries) {
    std::optional<PlaceSelection> picked(std::in_place);
    picked->place.found = true;
    picked->place.iso = c.id;
    refresh_country_card(hud, world, time, picked, roster, none, none);
    ui::layout_play_hud(hud, 1280, 720);
    for (const auto id : {hud.country.title, hud.country_note, hud.country_leader}) {
      expect(!text(id).ends_with("..."), "cut off for " + c.name + ": " + text(id));
    }
  }

  // The country card's buttons: the price of aid, and no aid to an enemy.
  std::optional<PlaceSelection> france(std::in_place);
  france->place.found = true;
  france->place.iso = "FRA";
  refresh_diplomacy(hud, world, france);
  expect(!hidden(hud.aid_btn) && text(hud.aid_btn).starts_with("Send aid, $"),
         "aid says what it costs");
  (void)world.set_war("USA", "FRA", true);
  refresh_diplomacy(hud, world, france);
  expect(hidden(hud.aid_btn), "no aid to a country you fight");
  (void)world.set_war("USA", "FRA", false);

  // Laws say what happened, and why not.
  auto& gov = world.find_country("USA")->government;
  const auto before = gov;
  const std::string law(gsg::law_catalogue()[0].name);
  gov.political_capital = 10.0;
  expect(change_law(world, 0) == law + " is now law", "a new law is announced");
  expect(change_law(world, 1).ends_with("busy with the last change"), "a refusal gives its reason");
  world.find_country("USA")->government = before;

  // The tag beside the tabs leads to the page its news is about.
  gsg::NuclearEvent found;
  found.day = world.forces().day();
  found.kind = gsg::NuclearEventKind::Exposed;
  found.country = "FRA";
  world.nuclear().events.push_back(found);
  refresh_milestone_notice(hud, world);
  expect(hud.notice_opens && hud.notice_opens->tab == ui::PlayTab::Diplomacy &&
             hud.notice_opens->topic == ui::DiploTopic::Nuclear,
         "nuclear news opens the nuclear topic");
  world.nuclear().events.pop_back();
  ui::set_notice(hud, "");
  expect(!hud.notice_opens, "no tag, no link");
}

}  // namespace

/// Debt in the top bar, what the budget costs in approval, and when it stops
/// the clock.
void test_budget(gsg::WorldState world) {
  auto hud = gsg::ui::build_play_hud(1280, 720);
  auto* c = world.find_country("USA");
  expect(c && c->fiscal.active, "the player's budget has a memory");
  c->macro.cost_scale = c->fiscal.cost_base = 1.0;
  c->macro.revenue_scale = 1.0;
  c->macro.start_debt_ratio = 1.0;
  double gdp = 0.0;
  for (const auto& r : world.regions()) {
    if (r.country == c->id) gdp += r.gdp;
  }
  c->debt = 1.2 * gdp;
  expect(std::abs(debt_to_gdp(world, *c) - 1.2) < 1e-9, "debt is a share of GDP");
  gsg::ui::SimTimeController sim_time(gsg::CalendarDate{2026, 1, 1});
  const double cash = c->treasury;
  c->treasury = -0.6 * gsg::money_per_musd(world, c->id);  // the army's pay on a day without cash
  refresh_top_bar(hud, world, sim_time);
  expect(hud.ui.find(hud.top_stats[0].value)->text == "$0", "no cash is $0, not a small minus");
  c->treasury = cash;
  refresh_top_bar(hud, world, sim_time);
  const auto text = [&](gsg::ui::WidgetId id) { return hud.ui.find(id)->text; };
  expect(text(hud.top_stats[1].name) == "Debt" && text(hud.top_stats[1].value).starts_with("$"),
         "debt is always on screen: " + text(hud.top_stats[1].value));
  expect(debt_tone(*c, 0.5) == gsg::ui::TextStyle::Body &&
             debt_tone(*c, 1.5) == gsg::ui::TextStyle::Bad,
         "debt past the lenders' limit is red");

  c->period = {};
  c->period.debt_repayment = c->debt / (365.0 * 10.0);
  auto lines = debt_outlook_lines(world, *c);
  expect(lines.size() == 2 && lines[0].name == "Lenders step in at" && lines[0].value == "110%" &&
             lines[1].value == "10 years",
         "the debt card says when lenders step in and when it is paid off");
  c->period.borrowing = 2.0 * c->period.debt_repayment;
  expect(debt_outlook_lines(world, *c).size() == 1, "a growing debt is never paid off");

  expect(approval_budget_lines(*c).empty(), "an unchanged budget angers nobody");
  expect(!refresh_budget_notice(hud, world), "nothing to tell yet");
  c->tax_rate += 0.2;
  c->spending_level = 0.2;
  lines = approval_budget_lines(*c);
  expect(lines.size() == 2 && lines[0].name == "Higher taxes" && lines[0].value.starts_with("-") &&
             lines[1].name == "Service cuts",
         "taxes and cuts are listed with what they cost");

  const auto day = world.forces().day();
  LenderWatch lenders;
  const auto before = budget_trouble(world);
  expect(!before.forced_cuts && before.strikes == 0 && !budget_needs_player(world, day, before, lenders),
         "time runs on");
  for (auto& r : world.regions()) {
    if (r.country == c->id) r.unrest = gsg::EconomyParams::k_rebellion_unrest_threshold;
  }
  expect(budget_needs_player(world, day, before, lenders), "the first strikes stop the clock");
  expect(!budget_needs_player(world, day, budget_trouble(world), lenders), "but only once");
  expect(refresh_budget_notice(hud, world) &&
             text(hud.notice_label).starts_with("Strikes over taxes and cuts"),
         "strikes are on the tag");
  const auto striking = budget_trouble(world);
  c->macro.cost_scale = 0.998;
  expect(!budget_needs_player(world, day, striking, lenders), "nobody notices a cut to 99.8%");
  c->macro.cost_scale = 0.99;
  expect(budget_needs_player(world, day, striking, lenders), "the first cuts stop the clock");
  // At the limit, lenders cut a little and give it back. That is no news.
  const auto lender_day = [&](std::uint64_t at, double share) {
    const auto was = budget_trouble(world);
    auto& forces = world.forces();
    forces.set_counters(forces.next_company_id(), forces.next_engagement_id(), at);
    c->macro.cost_scale = share;
    return budget_needs_player(world, at, was, lenders);
  };
  expect(!lender_day(day + 30, 1.0) && !lender_day(day + 60, 0.99) && !lender_day(day + 90, 0.9),
         "but not each time they come back within months");
  expect(!lender_day(day + 120, 1.0) && lender_day(day + 300, 0.97), "after a long rest they are news");
  (void)lender_day(day, 0.8);
  expect(refresh_budget_notice(hud, world) &&
             text(hud.notice_label) == "Debt is too high: lenders cut services to 80%",
         "forced cuts are on the tag: " + text(hud.notice_label));
  world.forces().summaries()[c->id].unpaid01 = 0.2;
  expect(refresh_budget_notice(hud, world) &&
             text(hud.notice_label) == "Debt is too high: lenders cut services and army pay to 80%",
         "and so is the army's missing pay: " + text(hud.notice_label));
  world.forces().summaries()[c->id].unpaid01 = 0.0;
  const auto held = budget_trouble(world);
  world.push_politics_event({day, c->id, gsg::PoliticsEventKind::ElectionLost, 0.3, true});
  expect(budget_needs_player(world, day, held, lenders), "so does a lost vote");
  expect(refresh_budget_notice(hud, world) &&
             text(hud.notice_label) == "You were voted out: taxes and cuts are undone",
         "a lost vote says what it undid");
}

int main() {
  const std::string data = GSG_DATA_ROOT_DIR;
  (void)gsg::text::load_font_file((data + "/fonts/Inter-Variable.ttf").c_str());
  test_start_screens();
  test_crisis_card();
  test_intel_card();
  test_nuclear_card();
  test_bodies_card();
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
  test_reputation(sim.world());
  gsg::seed_starting_forces(sim.world());
  test_missiles(sim.world());
  test_market(sim.world());
  test_offers(sim.world());
  test_politics_line(sim.world());
  (void)sim.world().seed_starting_programs({});
  test_peace_card(sim.world());
  test_messages(sim.world(), *loaded.world);
  expect(sim.world().set_player_country("USA"), "player country is set again");
  test_budget(sim.world());
  if (g_failed != 0) {
    std::cerr << g_failed << " assertion(s) failed\n";
    return 1;
  }
  std::cout << "all game page tests passed\n";
  return 0;
}
