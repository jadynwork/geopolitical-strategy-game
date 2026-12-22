#include "gsg/game/hud.hpp"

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

[[nodiscard]] std::string display_or_id(const std::string& name,
                                        const std::string& id) {
  if (!name.empty()) {
    return name;
  }
  if (!id.empty()) {
    return id;
  }
  return "(unknown)";
}

[[nodiscard]] std::string country_status_text(
    const gsg::borders::LookupResult& place) {
  if (!place.found) {
    return "Ocean";
  }
  return display_or_id(place.country_name, place.iso);
}

[[nodiscard]] std::string region_status_text(
    const gsg::borders::LookupResult& place, const gsg::WorldState& world) {
  if (!place.found) {
    return k_empty_place;
  }
  if (!place.has_region) {
    return "No region";
  }
  const gsg::RegionState* live = nullptr;
  for (const auto& region : world.regions()) {
    if (region.id == place.region_id) {
      live = &region;
      break;
    }
  }
  const std::string name =
      live ? display_or_id(live->name, live->id)
           : display_or_id(place.region_name, place.region_id);
  if (!live) {
    return name;
  }
  char buf[160];
  const double pop = live->population;
  if (pop >= 1000000.0) {
    std::snprintf(buf, sizeof(buf), "%s  %.1fM  unrest %.0f%%", name.c_str(),
                  pop / 1000000.0, live->unrest * 100.0);
  } else if (pop >= 1000.0) {
    std::snprintf(buf, sizeof(buf), "%s  %.0fk  unrest %.0f%%", name.c_str(),
                  pop / 1000.0, live->unrest * 100.0);
  } else {
    std::snprintf(buf, sizeof(buf), "%s  %.0f  unrest %.0f%%", name.c_str(), pop,
                  live->unrest * 100.0);
  }
  const gsg::UnrestStage stage = gsg::unrest_stage(*live);
  if (stage == gsg::UnrestStage::Calm) {
    return buf;
  }
  return std::string(buf) + "  " + std::string(gsg::unrest_stage_name(stage));
}

void set_button_text(gsg::ui::Ui& ui, gsg::ui::WidgetId id, const char* text) {
  if (auto* widget = ui.find(id)) {
    widget->text = text;
  }
}

[[nodiscard]] std::string format_fixed(double v, int decimals) {
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%.*f", decimals, v);
  // A tiny negative rounds to "-0.0"; show it as zero.
  if (buf[0] == '-' && std::strspn(buf + 1, "0.") == std::strlen(buf + 1)) {
    return buf + 1;
  }
  return buf;
}

// A 0-to-1 share (unrest, approval, a slider level) as a whole percentage.
[[nodiscard]] std::string format_percent(double share) {
  return format_fixed(share * 100.0, 0) + "%";
}

// Population in a short form, so a large count does not run into the next
// column: 1.46 bn, 42.6 m, 384 k, or the whole number below a thousand.
[[nodiscard]] std::string format_people(double n) {
  char buf[32];
  if (n >= 1e9) {
    std::snprintf(buf, sizeof(buf), "%.2f bn", n / 1e9);
  } else if (n >= 1e6) {
    std::snprintf(buf, sizeof(buf), "%.1f m", n / 1e6);
  } else if (n >= 1e3) {
    std::snprintf(buf, sizeof(buf), "%.0f k", n / 1e3);
  } else {
    std::snprintf(buf, sizeof(buf), "%.0f", n);
  }
  return buf;
}

void mark_speed_buttons(gsg::ui::PlayHud& hud, std::uint32_t speed) {
  auto mark = [&](gsg::ui::WidgetId id, bool on, const char* label) {
    set_button_text(hud.ui, id, label);
    if (auto* button = hud.ui.find(id)) {
      button->selected = on;
    }
  };
  mark(hud.speed_day_btn, speed == 1, "1d/s");
  mark(hud.speed_week_btn, speed == 7, "7d/s");
  mark(hud.speed_month_btn, speed == 30, "30d/s");
}

