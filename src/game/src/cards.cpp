#include "gsg/game/cards.hpp"

#include "gsg/game/play_pages.hpp"
#include "gsg/sim/assessment.hpp"
#include "gsg/sim/company_quality.hpp"
#include "gsg/sim/diplomacy.hpp"
#include "gsg/sim/forces.hpp"
#include "gsg/sim/inertia.hpp"
#include "gsg/sim/laws.hpp"
#include "gsg/sim/macro.hpp"
#include "gsg/sim/politics.hpp"
#include "gsg/sim/report.hpp"
#include "gsg/sim/war_support.hpp"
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

namespace {

using gsg::ui::MeterView;
using gsg::ui::TextStyle;

/// A tile's number is a heading unless its tone says something.
[[nodiscard]] TextStyle strong(TextStyle tone) {
  return tone == TextStyle::Body ? TextStyle::Heading : tone;
}

[[nodiscard]] MeterView share_meter(double level, TextStyle tone = TextStyle::Body) {
  MeterView v;
  v.value = format_percent(level);
  v.level = level;
  v.tone = tone;
  return v;
}

[[nodiscard]] std::string capitalized(std::string_view text) {
  std::string out(text);
  if (!out.empty()) {
    out[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(out[0])));
  }
  return out;
}

/// "Presidential republic, led by A. Name".
[[nodiscard]] std::string politics_text(const gsg::data::Country* facts) {
  std::string text;
  if (facts && facts->government) {
    text = government_text(*facts->government);
  }
  if (facts && facts->leader && !facts->leader->empty()) {
    text += (text.empty() ? "Led by " : ", led by ") + *facts->leader;
  }
  return text;
}

void clear_country_figures(gsg::ui::PlayHud& hud) {
  for (const auto& tile : hud.country.tiles) {
    gsg::ui::set_tile(hud, tile, k_no_data, TextStyle::Muted);
  }
  MeterView none;
  none.value = k_no_data;
  for (const auto& meter : hud.country.meters) {
    gsg::ui::set_meter(hud, meter, none);
  }
}

/// The selected state or province under the country card.
void refresh_region_card(gsg::ui::PlayHud& hud, const gsg::WorldState& world,
                         const gsg::borders::LookupResult* place) {
  const gsg::RegionState* live = nullptr;
  if (place && place->has_region) {
    for (const auto& region : world.regions()) {
      if (region.id == place->region_id) {
        live = &region;
        break;
      }
    }
  }
  gsg::ui::set_region_card(hud, live != nullptr);
  if (!live) {
    return;
  }
  (void)hud.ui.set_label_text(hud.region.title, display_or_id(live->name, live->id));
  gsg::ui::set_tile(hud, hud.region.tiles[0], format_people(live->population));
  MeterView unrest = share_meter(live->unrest, tone_high_bad(live->unrest, 0.30, 0.50));
  if (const auto stage = gsg::unrest_stage(*live); stage != gsg::UnrestStage::Calm) {
    unrest.note = capitalized(gsg::unrest_stage_name(stage));
    unrest.note_tone = strong(unrest.tone);
  }
  gsg::ui::set_meter(hud, hud.region.meters[0], unrest);
}

} // namespace

