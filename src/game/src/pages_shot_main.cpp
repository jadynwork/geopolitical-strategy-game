// Draws each play page of a new game to a PPM, the same way the game window
// does, so page layout can be checked without Windows:
//   gsg_pages_shot <out_dir> [country_id] [days] [width] [height] [selected_id] [threat_from] [taken] [lost]
// `selected_id` is a country picked on the globe (Map and Diplomacy pages), "-"
// for none. `threat_from` opens a crisis: that country threatens the player,
// "-" for none. With `taken` or `lost`, the player and `selected_id` are at war
// and hold that many of each other's regions, which fills the peace card.
// The Market page is drawn once for each aisle, buying and selling, and the
// GSG_SHOT_PARTNERS environment variable lists countries to sign a trade
// agreement with first ("DEU,ITA"), or to ally with ("+DEU").
// GSG_SHOT_MISSILES=1 puts missiles in the depots and draws the Map page with
// the country menu open on `selected_id`, before and after a launch.
// The Map page is drawn once more with the newest offer from an AI country on
// it, when one is open.
#include "gsg/data/loader.hpp"
#include "gsg/data/statistics.hpp"
#include "gsg/draw/image.hpp"
#include "gsg/draw/paint.hpp"
#include "gsg/draw/ppm.hpp"
#include "gsg/game/play_pages.hpp"
#include "gsg/sim/diplomacy.hpp"
#include "gsg/sim/equipment.hpp"
#include "gsg/sim/forces.hpp"
#include "gsg/sim/missiles.hpp"
#include "gsg/sim/settlement.hpp"
#include "gsg/sim/simulation.hpp"
#include "gsg/sim/vehicle_design.hpp"
#include "gsg/text/icons.hpp"
#include "gsg/text/raster.hpp"
#include "gsg/ui/play_hud.hpp"
#include "gsg/ui/sim_time.hpp"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <sstream>
#include <string>

using namespace gsg::game;