/// H shows the legend. It stays hidden otherwise: diplomacy already reaches
/// the bottom of the left column, so there is no chrome that is neither a
/// panel nor the globe.
void layout_playing_legend(gsg::ui::PlayHud& hud, gsg::ui::ControlsLegend& legend,
                           int width, int height) {
  gsg::ui::layout_controls_legend(hud.ui, legend, width, height);
}

void refresh_top_bar(gsg::ui::PlayHud& hud,
                     const gsg::ui::SimTimeController& sim_time, bool show_adm1,
                     const char* frame_text) {
  const auto& clock = sim_time.clock();
  (void)hud.ui.set_label_text(hud.date_label, clock.current_date().to_string());
  (void)hud.ui.set_label_text(hud.state_label, clock.paused() ? "PAUSED" : "PLAY");
  set_button_text(hud.ui, hud.pause_btn, clock.paused() ? "Play" : "Pause");
  mark_speed_buttons(hud, clock.speed());
  (void)hud.ui.set_label_text(hud.adm1_label,
                              show_adm1 ? "Regions ON (R)" : "Regions OFF (R)");
  if (frame_text) {
    (void)hud.ui.set_label_text(hud.frame_label, frame_text);
  }
}

void set_overview_value(gsg::ui::PlayHud& hud, gsg::ui::WidgetId id,
                       const std::string& value) {
  std::string text = value;
  // Value column is shared; keep a figure from running across the panel.
  // Count code points, not bytes, so a name is never cut inside a UTF-8
  // sequence ("Lourenço" must not end in half of "ç").
  constexpr std::size_t k_max_chars = 40;
  text.resize(gsg::text::prefix_bytes(text, k_max_chars));
  (void)hud.ui.set_label_text(id, std::move(text));
}

// World state has no flag color. A stable palette entry keeps the swatch
// distinct per country without inventing a stored field.
[[nodiscard]] std::array<std::uint8_t, 3> country_swatch_rgb(
    std::string_view iso) {
  static constexpr std::array<std::uint8_t, 3> k_palette[] = {
      {176, 48, 48},  {32, 92, 168},  {36, 120, 72},  {196, 148, 42},
      {112, 56, 148}, {168, 84, 36},  {36, 128, 140}, {148, 52, 88},
      {72, 96, 48},   {48, 72, 140},  {160, 64, 64},  {40, 100, 120},
  };
  unsigned hash = 2166136261u;
  for (unsigned char c : iso) {
    hash ^= c;
    hash *= 16777619u;
  }
  return k_palette[hash % (sizeof(k_palette) / sizeof(k_palette[0]))];
}

void set_swatch(gsg::ui::PlayHud& hud, std::string_view iso) {
  if (iso.empty()) {
    (void)hud.ui.set_fill(hud.overview_swatch, 72, 80, 90, 255);
    return;
  }
  const auto rgb = country_swatch_rgb(iso);
  (void)hud.ui.set_fill(hud.overview_swatch, rgb[0], rgb[1], rgb[2], 255);
}

[[nodiscard]] const gsg::data::Country* find_data_country(
    const gsg::data::WorldData& data, std::string_view iso_or_id) noexcept {
  if (iso_or_id.empty()) {
    return nullptr;
  }
  for (const auto& country : data.countries) {
    if (country.id == iso_or_id || country.iso2 == iso_or_id) {
      return &country;
    }
  }
  return nullptr;
}

[[nodiscard]] const char* government_text(gsg::data::GovernmentType type) noexcept {
  switch (type) {
    case gsg::data::GovernmentType::presidential_republic:
      return "Presidential republic";
    case gsg::data::GovernmentType::parliamentary_republic:
      return "Parliamentary republic";
    case gsg::data::GovernmentType::constitutional_monarchy:
      return "Constitutional monarchy";
    case gsg::data::GovernmentType::absolute_monarchy:
      return "Absolute monarchy";
    case gsg::data::GovernmentType::one_party_state:
      return "One-party state";
  }
  return k_unavailable;
}

