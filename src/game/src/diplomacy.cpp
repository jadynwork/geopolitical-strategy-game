#include "gsg/game/diplomacy.hpp"

#include "gsg/game/play_pages.hpp"
#include "gsg/sim/assessment.hpp"
#include "gsg/sim/diplomacy.hpp"
#include "gsg/sim/forces.hpp"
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

namespace {

using gsg::ui::TextStyle;
using Lines = std::vector<std::pair<std::string, TextStyle>>;

[[nodiscard]] std::string name_of(const gsg::WorldState& world, const std::string& id) {
  const auto* c = world.find_country(id);
  return c ? display_or_id(c->name, c->id) : id;
}

[[nodiscard]] std::string days_left(const gsg::WorldState& world, const gsg::Crisis& crisis) {
  const auto today = world.forces().day();
  const auto left = crisis.day_ends > today ? crisis.day_ends - today : 0;
  return std::to_string(left) + (left == 1 ? " day left" : " days left");
}

/// "France, Germany and 3 more".
[[nodiscard]] std::string name_list(const std::vector<std::string>& names) {
  constexpr std::size_t k_named = 3;
  std::string out;
  for (std::size_t i = 0; i < names.size() && i < k_named; ++i) {
    out += (i == 0 ? "" : ", ") + names[i];
  }
  if (names.size() > k_named) {
    out += " and " + std::to_string(names.size() - k_named) + " more";
  }
  return out;
}

void show_actions(gsg::ui::PlayHud& hud, bool foreign, bool wartime, bool sanctioned,
                  bool allied) {
  // Offer peace only while at war, declare war only while at peace. Sanctions
  // and alliance follow the same rule.
  const auto show = [&](gsg::ui::WidgetId id, bool on) {
    gsg::ui::set_content_visible(hud, id, on);
  };
  show(hud.war_btn, foreign && !wartime);
  show(hud.peace_btn, foreign && wartime);
  show(hud.alliance_btn, foreign && !wartime && !sanctioned && !allied);
  show(hud.sanction_btn, foreign && !sanctioned);
  show(hud.lift_btn, foreign && sanctioned);
  show(hud.aid_btn, foreign);
}

/// With no other country picked: who the player fights, stands with and should
/// watch.
void show_overview(gsg::ui::PlayHud& hud, const gsg::WorldState& world) {
  const auto& me = world.player_country();
  std::vector<std::string> wars;
  std::vector<std::string> allies;
  std::vector<std::string> sanctions;
  for (const auto& c : world.countries()) {
    if (c.id == me) {
      continue;
    }
    if (world.at_war(me, c.id)) wars.push_back(display_or_id(c.name, c.id));
    if (world.allied(me, c.id)) allies.push_back(display_or_id(c.name, c.id));
    if (world.sanctioning(me, c.id)) sanctions.push_back(display_or_id(c.name, c.id));
  }
  Lines lines;
  if (wars.empty()) {
    lines.emplace_back("You are at peace", TextStyle::Good);
  } else {
    lines.emplace_back("At war with " + name_list(wars), TextStyle::Bad);
  }
  for (const auto& crisis : world.forces().crises()) {
    if (crisis.target == me || crisis.aggressor == me) {
      lines.emplace_back(gsg::crisis_text(world, crisis) + ", " + days_left(world, crisis),
                         TextStyle::Warning);
      break;
    }
  }
  lines.emplace_back(allies.empty() ? "No allies yet" : "Allied with " + name_list(allies),
                     TextStyle::Body);
  if (!sanctions.empty()) {
    lines.emplace_back("Sanctions on " + name_list(sanctions), TextStyle::Body);
  }
  gsg::ui::set_diplo_lines(hud, lines);
  (void)hud.ui.set_label_text(hud.diplo_status,
                              "Click a country on the map to deal with it");
}

/// How the target sees the player, any crisis, and the war between them (P3d).
void show_target(gsg::ui::PlayHud& hud, const gsg::WorldState& world,
                 const gsg::CountryState& target) {
  const auto& me = world.player_country();
  const bool wartime = world.at_war(me, target.id);

  const double stance = world.stance_toward(target.id, me);
  gsg::ui::MeterView view;
  view.level = wartime ? -1.0 : stance;
  view.tone = wartime || stance <= -0.05 ? TextStyle::Bad
              : stance >= 0.05           ? TextStyle::Good
                                         : TextStyle::Body;
  view.value = wartime            ? "At war"
               : stance >= 0.3    ? "Friendly"
               : stance >= 0.05   ? "Warming"
               : stance <= -0.3   ? "Hostile"
               : stance <= -0.05  ? "Wary"
                                  : "Neutral";
  const auto reason = stance_reason_cached(world, target.id, me);
  if (!wartime && reason != gsg::StanceReason::None && view.tone != TextStyle::Body) {
    view.note = "because of " + std::string(gsg::stance_reason_name(reason));
  }
  gsg::ui::set_meter(hud, hud.diplo_stance, view);

  Lines lines;
  // A crisis between the target and the player first, else any of the target's.
  const gsg::Crisis* crisis = nullptr;
  for (const auto& c : world.forces().crises()) {
    const bool with_me = (c.aggressor == target.id && c.target == me) ||
                         (c.aggressor == me && c.target == target.id);
    if (with_me || ((c.aggressor == target.id || c.target == target.id) && !crisis)) {
      crisis = &c;
      if (with_me) break;
    }
  }
  if (crisis) {
    lines.emplace_back(gsg::crisis_text(world, *crisis) + ", " + days_left(world, *crisis),
                       TextStyle::Warning);
  }

  for (const auto& meter : hud.diplo_exhaustion) {
    gsg::ui::set_meter_visible(hud, meter, wartime);
  }
  if (wartime) {
    const auto exhaustion = [](double v) {
      const double limit = gsg::ForcesParams::k_peace_exhaustion;
      gsg::ui::MeterView m;
      m.value = format_percent(v);
      m.level = v;
      m.mark = limit;
      m.tone = tone_high_bad(v, limit / 2.0, limit);
      return m;
    };
    const auto* mine = world.find_country(me);
    gsg::ui::set_meter(hud, hud.diplo_exhaustion[0],
                       exhaustion(mine ? mine->inertia.war_exhaustion : 0.0));
    gsg::ui::set_meter(hud, hud.diplo_exhaustion[1], exhaustion(target.inertia.war_exhaustion));
    for (const auto& g : world.forces().war_goals()) {
      const bool theirs = g.aggressor == target.id && g.target == me;
      if ((theirs || (g.aggressor == me && g.target == target.id)) && !g.regions.empty()) {
        const auto count = g.regions.size();
        lines.emplace_back((theirs ? "They want " : "You want ") + std::to_string(count) +
                               (count == 1 ? " region" : " regions"),
                           TextStyle::Body);
      }
    }
    const auto answer = gsg::peace_answer(world, me, target.id);
    const bool yes = gsg::accepts(answer);
    lines.emplace_back((yes ? "They would accept peace: " : "They would refuse peace: ") +
                           std::string(gsg::peace_answer_text(answer)),
                       yes ? TextStyle::Good : TextStyle::Muted);
  }

  if (world.allied(me, target.id)) {
    lines.emplace_back("You are allies", TextStyle::Good);
  }
  if (world.sanctioning(me, target.id)) {
    lines.emplace_back("You have sanctions on them", TextStyle::Warning);
  }
  // AI governments legislate too; show what the target has in force.
  std::string laws;
  for (const auto& id : target.government.adopted) {
    if (const auto* law = gsg::find_law(id)) {
      laws += (laws.empty() ? "Laws: " : ", ") + std::string(law->name);
    }
  }
  if (!laws.empty()) {
    lines.emplace_back(laws, TextStyle::Muted);
  }
  gsg::ui::set_diplo_lines(hud, lines);
}

} // namespace