int main(int argc, char** argv) {
  namespace fs = std::filesystem;
  if (argc < 2) {
    std::fprintf(stderr, "usage: %s <out_dir> [country_id] [days] [width] [height] [selected_id] [threat_from] [taken] [lost]\n", argv[0]);
    return 2;
  }
  const fs::path out_dir = argv[1];
  const std::string country = argc > 2 ? argv[2] : "USA";
  const int days = argc > 3 ? std::atoi(argv[3]) : 60;
  const int width = argc > 4 ? std::atoi(argv[4]) : 1600;
  const int height = argc > 5 ? std::atoi(argv[5]) : 900;
  const fs::path data = GSG_DATA_ROOT_DIR;
  const std::string world_dir = (data / "world" / "roster").string();
  (void)gsg::text::load_font_file((data / "fonts" / "Inter-Variable.ttf").string().c_str());
  (void)gsg::text::load_icon_font_file((data / "fonts" / "tabler-icons-subset.ttf").string().c_str());

  const auto loaded = gsg::data::load_world(world_dir + "/countries.gsd", world_dir + "/regions.gsd");
  if (!loaded.ok() || !loaded.world) {
    std::fprintf(stderr, "could not load the world roster\n");
    return 1;
  }
  const auto& roster = *loaded.world;
  gsg::SimulationConfig cfg{};
  cfg.start_paused = true;
  gsg::Simulation sim{cfg};
  sim.load_world_data(roster);
  std::string stats_error;
  const auto rows = gsg::data::load_statistics_file(
      (data / "world" / "statistics" / "indicators.csv").string(), stats_error);
  if (stats_error.empty()) (void)sim.world().seed_external_sector(rows);
  (void)sim.world().seed_starting_programs(stats_error.empty() ? rows
                                                               : std::vector<gsg::data::StatRow>{});
  if (!sim.world().set_player_country(country)) {
    std::fprintf(stderr, "unknown country %s\n", country.c_str());
    return 1;
  }
  sim.world().forces().set_map(gsg::load_region_map(world_dir + "/region_geo.csv"));
  (void)sim.world().seed_goods_output(*sim.world().forces().map());
  gsg::seed_starting_forces(sim.world());
  gsg::ui::SimTimeController sim_time(cfg.start_date);

  gsg::ui::PlayHud hud = gsg::ui::build_play_hud(width, height);
  PlayerGraphs graphs = make_player_graphs();
  for (auto& graph : graphs) {
    graph.panel = hud.ui.add_panel({0, 0, 0, 0}, 20);
    graph.label = hud.ui.add_label(0, 0, graph.name, 21, gsg::ui::TextStyle::Muted);
  }
  CausePanels causes = make_cause_panels(hud.ui);
  reset_player_graphs(graphs, sim.world());
  // GSG_SHOT_BUDGET=tax,spending,programs moves the player's sliders on day
  // one (0 to 1 each), to show what a hard budget looks like later on.
  if (const char* budget = std::getenv("GSG_SHOT_BUDGET")) {
    double tax = 0.5, spending = 0.5, programs = 0.25;
    char comma = 0;
    std::stringstream(budget) >> tax >> comma >> spending >> comma >> programs;
    auto& world = sim.world();
    (void)world.set_tax_rate(country, tax);
    (void)world.set_spending_level(country, spending);
    for (const auto field : {DecisionField::Infrastructure, DecisionField::Education,
                             DecisionField::Healthcare, DecisionField::Welfare}) {
      (void)apply_decision_value(world, country, field, programs);
    }
  }
  for (int d = 0; d < days; ++d) {
    const auto month = sim.clock().current_date().month;
    sim.world().advance_day(sim.rng());
    sample_player_graphs(graphs, sim.world(), true);
    sim.clock().tick_one_day();
    if (sim.clock().current_date().month != month) sim.world().apply_ai_governments();
  }
  sim_time.clock().set_state(sim.clock().current_date(), sim.clock().day_index(),
                             sim.clock().paused(), sim.clock().speed());

  const auto debt_index = load_stat_index(world_dir, "gov_gross_debt_pct_gdp");
  const auto gdp_pc_index = load_stat_index(world_dir, "gdp_per_capita_usd");
  std::optional<PlaceSelection> selection;
  if (argc > 7 && std::string(argv[7]) != "-" && !gsg::crisis_against(sim.world(), country)) {
    auto& forces = sim.world().forces();
    const auto today = forces.day();
    forces.crises().push_back({1, argv[7], country, gsg::WarReason::Opportunism, today,
                               today + gsg::ForcesParams::k_crisis_days, 1.0});
  }
  if (argc > 6 && std::string(argv[6]) != "-") {
    selection.emplace();
    selection->place.found = true;
    selection->place.iso = argv[6];
    for (const auto& region : sim.world().regions()) {
      if (region.country == selection->place.iso) {
        selection->place.has_region = true;
        selection->place.region_id = region.id;
        break;
      }
    }
  }
  if (const char* partners = std::getenv("GSG_SHOT_PARTNERS")) {
    std::stringstream list(partners);
    for (std::string id; std::getline(list, id, ',');) {
      if (id.starts_with('+')) {
        (void)gsg::form_alliance(sim.world(), country, id.substr(1));
      } else {
        (void)sim.world().set_trade_pact(country, id, true);
      }
    }
  }
  // GSG_SHOT_DESIGNS=1 gives some countries, the player's first, finished
  // vehicle designs to trade.
  if (std::getenv("GSG_SHOT_DESIGNS")) {
    const auto add = [&](const std::string& owner, gsg::UnitKind unit, int firepower, int armor,
                         int speed) {
      const auto spec = gsg::design_spec(
          owner, {unit, gsg::k_generation_modern, firepower, armor, speed}, 1);
      sim.world().forces().designs().push_back({spec.id, owner, 1.0, false});
    };
    add(country, gsg::UnitKind::Tank, 5, 3, 2);
    add("KOR", gsg::UnitKind::Tank, 4, 3, 3);
    add("DEU", gsg::UnitKind::Tank, 3, 5, 1);
    add("CHN", gsg::UnitKind::Tank, 3, 4, 3);
    add("CHN", gsg::UnitKind::Mechanized, 3, 3, 4);
  }
  // GSG_SHOT_DEALS=1 orders tanks and hires a company, to show them agreed.
  if (std::getenv("GSG_SHOT_DEALS")) {
    MarketFocus shop;
    shop.item = 2;
    using W = gsg::ui::MarketClick::What;
    (void)click_market(sim.world(), shop, {W::Row, 0});
    shop.aisle = MarketAisle::Troops;
    (void)click_market(sim.world(), shop, {W::Row, 0});
  }
  // A spy network a year into its work, so the Intelligence topic has one.
  if (selection && gsg::start_network(sim.world(), country, selection->place.iso).done) {
    sim.world().espionage().networks.back().reach = 0.5;
  }
  // And a weapons program found out, so the UN has a case to hear.
  if (selection) {
    gsg::NuclearEvent found;
    found.day = sim.world().forces().day();
    found.kind = gsg::NuclearEventKind::Exposed;
    found.country = selection->place.iso;
    sim.world().nuclear().events.push_back(found);
    gsg::record_deed(sim.world(), selection->place.iso, gsg::Deed::SecretWeapons, {});
  }
  if (argc > 8 && selection) {
    auto& world = sim.world();
    const std::string enemy = argv[6];
    (void)gsg::declare_war(world, country, enemy);
    const auto take = [&](const std::string& captor, const std::string& from, int count) {
      for (auto& r : world.regions()) {
        if (count > 0 && r.country == from && gsg::occupied_from(world, r.id).empty()) {
          (void)gsg::capture_region(world, r, captor);
          --count;
        }
      }
    };
    take(country, enemy, std::atoi(argv[8]));
    take(enemy, country, argc > 9 ? std::atoi(argv[9]) : 0);
    for (int d = 0; d < 120; ++d) gsg::apply_forces_day(world);
  }
  fs::create_directories(out_dir);
  using gsg::ui::DiploTopic;
  struct Page {
    gsg::ui::PlayTab tab;
    const char* name;
    DiploTopic topic = DiploTopic::Relations;
    bool picked = true;  ///< with the picked country, or without one
  };
  const Page pages[] = {
      {gsg::ui::PlayTab::Policy, "policy"},
      {gsg::ui::PlayTab::Military, "military"},
      {gsg::ui::PlayTab::Trade, "market"},
      {gsg::ui::PlayTab::Diplomacy, "diplomacy"},
      {gsg::ui::PlayTab::Diplomacy, "diplomacy_own", DiploTopic::Relations, false},
      {gsg::ui::PlayTab::Diplomacy, "intelligence", DiploTopic::Intelligence},
      {gsg::ui::PlayTab::Diplomacy, "intelligence_own", DiploTopic::Intelligence, false},
      {gsg::ui::PlayTab::Diplomacy, "nuclear", DiploTopic::Nuclear},
      {gsg::ui::PlayTab::Diplomacy, "nuclear_own", DiploTopic::Nuclear, false},
      {gsg::ui::PlayTab::Diplomacy, "bodies", DiploTopic::Bodies},
      {gsg::ui::PlayTab::Diplomacy, "bodies_own", DiploTopic::Bodies, false},
      {gsg::ui::PlayTab::Diplomacy, "bodies_vote", DiploTopic::Bodies},
      {gsg::ui::PlayTab::Globe, "overview"},
  };
  const auto picked_country = selection;
  int failed = 0;
  CrisisFocus crisis_focus;
  bool offer_drawn = false;
  MarketFocus market_focus;
  market_focus.partner = selection ? selection->place.iso : "";
  IntelFocus intel_focus;
  NuclearFocus nuclear_focus;
  BodiesFocus bodies_focus;
  for (const auto& [tab, name, topic, picked] : pages) {
    selection = picked ? picked_country : std::nullopt;
    if (selection && std::string_view(name) == "bodies_vote") {
      (void)gsg::propose_resolution(sim.world(), country, selection->place.iso,
                                    gsg::ResolutionKind::Condemn);
    }
    gsg::ui::set_diplo_topic(hud, topic);
    gsg::ui::set_play_tab(hud, tab);
    refresh_top_bar(hud, sim.world(), sim_time);
    refresh_country_card(hud, sim.world(), sim_time, selection, roster, debt_index, gdp_pc_index);
    refresh_player_badge(hud, sim.world());
    refresh_milestone_notice(hud, sim.world());
    refresh_policy_rows(hud, sim.world());
    refresh_diplomacy(hud, sim.world(), selection);
    refresh_intel(hud, sim.world(), selection, intel_focus);
    refresh_nuclear(hud, sim.world(), selection, nuclear_focus);
    refresh_bodies(hud, sim.world(), selection, bodies_focus);
    refresh_offers(hud, sim.world());
    refresh_crisis_card(hud, sim.world(), selection, crisis_focus);
    refresh_info_cards(hud, sim.world());
    refresh_market(hud, sim.world(), market_focus);
    gsg::ui::layout_play_hud(hud, width, height);
    refresh_cause_panels(causes, hud.ui, sim.world());
    gsg::draw::Image image(width, height);
    image.clear(gsg::draw::Rgba{18, 22, 28, 255});
    show_page_charts(hud, graphs, causes, width);
    gsg::draw::paint_ui(image, hud.ui, gsg::draw::UiTheme{});
    draw_player_graphs(image, hud.ui, graphs);
    const auto path = (out_dir / (std::string(name) + ".ppm")).string();
    if (!gsg::draw::write_ppm(image, path)) {
      std::fprintf(stderr, "could not write %s\n", path.c_str());
      ++failed;
    } else {
      std::printf("%s\n", path.c_str());
    }
    // The Market page once more for each aisle, buying and selling.
    if (tab == gsg::ui::PlayTab::Trade) {
      for (std::size_t aisle = 0; aisle < gsg::ui::k_market_aisles; ++aisle) {
        for (const bool selling : {false, true}) {
          market_focus.aisle = static_cast<MarketAisle>(aisle);
          market_focus.selling = selling;
          // The tanks when they are what there is to see.
          market_focus.item = std::getenv("GSG_SHOT_DESIGNS") && aisle != 1 && aisle != 3 ? 2 : 0;
          if (std::getenv("GSG_SHOT_MISSILES") && aisle == 0 && !selling) market_focus.item = 5;
          refresh_market(hud, sim.world(), market_focus);
          gsg::ui::layout_play_hud(hud, width, height);
          image.clear(gsg::draw::Rgba{18, 22, 28, 255});
          show_page_charts(hud, graphs, causes, width);
          gsg::draw::paint_ui(image, hud.ui, gsg::draw::UiTheme{});
          const auto market_path = (out_dir / ("market" + std::to_string(aisle) +
                                               (selling ? "_sell.ppm" : "_buy.ppm"))).string();
          if (!gsg::draw::write_ppm(image, market_path)) ++failed;
        }
      }
    }
    if (tab == gsg::ui::PlayTab::Globe && selection && std::getenv("GSG_SHOT_MISSILES")) {
      auto& world = sim.world();
      const std::string enemy = selection->place.iso;
      std::string aim;
      for (const auto& item : gsg::k_missile_items) {
        (void)gsg::add_to_arsenal(world, country, item, 3, true);
      }
      for (const auto& r : world.regions()) {
        if (aim.empty() && gsg::missile_blocked(world, country, gsg::k_missile_items[0], r.id) ==
                               gsg::MissileBlock::None) {
          aim = r.id;
        }
      }
      for (const char* file : {"missiles.ppm", "missiles_hit.ppm"}) {
        gsg::draw::Image shot = image;
        gsg::ui::open_country_menu(hud, width / 2, height / 4, width, height, enemy,
                                   world.find_country(enemy)->name,
                                   country_menu_summary(world, enemy),
                                   country_menu_entries(world, enemy, aim));
        gsg::draw::paint_ui(shot, hud.ui, gsg::draw::UiTheme{});
        if (!gsg::draw::write_ppm(shot, (out_dir / file).string())) ++failed;
        const auto reply = launch_from_menu(world, k_launch_action, aim);
        gsg::ui::set_country_menu_result(hud, reply.text, reply.done);
      }
      gsg::ui::close_country_menu(hud);
    }
    const auto& offers = sim.world().offers().open;
    if (tab == gsg::ui::PlayTab::Globe && !offers.empty() && !offer_drawn) {
      offer_drawn = true;
      show_offer(hud, sim.world(), offers.back().id);
      gsg::ui::layout_play_hud(hud, width, height);
      gsg::draw::paint_ui(image, hud.ui, gsg::draw::UiTheme{});
      const auto offer_path = (out_dir / "offer.ppm").string();
      if (!gsg::draw::write_ppm(image, offer_path)) ++failed;
      std::printf("%s\n", offer_path.c_str());
      gsg::ui::close_decision(hud);
    }
  }
  return failed == 0 ? 0 : 1;
}