void set_overview_politics(gsg::ui::PlayHud& hud, const gsg::data::Country* facts) {
  const bool has_government = facts && facts->government.has_value();
  const bool has_leader = facts && facts->leader && !facts->leader->empty();
  gsg::ui::set_content_visible(hud, hud.overview_gov_label, has_government);
  gsg::ui::set_content_visible(hud, hud.overview_gov_value, has_government);
  gsg::ui::set_content_visible(hud, hud.overview_leader_label, has_leader);
  gsg::ui::set_content_visible(hud, hud.overview_leader_value, has_leader);
  if (has_government) {
    set_overview_value(hud, hud.overview_gov_value,
                       government_text(*facts->government));
  }
  if (has_leader) {
    set_overview_value(hud, hud.overview_leader_value, *facts->leader);
  }
}

[[nodiscard]] StatIndex load_stat_index(const std::string& world_dir, const std::string& indicator) {
  namespace fs = std::filesystem;
  StatIndex index;
  const fs::path csv =
      fs::path{world_dir}.parent_path() / "statistics" / "indicators.csv";
  std::ifstream in(csv, std::ios::binary);
  if (!in) {
    return index;
  }
  std::stringstream buffer;
  buffer << in.rdbuf();
  std::string error;
  for (auto& row : gsg::data::parse_statistics_csv(buffer.str(), error)) {
    if (row.indicator == indicator) {
      index.emplace(row.iso3, std::move(row));
    }
  }
  return index;
}

// Debt row value: the game's own debt, then the sourced reference value. The
// year and source are not shown here, so the value fits its column.
[[nodiscard]] std::string debt_value_text(double sim_debt,
                                          const StatIndex& index,
                                          const std::string& iso3) {
  // Four digits and up drop the decimal, so the figure stays in its column.
  std::string text = format_fixed(sim_debt, sim_debt >= 1000.0 ? 0 : 1);
  const auto it = index.find(iso3);
  if (it == index.end() || !it->second.value) {
    return text;
  }
  text += " ref ";
  text += format_fixed(*it->second.value, 0) + "%";
  return text;
}

// GDP per person in current US dollars, from the PR 16 pack, with its year. The
// game's own GDP is an index in game units, not money, so dividing it
// by population gives a number that means nothing. Without a sourced row the
// line says unavailable.
[[nodiscard]] std::string gdp_per_person_text(const StatIndex& index,
                                              const std::string& iso3) {
  const auto it = index.find(iso3);
  if (it == index.end() || !it->second.value) {
    return k_unavailable;
  }
  // Value and year only, like the Debt row, so the text fits its column. The
  // tag is added only for an estimate, since a sourced value needs no mark.
  const auto& row = it->second;
  std::string text = format_fixed(*row.value, 0);
  if (row.year) {
    text += "  (" + std::to_string(*row.year);
    if (row.status == gsg::data::StatStatus::Estimated) {
      text += ", est.";
    }
    text += ")";
  }
  return text;
}

void clear_overview(gsg::ui::PlayHud& hud) {
  (void)hud.ui.set_label_text(hud.overview_name, k_unavailable);
  set_swatch(hud, {});
  gsg::ui::set_content_visible(hud, hud.overview_gov_label, false);
  gsg::ui::set_content_visible(hud, hud.overview_gov_value, false);
  gsg::ui::set_content_visible(hud, hud.overview_leader_label, false);
  gsg::ui::set_content_visible(hud, hud.overview_leader_value, false);
  const gsg::ui::WidgetId values[] = {
      hud.overview_pop_value,        hud.overview_gdp_value,
      hud.overview_per_value,        hud.overview_treasury_value,
      hud.overview_approval_value,   hud.overview_stability_value,
      hud.overview_debt_value,       hud.overview_army_value,
      hud.overview_upkeep_value,     hud.overview_unrest_value,
      hud.overview_resources_value};
  for (const gsg::ui::WidgetId id : values) {
    set_overview_value(hud, id, k_unavailable);
  }
  for (const gsg::ui::WidgetId id : hud.overview_engine_values) {
    set_overview_value(hud, id, k_unavailable);
  }
}

