// Input on the play screen: time, threats and offers, keys, the HUD's pages
// and pop-ups, and moving the globe (fix log item 27, split out of
// blank_main.cpp). Drawing is in play_draw.cpp.
#include "game_app.hpp"

using namespace gsg::game;

namespace gsg::app {

void GameApp::enter_playing() {
  day_runner.abandon();
  screen = AppScreen::Playing;
  game_open = true;
  lender_watch = {};
  quit_asked.reset();
  gsg::ui::set_prompt(hud, "", "");
  (void)hud.ui.set_label_text(hud.message_label, "");
  diplo_reply = {};
  selection = std::nullopt;
  crisis_focus = {};
  market_focus = {};
  intel_focus = {};
  nuclear_focus = {};
  bodies_focus = {};
  gsg::ui::set_diplo_topic(hud, gsg::ui::DiploTopic::Relations);
  grab_point.reset();
  was_primary_down = false;
  gsg::ui::set_play_tab(hud, gsg::ui::PlayTab::Globe);
  gsg::ui::close_decision(hud);
  resume_after_offer = false;
  reset_player_graphs(player_graphs, sim.world());
  warroom.reset();
  // Fight manually opens the tactical battle layer.
  warroom.set_manual_available(true);
  hover_region.clear();
  // Start on the player's country, with sun + planets visible.
  reset_default_camera(camera);
  clear_highlights();
  const auto& player_id = sim.world().player_country();
  if (!player_id.empty()) {
    apply_player_country_highlight(country_highlight_outline(*startup, player_id),
                                   player_hl_mesh, use_gpu, renderer);
    if (const auto center = country_center_direction(places, player_id)) {
      point_camera_at(camera, *center);
      selection = player_selection(*center, player_id, sim.world());
    }
  }
  sync_sim_time_from_sim(sim_time, sim);
  space_year = 0;
  space_doy = -1;
  space_backdrop_dirty = true;
  borders_need_refresh = true;
  dirty = true;
}

void GameApp::refresh_playing_labels() {
  refresh_top_bar(hud, sim.world(), sim_time);
  refresh_country_card(hud, sim.world(), sim_time, selection, roster,
                    debt_index, gdp_pc_index);
  refresh_player_badge(hud, sim.world());
  refresh_milestone_notice(hud, sim.world());
  refresh_policy_rows(hud, sim.world());
  if (law_hint >= 0) {
    (void)hud.ui.set_label_text(
        hud.laws.summary,
        gsg::law_effect_text(gsg::law_catalogue()[static_cast<std::size_t>(law_hint)]));
  }
  refresh_diplomacy(hud, sim.world(), selection);
  refresh_crisis_card(hud, sim.world(), selection, crisis_focus);
  refresh_intel(hud, sim.world(), selection, intel_focus);
  refresh_nuclear(hud, sim.world(), selection, nuclear_focus);
  refresh_bodies(hud, sim.world(), selection, bodies_focus);
  if (!diplo_reply.text.empty()) {
    const auto* shown = selection && selection->place.found
                            ? find_sim_country(sim.world(), selection->place.iso)
                            : nullptr;
    if (shown && shown->id == diplo_reply.target &&
        sim.world().forces().day() <= diplo_reply.day + 90) {
      (void)hud.ui.set_label_text(hud.diplo_status, diplo_reply.text);
    } else {
      diplo_reply.text.clear();
    }
  }
  refresh_offers(hud, sim.world());
  refresh_info_cards(hud, sim.world());
  refresh_market(hud, sim.world(), market_focus);
  // Place the top bar from the strings just written so a longer frame
  // time cannot sit on top of Regions or the Save button.
  gsg::ui::layout_play_hud(hud, window.width(), window.height());
  refresh_cause_panels(cause_panels, hud.ui, sim.world());
}

void GameApp::toggle_decisions_panel() {
  gsg::ui::set_play_tab(hud, hud.tab == gsg::ui::PlayTab::Policy
                                 ? gsg::ui::PlayTab::Globe
                                 : gsg::ui::PlayTab::Policy);
  gsg::ui::layout_play_hud(hud, window.width(), window.height());
  dirty = true;
}

void GameApp::try_save_game() {
  try {
    sync_sim_from_sim_time(sim, sim_time);
    gsg::save_simulation(sim, k_save_path);
    saved_on = sim.clock().current_date();
    (void)hud.ui.set_label_text(hud.message_label, "Game saved");
  } catch (const std::exception& ex) {
    (void)hud.ui.set_label_text(hud.message_label,
                               std::string("Save failed: ") + ex.what());
  }
  dirty = true;
}

// Right-click country menu: every diplomatic and trade action the player
// has toward a country they do not control, with what each does in a few
// words (country_menu_entries; gsg/sim/diplomacy.hpp holds the rules).
void GameApp::show_country_menu(const std::string& target_id, int mx, int my) {
  const auto& player_id = sim.world().player_country();
  const auto* target = sim.world().find_country(target_id);
  if (player_id.empty() || !target || target_id == player_id) {
    gsg::ui::close_country_menu(hud);
    return;
  }
  gsg::ui::open_country_menu(hud, mx, my, window.width(), window.height(), target_id,
                             display_or_id(target->name, target->id),
                             country_menu_summary(sim.world(), target_id),
                             country_menu_entries(sim.world(), target_id, selected_region()));
  dirty = true;
}

// The state or province last clicked on, empty for none.
std::string GameApp::selected_region() const {
  return selection && selection->place.has_region ? selection->place.region_id : std::string();
}

// Same place, fresh numbers (after an action or a new day).
void GameApp::refresh_country_menu() {
  if (hud.country_menu.open) {
    const std::string target = hud.country_menu.target;
    show_country_menu(target, hud.country_menu.anchor_x, hud.country_menu.anchor_y);
  }
}

// The card an AI country's offer comes on. Answering it, or putting it off,
// lets time run on if the offer was what stopped it.
void GameApp::finish_offer(std::optional<bool> accept) {
  if (accept) {
    (void)hud.ui.set_label_text(hud.message_label,
                                answer_offer(hud, sim.world(), *accept));
    refresh_country_menu();
  } else {
    gsg::ui::close_decision(hud);
  }
  if (std::exchange(resume_after_offer, false) && sim_time.clock().paused()) {
    sim_time.toggle_pause();
  }
  dirty = true;
}

bool GameApp::update_playing(const KeyFrame& keys, const PointerFrame& pointer, double dt) {
  const bool primary_down = pointer.primary_down;
  // Days are worked out on a second thread, one at a time, so a busy day
  // slows the calendar and never the picture. A click or a key may give
  // an order: the day under way does not know about it, so it is dropped
  // and worked out again from the world as it stands afterwards.
  const bool may_give_orders =
      keys.had_input || pointer.click || pointer.right_click;
  const auto threat_day = sim.world().forces().day();
  const BudgetTrouble trouble = budget_trouble(sim.world());
  if (day_runner.collect(sim)) {
    sim_time.finish_day();
    sample_player_graphs(player_graphs, sim.world(), true);
    refresh_country_menu();
    dirty = true;
  }
  if (may_give_orders) {
    day_runner.abandon();
  }
  // Someone threatens the player: stop the clock and show the crisis, with
  // what can be done about it.
  if (sim.world().forces().day() != threat_day &&
      new_threat_since(sim.world(), threat_day)) {
    sim_time.pause();
    focus_on_threat(sim.world(), selection, crisis_focus);
    gsg::ui::set_play_tab(hud, gsg::ui::PlayTab::Diplomacy);
    refresh_playing_labels();
    dirty = true;
  } else if (sim.world().forces().day() != threat_day &&
             budget_needs_player(sim.world(), threat_day, trouble, lender_watch)) {
    // Lenders force cuts, strikes begin, or a vote is lost or about to be: at
    // month speed the country would be gone before anyone read of it.
    sim_time.pause();
    gsg::ui::set_play_tab(hud, gsg::ui::PlayTab::Policy);
    refresh_playing_labels();
    dirty = true;
  }
  // A player engagement waits for Fight / Auto-resolve: hold time.
  if (warroom.wants_pause(sim.world()) && !sim_time.clock().paused()) {
    sim_time.pause();
    gsg::ui::set_play_tab(hud, gsg::ui::PlayTab::Globe);
    gsg::ui::layout_play_hud(hud, window.width(), window.height());
    dirty = true;
  }
  // A new offer from an AI country holds time too, once nothing more
  // urgent is on screen.
  if (!hud.decision.open && !hud.country_menu.open &&
      !warroom.wants_pause(sim.world())) {
    if (const auto offer = unseen_offer(sim.world())) {
      resume_after_offer = !sim_time.clock().paused();
      sim_time.pause();
      day_runner.abandon();  // showing it marks it seen in the world
      (void)show_offer(hud, sim.world(), *offer);
      gsg::ui::layout_play_hud(hud, window.width(), window.height());
      dirty = true;
    }
  }
  sim.clock().set_paused(sim_time.clock().paused());
  sim.clock().set_speed(sim_time.clock().speed());
  if (sim_time.day_due(dt) && !may_give_orders) {
    (void)day_runner.start(sim);
  }

  // V drops into the tactical view of the open region (or the region
  // under the cursor on the globe) at any time, battle or not.
  if (keys.had_input && keys.pressed.find('V') != std::string::npos) {
    std::string region;
    if (region_view.active()) {
      region = region_of_latlon(region_view.center_lat(), region_view.center_lon());
    }
    if (region.empty()) {
      region = region_at(pointer.x, pointer.y);
    }
    if (region.empty()) {
      if (const auto* c = sim.world().find_country(sim.world().player_country())) {
        region = c->capital_region;
      }
    }
    if (!region.empty()) {
      const auto& rmap = sim.world().forces().map();
      ++battle_counter;
      const auto setup = patrol_setup(
          sim.world(), region, rmap ? rmap->find(region) : nullptr,
          static_cast<std::uint64_t>(sim.clock().day_index()) * 131ULL + battle_counter);
      sim_time.pause();
      battle = std::make_unique<gsg::tactical::BattleScreen>(setup);
      enable_battle_gpu(*battle);
      battle_engagement = 0;
      return true;
    }
  }

  if (keys.had_input) {
    play_keys(keys);
  }
  if (screen != AppScreen::Playing) {
    return true;
  }
  const bool war_map = hud.tab == gsg::ui::PlayTab::Globe;
  if (war_map && pointer.had_input && !pointer.dragging) {
    hover_region = region_at(pointer.x, pointer.y);
    warroom.on_pointer_move(pointer.x, pointer.y, hover_region);
    dirty = true;
  }
  // The globe shows on the Globe and Diplomacy pages; the others cover it.
  const bool globe_shown =
      war_map || hud.tab == gsg::ui::PlayTab::Diplomacy;
  if (!globe_shown && hud.country_menu.open) {
    gsg::ui::close_country_menu(hud);
    dirty = true;
  }
  // Right-clicks on a panel stay with the panel, not the globe behind it.
  const bool right_on_panel =
      pointer.right_click &&
      hud.ui.hit_test(pointer.right_click_x, pointer.right_click_y).has_value();
  if (globe_shown && pointer.right_click && !right_on_panel && !hud.decision.open) {
    // A selected company takes the right-click as a move order;
    // otherwise a country the player does not control opens its menu.
    const auto r = war_map ? warroom.on_right_click(
                                 sim.world(),
                                 region_at(pointer.right_click_x,
                                           pointer.right_click_y),
                                 pointer.right_click_x, pointer.right_click_y)
                           : gsg::warroom::ClickResult{};
    if (!r.consumed) {
      select_place_at(pointer.right_click_x, pointer.right_click_y);
      const std::string picked =
          selection ? menu_country(sim.world(), selection->place) : std::string();
      if (!picked.empty()) {
        show_country_menu(picked, pointer.right_click_x,
                          pointer.right_click_y);
      } else {
        gsg::ui::close_country_menu(hud);
      }
    }
    dirty = true;
  }
  // Fight manually: open the tactical layer on this engagement. The
  // result is applied when the battle screen closes.
  if (const auto manual = warroom.take_manual_battle()) {
    day_runner.abandon();  // the battle's result changes the world
    if (const auto* e = sim.world().forces().find_engagement(*manual)) {
      const auto& rmap = sim.world().forces().map();
      const auto input = gsg::engagement_input(sim.world(), *e);
      const auto setup =
          to_battle_setup(input, rmap ? rmap->find(input.region) : nullptr);
      battle = std::make_unique<gsg::tactical::BattleScreen>(setup);
      enable_battle_gpu(*battle);
      battle_engagement = *manual;
      last_tick = clock::now();
      return true;
    }
  }

  gsg::ui::PointerInput pin{pointer.x, pointer.y, primary_down};
  hud.ui.update(pin);
  if (const int over = hovered_law(hud, pointer.x, pointer.y); over != law_hint) {
    law_hint = over;
    dirty = true;
  }
  refresh_policy_rows(hud, sim.world());
  refresh_diplomacy(hud, sim.world(), selection);
  refresh_crisis_card(hud, sim.world(), selection, crisis_focus);
  refresh_intel(hud, sim.world(), selection, intel_focus);
  refresh_nuclear(hud, sim.world(), selection, nuclear_focus);
  refresh_bodies(hud, sim.world(), selection, bodies_focus);
  bool clicked_ui = false;
  // An offer comes first. A click beside its card puts the offer off; it
  // stays on the Diplomacy page.
  if (hud.decision.open && pointer.click) {
    clicked_ui = true;
    const auto hit = hud.ui.hit_test(pointer.click_x, pointer.click_y);
    if (hit == hud.decision.accept_btn || hit == hud.decision.decline_btn) {
      finish_offer(hit == hud.decision.accept_btn);
    } else if (hit == hud.decision.later_btn ||
               !gsg::ui::decision_contains(hud, pointer.click_x, pointer.click_y)) {
      finish_offer(std::nullopt);
    }
  }
  // The country menu sits over everything else: its buttons act, a click
  // inside it does nothing else, and a click outside closes it.
  if (hud.country_menu.open && pointer.click && !clicked_ui) {
    clicked_ui = true;
    dirty = true;
    const auto hit = hud.ui.hit_test(pointer.click_x, pointer.click_y);
    if (hit && *hit == hud.country_menu.close_btn) {
      gsg::ui::close_country_menu(hud);
    } else if (const auto action =
                   hit ? gsg::ui::country_menu_action(hud, *hit) : std::nullopt) {
      const std::string target = hud.country_menu.target;
      if (*action == k_open_market_action) {
        market_focus.partner = target;
        market_focus.first = 0;
        gsg::ui::close_country_menu(hud);
        gsg::ui::set_play_tab(hud, gsg::ui::PlayTab::Trade);
        refresh_playing_labels();
      } else if (*action >= k_launch_action) {
        const auto reply = launch_from_menu(sim.world(), *action, selected_region());
        gsg::ui::set_country_menu_result(hud, reply.text, reply.done);
        refresh_country_menu();
        refresh_playing_labels();
      } else {
        const auto act = static_cast<gsg::DiploAction>(*action);
        const auto res = gsg::perform_diplomacy(
            sim.world(), sim.world().player_country(), target, act);
        gsg::ui::set_country_menu_result(
            hud, country_action_text(sim.world(), target, act, res), res.done);
        refresh_country_menu();
        refresh_diplomacy(hud, sim.world(), selection);
        gsg::ui::layout_play_hud(hud, window.width(), window.height());
      }
    } else if (!gsg::ui::country_menu_contains(hud, pointer.click_x,
                                               pointer.click_y)) {
      gsg::ui::close_country_menu(hud);
    }
  }
  // War-room cards and badges sit over the map and the HUD column.
  if (war_map && pointer.click && !clicked_ui) {
    const auto r = warroom.on_click(
        sim.world(), pointer.click_x, pointer.click_y,
        region_at(pointer.click_x, pointer.click_y));
    if (r.consumed) {
      clicked_ui = true;
      dirty = true;
    }
    // A company marker on the globe opens its region view.
    if (!r.open_region.empty() && !region_view.active()) {
      const auto& rmap = sim.world().forces().map();
      if (const auto* g = rmap ? rmap->find(r.open_region) : nullptr) {
        region_view.enter(camera, g->lat, g->lon, startup->terrain);
        grab_point.reset();
        borders_need_refresh = true;
      }
    }
  }
  if (pointer.click && !clicked_ui) {
    const auto hit = hud.ui.hit_test(pointer.click_x, pointer.click_y);
    if (hit) {
      clicked_ui = true;
      click_play_hud(hit);
    }
  }

  if (!clicked_ui && screen == AppScreen::Playing && pointer.had_input) {
    drag_globe(pointer);
  }

  if (was_primary_down && !primary_down) {
    borders_need_refresh = true;
    dirty = true;
    grab_point.reset();
  }
  was_primary_down = primary_down;
  return false;
}

void GameApp::play_keys(const KeyFrame& keys) {
  if (keys.toggle_legend) {
    (void)gsg::ui::toggle_controls_legend(hud.ui, legend);
    dirty = true;
  }
  if (keys.toggle_decisions) {
    toggle_decisions_panel();
  }
  if (keys.toggle_adm1) {
    show_adm1 = !show_adm1;
    borders_need_refresh = true;
    if (show_adm1) {
      ensure_adm1_uploaded();
    }
    dirty = true;
  }
  if (keys.reset_view && screen == AppScreen::Playing) {
    gsg::app::RegionView::reset_view(camera);
    dirty = true;
  }
  if (keys.toggle_pause) {
    sim_time.toggle_pause();
    dirty = true;
  }
  if (keys.speed_1) {
    sim_time.set_speed_days_per_second(
        gsg::ui::SimTimeController::k_speed_day);
    dirty = true;
  }
  if (keys.speed_7) {
    sim_time.set_speed_days_per_second(
        gsg::ui::SimTimeController::k_speed_week);
    dirty = true;
  }
  if (keys.speed_30) {
    sim_time.set_speed_days_per_second(
        gsg::ui::SimTimeController::k_speed_month);
    dirty = true;
  }
  if (keys.speed_faster) {
    sim_time.cycle_speed_faster();
    dirty = true;
  }
  if (keys.speed_slower) {
    sim_time.cycle_speed_slower();
    dirty = true;
  }
  if (keys.save_game) {
    try_save_game();
  }
  if (keys.command != 0 && hud.tab == gsg::ui::PlayTab::Globe &&
      warroom.on_key(sim.world(), keys.command)) {
    dirty = true;
  }
  // Escape goes back one step: what is on top closes, another page leads to
  // the map, then war-room cards and the region view, and last the menu.
  if (keys.menu_back) {
    if (hud.decision.open) {
      finish_offer(std::nullopt);
    } else if (hud.country_menu.open) {
      gsg::ui::close_country_menu(hud);
      dirty = true;
    } else if (legend.visible) {
      (void)gsg::ui::toggle_controls_legend(hud.ui, legend);
      dirty = true;
    } else if (hud.tab != gsg::ui::PlayTab::Globe) {
      gsg::ui::set_play_tab(hud, gsg::ui::PlayTab::Globe);
      refresh_playing_labels();
      borders_need_refresh = true;
      dirty = true;
    } else if (warroom.on_key(sim.world(), 27)) {
      dirty = true;
    } else if (region_view.active()) {
      region_view.leave(camera);
      grab_point.reset();
      dirty = true;
      borders_need_refresh = true;
    } else {
      return_to_menu();
    }
  }
}

// A click on the HUD: the top bar, the pages, the cards and the policy rows.
void GameApp::click_play_hud(std::optional<gsg::ui::WidgetId> hit) {
  if (hit == hud.save_btn) {
    try_save_game();
  } else if (hit == hud.help_btn) {
    (void)gsg::ui::toggle_controls_legend(hud.ui, legend);
    dirty = true;
  } else if (hit == hud.menu_btn) {
    return_to_menu();
  } else if (auto tab = gsg::ui::tab_for_button(hud, *hit); tab) {
    market_focus.partner.clear();
    gsg::ui::set_play_tab(hud, *tab);
    refresh_playing_labels();
    dirty = true;
  } else if (const auto want = gsg::ui::market_click(hud, *hit); want) {
    const std::string result = click_market(sim.world(), market_focus, *want);
    if (!result.empty()) {
      (void)hud.ui.set_label_text(hud.message_label, result);
    }
    refresh_playing_labels();
    dirty = true;
  } else if (const auto row = gsg::ui::offer_row_for_button(hud, *hit); row) {
    const auto& open = sim.world().offers().open;
    if (*row < open.size()) {
      (void)show_offer(hud, sim.world(), open[*row].id);
      gsg::ui::layout_play_hud(hud, window.width(), window.height());
    }
    dirty = true;
  } else if (hud.notice_is_crisis && gsg::ui::is_notice(hud, *hit)) {
    // The red tag leads to the crisis it is about.
    focus_on_threat(sim.world(), selection, crisis_focus);
    gsg::ui::set_play_tab(hud, gsg::ui::PlayTab::Diplomacy);
    refresh_playing_labels();
    dirty = true;
  } else if (hud.notice_opens && gsg::ui::is_notice(hud, *hit)) {
    // Any other tag leads to the page its news is about.
    const auto link = *hud.notice_opens;
    gsg::ui::set_diplo_topic(hud, link.topic);
    gsg::ui::set_play_tab(hud, link.tab);
    refresh_playing_labels();
    dirty = true;
  } else if (click_crisis_card(hud, sim.world(), selection, crisis_focus, *hit)) {
    refresh_playing_labels();
    dirty = true;
  } else if (click_intel(hud, sim.world(), intel_focus, *hit) ||
             click_nuclear(hud, sim.world(), nuclear_focus, *hit) ||
             click_bodies(hud, sim.world(), bodies_focus, *hit)) {
    refresh_playing_labels();
    dirty = true;
  } else if (hit == hud.back_to_player_btn) {
    // Back to the player's country, which keeps its green layer.
    const auto& player_id = sim.world().player_country();
    if (const auto center = country_center_direction(places, player_id)) {
      point_camera_at(camera, *center);
      selection = player_selection(*center, player_id, sim.world());
    }
    clear_highlights();
    dirty = true;
    borders_need_refresh = true;
  } else if (hit == hud.pause_btn) {
    sim_time.toggle_pause();
    dirty = true;
  } else if (hit == hud.speed_day_btn) {
    sim_time.set_speed_days_per_second(
        gsg::ui::SimTimeController::k_speed_day);
    dirty = true;
  } else if (hit == hud.speed_week_btn) {
    sim_time.set_speed_days_per_second(
        gsg::ui::SimTimeController::k_speed_week);
    dirty = true;
  } else if (hit == hud.speed_month_btn) {
    sim_time.set_speed_days_per_second(
        gsg::ui::SimTimeController::k_speed_month);
    dirty = true;
  } else {
    const auto& player_id = sim.world().player_country();
    for (std::size_t i = 0; i < hud.rows.size(); ++i) {
      const auto& row = hud.rows[i];
      if (hit != row.minus && hit != row.plus) {
        continue;
      }
      if (player_id.empty()) {
        break;
      }
      const auto* player = sim.world().find_country(player_id);
      if (!player) {
        break;
      }
      double v = read_decision_value(*player, k_policy_fields[i]);
      if (hit == row.minus) {
        v -= k_decision_step;
      } else {
        v += k_decision_step;
      }
      (void)apply_decision_value(sim.world(), player_id,
                                 k_policy_fields[i], v);
      refresh_policy_rows(hud, sim.world());
      dirty = true;
      break;
    }
    if (hit == hud.laws.crackdown_btn && !player_id.empty()) {
      if (gsg::order_crackdown(sim.world(), player_id) == gsg::CrackdownError::None) {
        (void)hud.ui.set_label_text(
            hud.message_label,
            "Crackdown ordered: the army falls in line, workers turn against you");
      }
      refresh_policy_rows(hud, sim.world());
      dirty = true;
    }
    // Laws card (P3a): enact or repeal, on the same rules as the AI.
    for (std::size_t i = 0; i < hud.laws.rows.size(); ++i) {
      if (hit != hud.laws.rows[i].action || player_id.empty()) {
        continue;
      }
      (void)hud.ui.set_label_text(hud.message_label, change_law(sim.world(), i));
      refresh_policy_rows(hud, sim.world());
      dirty = true;
      break;
    }

    const auto* target =
        (selection && selection->place.found)
            ? find_sim_country(sim.world(), selection->place.iso)
            : nullptr;
    const bool foreign_ok =
        target && !player_id.empty() && target->id != player_id;
    if (foreign_ok) {
      // Every button answers on the card, by the rules and in the words the
      // country menu uses.
      using gsg::DiploAction;
      const std::string them = target->id;
      std::string reply;
      std::optional<DiploAction> action;
      if (hit == hud.sanction_btn) {
        action = DiploAction::ImposeSanctions;
      } else if (hit == hud.lift_btn) {
        action = DiploAction::LiftSanctions;
      } else if (hit == hud.aid_btn) {
        action = DiploAction::SendAid;
      } else if (hit == hud.war_btn) {
        action = DiploAction::DeclareWar;
      } else if (hit == hud.alliance_btn) {
        action = DiploAction::ProposeAlliance;
      } else if (hit == hud.peace_btn) {
        reply = offer_peace_card(hud, sim.world(), them);
        dirty = true;
        borders_need_refresh = true;  // land may have changed hands
      } else if (peace_card_click(hud, sim.world(), them, *hit)) {
        dirty = true;
      }
      if (action) {
        const auto result =
            gsg::perform_diplomacy(sim.world(), player_id, them, *action);
        reply = country_action_text(sim.world(), them, *action, result);
        dirty = true;
      }
      refresh_diplomacy(hud, sim.world(), selection);
      gsg::ui::layout_play_hud(hud, window.width(), window.height());
      // Kept, because the labels are rebuilt before every frame.
      diplo_reply = {std::move(reply), them, sim.world().forces().day()};
      refresh_country_menu();
    } else if (hit == hud.sanction_btn || hit == hud.lift_btn ||
               hit == hud.aid_btn || hit == hud.war_btn ||
               hit == hud.peace_btn || hit == hud.alliance_btn) {
      (void)hud.ui.set_label_text(hud.diplo_status,
                                  "Select a foreign country first");
      dirty = true;
    }
  }
}

// Wheel zoom, dragging the globe or the region view, and a click to select.
void GameApp::drag_globe(const PointerFrame& pointer) {
  const bool primary_down = pointer.primary_down;
  if (pointer.wheel_delta != 0.f) {
    // Zooming in at the globe's limit opens the region view; zooming
    // out of a region returns to the globe.
    // Zoom toward the cursor; below ~1,600 km the region view
    // (states as regions) takes over, no snapping or loading.
    if (region_view.on_wheel(camera, pointer.wheel_delta, pointer.x, pointer.y,
                             window.width(), window.height(),
                             startup->terrain)) {
      grab_point.reset();
    }
    dirty = true;
    borders_need_refresh = true;
  }

  if (primary_down && pointer.dragging) {
    if (!grab_point) {
      if (const auto hit = gsg::globe::pick_globe(
              camera, pointer.x, pointer.y, window.width(),
              window.height(), 1.f)) {
        grab_point = hit->point;
      }
    }
    if (grab_point) {
      if (gsg::globe::apply_grab_orbit(camera, *grab_point, pointer.x,
                                       pointer.y, window.width(),
                                       window.height(), 1.f)) {
        dirty = true;
        borders_need_refresh = true;
      }
    } else if (region_view.active() &&
               (std::fabs(pointer.dx) > 0.f || std::fabs(pointer.dy) > 0.f)) {
      // Near the horizon there is no ground to grab: pan by the drag.
      region_view.pan_pixels(camera, pointer.dx, pointer.dy, window.height());
      dirty = true;
      borders_need_refresh = true;
    } else if (std::fabs(pointer.dx) > 0.f ||
               std::fabs(pointer.dy) > 0.f) {
      gsg::globe::OrbitControlInput input{};
      input.dx = pointer.dx;
      input.dy = pointer.dy;
      input.primary_down = true;
      gsg::globe::apply_orbit_controls(camera, input);
      dirty = true;
      borders_need_refresh = true;
    }
  } else if (!primary_down) {
    grab_point.reset();
  }
  // Right or middle drag turns and tilts the region view.
  if (region_view.on_turn(camera, pointer.turn_dx, pointer.turn_dy)) {
    grab_point.reset();
    dirty = true;
    borders_need_refresh = true;
  }

  if (pointer.click) {
    select_place_at(pointer.click_x, pointer.click_y);
  }
}

}  // namespace gsg::app
