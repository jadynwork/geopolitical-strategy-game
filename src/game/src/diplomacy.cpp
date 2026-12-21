#include "gsg/game/diplomacy.hpp"

#include "gsg/game/play_pages.hpp"
#include "gsg/sim/assessment.hpp"
#include "gsg/sim/diplomacy.hpp"
#include "gsg/sim/inertia.hpp"
#include "gsg/sim/laws.hpp"
#include "gsg/sim/macro.hpp"
#include "gsg/sim/report.hpp"
#include "gsg/text/utf8.hpp"
#include "gsg/ui/cause_list.hpp"
#include "gsg/ui/stat_label.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <numeric>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace gsg::game {

// The reason behind the target's stance toward the player (P3d). The
// assessment walks the region map, so it is cached per pair and sim day.
[[nodiscard]] gsg::StanceReason stance_reason_cached(const gsg::WorldState& world,
                                                     const std::string& from,
                                                     const std::string& toward) {
  struct Cache {
    std::string from;
    std::string toward;
    std::uint64_t day = ~std::uint64_t{0};
    gsg::StanceReason reason = gsg::StanceReason::None;
  };
  static Cache cache;
  const std::uint64_t day = world.forces().day();
  if (cache.from != from || cache.toward != toward || cache.day != day) {
    cache = {from, toward, day, gsg::assess_pair(world, from, toward).reason};
  }
  return cache.reason;
}

// Stance, crisis and war lines on the Diplomacy card (P3d).
void refresh_diplomacy_inertia(gsg::ui::PlayHud& hud, const gsg::WorldState& world,
                               const gsg::CountryState& target) {
  const auto& me = world.player_country();
  const double stance = world.stance_toward(target.id, me);
  const char* mood = stance >= 0.3    ? "aligning with you"
                     : stance >= 0.05 ? "warming to you"
                     : stance <= -0.3 ? "hostile to you"
                     : stance <= -0.05 ? "wary of you"
                                       : "neutral toward you";
  const bool wartime = world.at_war(me, target.id);
  std::string line = std::string("Their stance: ") + (wartime ? "at war with you" : mood);
  const auto reason = stance_reason_cached(world, target.id, me);
  if (!wartime && reason != gsg::StanceReason::None && (stance >= 0.05 || stance <= -0.05)) {
    line += " (" + std::string(gsg::stance_reason_name(reason)) + ")";
  }
  (void)hud.ui.set_label_text(hud.diplo_stance, line);

  // A crisis between the target and the player first, else any of the target's.
  const gsg::Crisis* crisis = nullptr;
  for (const auto& c : world.forces().crises()) {
    const bool with_me = (c.aggressor == target.id && c.target == me) ||
                         (c.aggressor == me && c.target == target.id);
    const bool theirs = c.aggressor == target.id || c.target == target.id;
    if (with_me || (theirs && !crisis)) {
      crisis = &c;
      if (with_me) break;
    }
  }
  if (crisis) {
    const auto today = world.forces().day();
    const auto left = crisis->day_ends > today ? crisis->day_ends - today : 0;
    (void)hud.ui.set_label_text(hud.diplo_crisis, "Crisis: " + gsg::crisis_text(world, *crisis) +
                                                      ", " + std::to_string(left) + " d left");
    (void)hud.ui.set_label_style(hud.diplo_crisis, gsg::ui::TextStyle::Warning);
  } else {
    (void)hud.ui.set_label_text(hud.diplo_crisis, "No crisis");
    (void)hud.ui.set_label_style(hud.diplo_crisis, gsg::ui::TextStyle::Muted);
  }

  if (!world.at_war(me, target.id)) {
    (void)hud.ui.set_label_text(hud.diplo_war, "At peace");
    return;
  }
  std::size_t regions = 0;
  bool theirs = false;
  for (const auto& g : world.forces().war_goals()) {
    if ((g.aggressor == target.id && g.target == me) ||
        (g.aggressor == me && g.target == target.id)) {
      regions = g.regions.size();
      theirs = g.aggressor == target.id;
    }
  }
  const auto* mine = world.find_country(me);
  std::string goal;
  if (regions > 0) {
    goal = (theirs ? "Their war goal: " : "Your war goal: ") + std::to_string(regions) +
           (regions == 1 ? " region   " : " regions   ");
  }
  const auto answer = gsg::peace_answer(world, me, target.id);
  char buf[160];
  std::snprintf(buf, sizeof(buf), "Exhaustion you %.0f%% / them %.0f%%   Would %s peace: %s",
                mine ? 100.0 * mine->inertia.war_exhaustion : 0.0,
                100.0 * target.inertia.war_exhaustion,
                gsg::accepts(answer) ? "accept" : "refuse",
                std::string(gsg::peace_answer_text(answer)).c_str());
  (void)hud.ui.set_label_text(hud.diplo_war, goal + buf);
}