// The held milestone of each engine, shortest name first in importance.
[[nodiscard]] std::string engine_milestone(const gsg::CountryState& c, int engine) {
  using gsg::Ratchet;
  switch (engine) {
    case 0:
      if (gsg::ratchet_tier(c, Ratchet::IndispensableSupplier) > 0) return "Indispensable supplier";
      if (gsg::ratchet_tier(c, Ratchet::SanctionResistant) > 0) return "Sanction-resistant";
      return "";
    case 1:
      if (gsg::ratchet_tier(c, Ratchet::DurableInstitutions) > 0) return "Durable institutions";
      if (gsg::ratchet_tier(c, Ratchet::TrustedBorrower) > 0) return "Trusted borrower";
      return "";
    default:
      if (gsg::ratchet_tier(c, Ratchet::CredibleDeterrent) > 0) return "Credible deterrent";
      if (gsg::ratchet_tier(c, Ratchet::VeteranDoctrine) >= 2) return "Elite veteran doctrine";
      if (gsg::ratchet_tier(c, Ratchet::VeteranDoctrine) == 1) return "Veteran doctrine";
      return "";
  }
}

// Economy, legitimacy and military lines on the country card (P3b): level,
// velocity (the player's only: other countries keep no history) and the
// milestone held. Trust takes the old Stability row.
void refresh_overview_engines(gsg::ui::PlayHud& hud, const gsg::WorldState& world,
                              const gsg::CountryState& c) {
  const auto& n = c.inertia;
  if (!n.seeded) {
    set_overview_value(hud, hud.overview_stability_value, k_unavailable);
    for (const auto id : hud.overview_engine_values) {
      set_overview_value(hud, id, k_unavailable);
    }
    return;
  }
  set_overview_value(hud, hud.overview_stability_value, format_percent(n.institutional_trust));
  const double level[] = {n.industrial_depth, n.institutional_trust, n.doctrine};
  // stock_trends() keeps depth, doctrine, trust in that order.
  const std::size_t trend[] = {0, 2, 1};
  const bool player = c.id == world.player_country();
  for (std::size_t k = 0; k < hud.overview_engine_values.size(); ++k) {
    std::string text = format_percent(level[k]);
    if (player) {
      text += " " + stock_velocity(stock_trends().stocks[trend[k]]);
    }
    const std::string milestone = engine_milestone(c, static_cast<int>(k));
    if (!milestone.empty()) {
      text += "  " + milestone;
    }
    set_overview_value(hud, hud.overview_engine_values[k], text);
  }
}

// The newest milestone of the last 30 days at the tab bar's right, the
// player's own first (P3b).
void refresh_milestone_notice(gsg::ui::PlayHud& hud, const gsg::WorldState& world) {
  constexpr std::uint64_t k_notice_days = 30;
  const auto today = world.forces().day();
  const gsg::MilestoneEvent* pick = nullptr;
  for (const auto& e : world.milestones()) {
    if (today > e.day + k_notice_days) {
      continue;
    }
    const bool mine = e.country == world.player_country();
    if (!pick || mine || pick->country != world.player_country()) {
      pick = &e;  // newest last, so a later one wins unless the earlier was ours
    }
  }
  if (!pick) {
    gsg::ui::set_content_visible(hud, hud.notice_label, false);
    return;
  }
  (void)hud.ui.set_label_text(hud.notice_label, gsg::milestone_text(world, *pick));
  gsg::ui::set_content_visible(hud, hud.notice_label, true);
}

// Inspector values sit in their own label beside the key label.
void set_insp_value(gsg::ui::Ui& ui, gsg::ui::WidgetId id,
                    const std::string& value) {
  constexpr std::size_t k_max_chars = 40;
  std::string text = value;
  if (text.size() > k_max_chars) {
    text.resize(k_max_chars);
  }
  (void)ui.set_label_text(id, std::move(text));
}

} // namespace gsg::game