void refresh_country_card(gsg::ui::PlayHud& hud, const gsg::WorldState& world,
                          const gsg::ui::SimTimeController& sim_time,
                          const std::optional<PlaceSelection>& selection,
                          const gsg::data::WorldData& roster,
                          const StatIndex& debt_index,
                          const StatIndex& gdp_pc_index) {
  // With nothing selected, or the sea, the card shows the player's country.
  const bool picked = selection && selection->place.found && !selection->place.iso.empty();
  const std::string& player_id = world.player_country();
  const std::string iso = picked ? selection->place.iso : player_id;
  const auto* country = find_sim_country(world, iso);
  const auto* player = world.find_country(player_id);

  refresh_region_card(hud, world, picked ? &selection->place : nullptr);
  gsg::ui::set_back_to_player(
      hud, player && picked && country != player,
      player ? "Back to " + display_or_id(player->name, player->id) : std::string());

  const auto* facts = find_data_country(roster, country ? country->id : iso);
  (void)hud.ui.set_label_text(hud.country_note, politics_text(facts));
  set_country_swatch(hud, hud.country_swatch, world, country ? country->id : iso);
  (void)hud.ui.set_label_text(
      hud.country.title, country  ? display_or_id(country->name, country->id)
                         : picked ? country_status_text(selection->place)
                                  : "No country");
  // "You would lose" speaks to the player, so other countries get the date only.
  PoliticsLine politics = country ? politics_line(world, *country) : PoliticsLine{};
  if (country != player) {
    if (const auto at = politics.text.find(", you"); at != std::string::npos) {
      politics.text.resize(at);
      politics.tone = TextStyle::Body;
    }
  }
  (void)hud.ui.set_label_text(hud.country_politics, politics.text);
  (void)hud.ui.set_label_style(hud.country_politics, politics.tone);
  // The top bar already has the player's own treasury, army, approval and
  // unrest, so the card leaves them out.
  const bool own = country && country == player;
  gsg::ui::set_tile_visible(hud, hud.country.tiles[2], !own);
  gsg::ui::set_tile_visible(hud, hud.country.tiles[4], !own);
  gsg::ui::set_meter_visible(hud, hud.country.meters[0], !own);
  gsg::ui::set_meter_visible(hud, hud.country.meters[1], !own);
  const auto report = country ? gsg::make_country_report(world, sim_time.clock().current_date(),
                                                         country->id)
                              : std::nullopt;
  if (!report) {
    clear_country_figures(hud);
    return;
  }

  const auto& tiles = hud.country.tiles;
  gsg::ui::set_tile(hud, tiles[0], format_people(report->population));
  // Income per person is a real figure in US dollars with its year (D-016); the
  // game's own GDP is an index, so dividing it by people would mean nothing.
  std::string income = k_no_data;
  std::string income_caption = "Income per person";
  if (const auto it = gdp_pc_index.find(country->id); it != gdp_pc_index.end() && it->second.value) {
    const auto& row = it->second;
    income = format_dollars(*row.value);
    if (row.year) {
      income_caption = "Per person, " + std::to_string(*row.year);
      if (row.status == gsg::data::StatStatus::Estimated) {
        income_caption += " est.";
      }
    }
  }
  gsg::ui::set_tile(hud, tiles[1], income, TextStyle::Heading, income_caption);
  gsg::ui::set_tile(hud, tiles[2], format_money(treasury_musd(world, *country, report->treasury)),
                    report->treasury < 0.0 ? TextStyle::Bad : TextStyle::Heading);
  std::string debt_caption = "Debt";
  if (const auto it = debt_index.find(country->id); it != debt_index.end() && it->second.value) {
    debt_caption = "Debt (real: " + format_fixed(*it->second.value, 0) + "% of GDP)";
  }
  gsg::ui::set_tile(hud, tiles[3], format_money(treasury_musd(world, *country, report->debt)),
                    TextStyle::Heading, debt_caption);
  gsg::ui::set_tile(hud, tiles[4], format_fixed(report->army_strength, 0));
  gsg::ui::set_tile(hud, tiles[5], format_percent(report->readiness),
                    strong(tone_low_bad(report->readiness, 0.50, 0.25)));

  const auto& meters = hud.country.meters;
  MeterView approval = share_meter(report->approval, tone_low_bad(report->approval, 0.40, 0.25));
  MeterView unrest = share_meter(report->unrest, tone_high_bad(report->unrest, 0.30, 0.50));
  if (own) {
    approval.trend = stock_trend(k_trend_approval, 0.002);
    unrest.trend = stock_trend(k_trend_unrest, 0.002, /*up_is_good=*/false);
  }
  // The worst stage any region has reached: grumbling, protests, strikes and
  // riots, insurgency, civil war.
  if (report->worst_stage != gsg::UnrestStage::Calm) {
    unrest.note = "Worst region: " + std::string(gsg::unrest_stage_name(report->worst_stage));
    unrest.note_tone =
        report->worst_stage >= gsg::UnrestStage::StrikesRiots ? TextStyle::Warning : TextStyle::Muted;
  }
  gsg::ui::set_meter(hud, meters[0], approval);
  gsg::ui::set_meter(hud, meters[1], unrest);
  for (int engine = 0; engine < 3; ++engine) {
    gsg::ui::set_meter(hud, meters[static_cast<std::size_t>(engine) + 2],
                       engine_meter(world, *country, engine));
  }
}

// The player's country at the left of the top bar.
void refresh_player_badge(gsg::ui::PlayHud& hud, const gsg::WorldState& world) {
  const auto* player = world.find_country(world.player_country());
  if (!player) {
    gsg::ui::set_player_badge(hud, "No country", 72, 80, 90);
    return;
  }
  // Green marks the player's own country everywhere, as on the globe.
  gsg::ui::set_player_badge(hud, display_or_id(player->name, player->id), 120, 230, 150);
}