void refresh_diplomacy(gsg::ui::PlayHud& hud, const gsg::WorldState& world,
                       const std::optional<PlaceSelection>& selection) {
  const auto& player_id = world.player_country();
  const auto* target =
      (selection && selection->place.found && !selection->place.iso.empty())
          ? find_sim_country(world, selection->place.iso)
          : nullptr;
  const bool foreign =
      target && !player_id.empty() && target->id != player_id;
  const bool sanctioned =
      foreign && world.sanctioning(player_id, target->id);
  const bool wartime = foreign && world.at_war(player_id, target->id);
  const bool allied = foreign && world.allied(player_id, target->id);
  // Each label is fixed. Offer peace only while at war; declare war only
  // while at peace. Sanctions and alliance follow the same rule.
  show_diplo_action(hud, hud.war_btn, foreign && !wartime);
  show_diplo_action(hud, hud.peace_btn, foreign && wartime);
  show_diplo_action(hud, hud.alliance_btn,
                    foreign && !wartime && !sanctioned && !allied);
  show_diplo_action(hud, hud.sanction_btn, foreign && !sanctioned);
  show_diplo_action(hud, hud.lift_btn, foreign && sanctioned);
  show_diplo_action(hud, hud.aid_btn, foreign);

  (void)hud.ui.set_label_text(hud.diplo_stance, "");
  (void)hud.ui.set_label_text(hud.diplo_crisis, "");
  (void)hud.ui.set_label_text(hud.diplo_war, "");
  if (!selection || !selection->place.found || selection->place.iso.empty()) {
    set_hud_line(hud.ui, hud.diplo_target, "Target", k_unavailable);
    (void)hud.ui.set_label_text(hud.diplo_status,
                                "Select a country, or right-click one for every option");
    return;
  }
  if (!target) {
    set_hud_line(hud.ui, hud.diplo_target, "Target",
                 country_status_text(selection->place));
    (void)hud.ui.set_label_text(hud.diplo_status, "Sanctions  unavailable");
    return;
  }
  if (!foreign) {
    set_hud_line(hud.ui, hud.diplo_target, "Target", "(your country)");
    (void)hud.ui.set_label_text(hud.diplo_status, "Select another country");
    return;
  }
  set_hud_line(hud.ui, hud.diplo_target, "Target",
               display_or_id(target->name, target->id));
  std::string status = std::string("Sanctions ") + (sanctioned ? "ON" : "off") +
                       "   War " + (wartime ? "ON" : "off");
  // AI governments legislate too; show what the target has in force.
  std::string laws;
  for (const auto& id : target->government.adopted) {
    if (const auto* law = gsg::find_law(id)) {
      laws += (laws.empty() ? "" : ", ") + std::string(law->name);
    }
  }
  status += "   Laws: " + (laws.empty() ? std::string("none") : laws);
  (void)hud.ui.set_label_text(hud.diplo_status, status);
  refresh_diplomacy_inertia(hud, world, *target);
}

} // namespace gsg::game