void refresh_diplomacy(gsg::ui::PlayHud& hud, const gsg::WorldState& world,
                       const std::optional<PlaceSelection>& selection) {
  const auto& me = world.player_country();
  const bool picked = selection && selection->place.found && !selection->place.iso.empty();
  const auto* target = picked ? find_sim_country(world, selection->place.iso) : nullptr;
  const bool foreign = target && !me.empty() && target->id != me;
  show_actions(hud, foreign, foreign && world.at_war(me, target->id),
               foreign && world.sanctioning(me, target->id),
               foreign && world.allied(me, target->id));
  gsg::ui::set_content_visible(hud, hud.diplo_swatch, foreign);
  gsg::ui::set_meter_visible(hud, hud.diplo_stance, foreign);
  if (!foreign) {
    for (const auto& meter : hud.diplo_exhaustion) {
      gsg::ui::set_meter_visible(hud, meter, false);
    }
    (void)hud.ui.set_label_text(hud.diplo_title, "Diplomacy");
    show_overview(hud, world);
    return;
  }
  set_country_swatch(hud, hud.diplo_swatch, world, target->id);
  (void)hud.ui.set_label_text(hud.diplo_title, name_of(world, target->id));
  (void)hud.ui.set_label_text(hud.diplo_status, "");
  show_target(hud, world, *target);
}

} // namespace gsg::game