namespace {

// The player's companies: favored first, then the most experienced.
void refresh_roster(gsg::ui::PlayHud& hud, const gsg::WorldState& world, const gsg::CountryState& c) {
  std::vector<const gsg::Company*> all;
  std::size_t proven = 0;
  for (const auto& co : world.forces().companies()) {
    if (co.owner == c.id) {
      all.push_back(&co);
      proven += gsg::company_tier(co) >= gsg::CompanyTier::Veteran ? 1 : 0;
    }
  }
  std::stable_sort(all.begin(), all.end(), [](const auto* a, const auto* b) {
    return a->favored != b->favored ? a->favored : a->experience > b->experience;
  });
  std::vector<gsg::ui::RosterEntry> rows;
  for (const auto* co : all) {
    if (rows.size() == gsg::ui::k_roster_rows) break;
    gsg::ui::RosterEntry row;
    row.name = co->name;
    if (const auto at = row.name.rfind(" Company"); at != std::string::npos && at + 8 == row.name.size()) {
      row.name.resize(at);
    }
    row.favored = co->favored;
    const auto tier = gsg::company_tier(*co);
    row.tier = gsg::company_tier_name(tier);
    row.tier_tone = tier >= gsg::CompanyTier::Veteran   ? TextStyle::Warning
                    : tier == gsg::CompanyTier::Regular ? TextStyle::Body
                                                        : TextStyle::Muted;
    row.progress = gsg::tier_progress(co->experience);
    if (co->engagement != 0) {
      row.place = "In battle";
      row.place_tone = TextStyle::Bad;
    } else if (gsg::needs_rotation(*co)) {
      row.place = "Needs rest";
      row.place_tone = TextStyle::Warning;
    } else {
      const auto it = std::find_if(world.regions().begin(), world.regions().end(),
                                   [&](const auto& r) { return r.id == co->region; });
      row.place = it != world.regions().end() ? display_or_id(it->name, it->id) : co->region;
    }
    rows.push_back(std::move(row));
  }
  std::string summary;
  if (proven > 0) summary = std::to_string(proven) + (proven == 1 ? " veteran" : " veterans");
  if (all.size() > rows.size()) {
    summary += (summary.empty() ? "" : ", ") + std::to_string(all.size() - rows.size()) + " more on the map";
  }
  gsg::ui::set_roster(hud, rows, summary);
}

void refresh_military_page(gsg::ui::PlayHud& hud, const gsg::WorldState& world,
                           const gsg::CountryState& c) {
  const auto& n = c.inertia;
  const auto& forces = hud.military[0].tiles;
  const auto& condition = hud.military[1].meters;

  // Credible defence: what an AI weighs before it attacks (assessment.hpp):
  // the army, raised by doctrine gained since the start, plus half of each
  // ally's army.
  double defence = std::max(0.0, c.army_strength) *
                   (1.0 + (n.seeded ? std::max(0.0, n.doctrine - n.anchor[2]) : 0.0));
  for (const auto& ally : world.countries()) {
    if (ally.id != c.id && world.allied(c.id, ally.id)) {
      defence += gsg::AssessmentParams::k_allied_projection * std::max(0.0, ally.army_strength);
    }
  }
  // Wounded heal only away from the front (P2d): a company with a quarter or
  // more of its men wounded should rotate out.
  int companies = 0;
  int tired = 0;
  for (const auto& co : world.forces().companies()) {
    if (co.owner == c.id) {
      ++companies;
      tired += gsg::needs_rotation(co) ? 1 : 0;
    }
  }
  gsg::ui::set_tile(hud, forces[0], std::to_string(companies));
  const bool deters = gsg::ratchet_tier(c, gsg::Ratchet::CredibleDeterrent) > 0;
  // Figures that only matter at times stay away until they do.
  gsg::ui::set_tile_visible(hud, forces[3], deters || defence >= c.army_strength + 0.5);
  gsg::ui::set_tile_visible(hud, forces[5], c.last_army_tied_down >= 0.5);
  gsg::ui::set_tile(hud, forces[3], format_fixed(defence, 0),
                    deters ? TextStyle::Good : TextStyle::Heading,
                    deters ? "Defence, deters attack" : "Defence with allies");
  gsg::ui::set_tile(hud, forces[5], format_fixed(c.last_army_tied_down, 0), TextStyle::Warning);

  gsg::ui::set_meter(hud, condition[0],
                     share_meter(c.readiness, tone_low_bad(c.readiness, 0.50, 0.25)));
  gsg::ui::set_meter(hud, condition[1], engine_meter(world, c, 2));
  MeterView tiredness;
  tiredness.value = k_no_data;
  if (n.seeded) {
    // The tick is where a country starts asking for peace.
    const double limit = gsg::ForcesParams::k_peace_exhaustion;
    tiredness = share_meter(n.war_exhaustion, tone_high_bad(n.war_exhaustion, limit / 2.0, limit));
    tiredness.mark = limit;
    if (n.war_exhaustion >= limit) {
      tiredness.note = "The country wants peace";
      tiredness.note_tone = TextStyle::Bad;
    }
  }
  gsg::ui::set_meter(hud, condition[2], tiredness);

  // Public support matters while there is a war to support.
  const bool wartime = std::any_of(world.countries().begin(), world.countries().end(),
                                   [&](const auto& o) { return world.at_war(c.id, o.id); });
  gsg::ui::set_meter_visible(hud, condition[3], wartime);
  if (wartime) {
    using W = gsg::WarSupportParams;
    const double support = gsg::war_support(world, c.id);
    MeterView view = share_meter(support, tone_low_bad(support, W::k_low, W::k_peace));
    view.mark = W::k_low;
    if (support < W::k_low) {
      view.note = "So low that unrest grows";
      view.note_tone = strong(view.tone);
    } else if (gsg::defending_war(world, c.id)) {
      view.note = "Higher because you were attacked";
    }
    gsg::ui::set_meter(hud, condition[3], view);
  }

  const double experience = gsg::veteran_experience_floor(c);
  gsg::ui::set_tile(hud, forces[2], format_percent(c.military_spending));
  gsg::ui::set_tile(hud, forces[1],
                    format_money(world.forces().summary_of(c.id).upkeep_musd_year));
  gsg::ui::set_tile_visible(hud, forces[4], experience >= 0.005);
  gsg::ui::set_tile(hud, forces[4], format_percent(experience));
  gsg::ui::set_tile_visible(hud, forces[6], tired > 0);
  gsg::ui::set_tile(hud, forces[6], std::to_string(tired), TextStyle::Warning);
}

void refresh_trade_page(gsg::ui::PlayHud& hud, const gsg::WorldState& world,
                        const gsg::CountryState& c) {
  // Exports and imports share one scale, so the longer bar is the bigger flow.
  const double most = std::max(c.goods_exports, c.goods_imports);
  const auto flow = [&](double amount) {
    MeterView v;
    v.level = most > 0.0 ? amount / most : 0.0;
    v.value = format_fixed(amount, 0) + " units";
    return v;
  };
  gsg::ui::set_meter(hud, hud.trade[0].meters[0], flow(c.goods_exports));
  gsg::ui::set_meter(hud, hud.trade[0].meters[1], flow(c.goods_imports));

  // Supply chains (stage 6a) and what makes them resilient (P2e).
  MeterView none;
  none.value = k_no_data;
  const double supplied = c.industry.supply_factor;
  const double missing = c.industry_explain.missing;
  gsg::ui::set_meter(hud, hud.trade[1].meters[0],
                     c.industry.active() ? share_meter(supplied, tone_low_bad(supplied, 0.98, 0.90))
                                         : none);
  gsg::ui::set_meter(hud, hud.trade[1].meters[1],
                     c.industry.trades() ? share_meter(missing, tone_high_bad(missing, 0.02, 0.10))
                                         : none);
  gsg::ui::set_meter(hud, hud.trade[2].meters[0], engine_meter(world, c, 0));
  gsg::ui::set_meter(hud, hud.trade[2].meters[1], share_meter(gsg::immediate_diversion(c)));
}

void clear_cards(gsg::ui::PlayHud& hud, const std::vector<gsg::ui::PlayCard>& cards) {
  MeterView none;
  none.value = k_no_data;
  for (const auto& card : cards) {
    for (const auto& tile : card.tiles) {
      gsg::ui::set_tile(hud, tile, k_no_data);
    }
    for (const auto& meter : card.meters) {
      gsg::ui::set_meter(hud, meter, none);
    }
  }
}

} // namespace

// Military and trade pages.
void refresh_info_cards(gsg::ui::PlayHud& hud, const gsg::WorldState& world) {
  const auto* c = world.find_country(world.player_country());
  if (!c) {
    clear_cards(hud, hud.military);
    gsg::ui::set_roster(hud, {}, "");
    clear_cards(hud, hud.trade);
    return;
  }
  refresh_military_page(hud, world, *c);
  refresh_roster(hud, world, *c);
  refresh_trade_page(hud, world, *c);
}

} // namespace gsg::game
