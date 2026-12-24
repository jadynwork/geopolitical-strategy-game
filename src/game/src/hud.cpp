#include "gsg/game/hud.hpp"

#include "gsg/game/budget.hpp"
#include "gsg/game/play_pages.hpp"
#include "gsg/sim/assessment.hpp"
#include "gsg/sim/diplomacy.hpp"
#include "gsg/sim/forces.hpp"
#include "gsg/sim/inertia.hpp"
#include "gsg/sim/laws.hpp"
#include "gsg/sim/macro.hpp"
#include "gsg/sim/politics.hpp"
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
// column: 1.46B, 42.6M, 384K, or the whole number below a thousand.
[[nodiscard]] std::string format_people(double n) {
  char buf[32];
  if (n >= 1e9) {
    std::snprintf(buf, sizeof(buf), "%.2fB", n / 1e9);
  } else if (n >= 1e6) {
    std::snprintf(buf, sizeof(buf), "%.*fM", n >= 1e8 ? 0 : 1, n / 1e6);
  } else if (n >= 1e3) {
    std::snprintf(buf, sizeof(buf), "%.0fK", n / 1e3);
  } else {
    std::snprintf(buf, sizeof(buf), "%.0f", n);
  }
  return buf;
}

[[nodiscard]] std::string format_soldiers(double strength) {
  return format_people(std::max(0.0, strength) * gsg::EconomyParams::k_personnel_per_strength);
}

[[nodiscard]] std::string format_money(double musd) {
  double v = std::fabs(musd);
  const char* unit = "M";
  if (v >= 999500.0) {
    v /= 1e6;
    unit = "T";
  } else if (v >= 999.5) {
    v /= 1e3;
    unit = "B";
  }
  std::string text = format_fixed(v, v < 9.95 ? 1 : 0);
  if (text.ends_with(".0")) {
    text.resize(text.size() - 2);
  }
  if (text == "0") {
    return "$0";
  }
  return (musd < 0.0 ? "-$" : "$") + text + unit;
}

[[nodiscard]] std::string format_dollars(double usd) {
  std::string text = format_fixed(usd, 0);
  for (std::size_t at = text.size(); at > 3 && text[at - 4] != '-';) {
    at -= 3;
    text.insert(at, ",");
  }
  return "$" + text;
}

[[nodiscard]] std::string format_money_change(double musd) {
  const std::string text = format_money(musd);
  return text == "$0" || text.front() == '-' ? text : "+" + text;
}

[[nodiscard]] double treasury_musd(const gsg::WorldState& world,
                                   const gsg::CountryState& country, double units) {
  const double per = gsg::money_per_musd(world, country.id);
  return per > 0.0 ? units / per : 0.0;
}

[[nodiscard]] double cash_musd(const gsg::WorldState& world, const gsg::CountryState& country,
                               double units) {
  return treasury_musd(world, country, std::max(0.0, units));
}

[[nodiscard]] PoliticsLine politics_line(const gsg::WorldState& world,
                                          const gsg::CountryState& c) {
  using gsg::ui::TextStyle;
  if (!c.politics.seeded) {
    return {};
  }
  if (c.politics.regime != gsg::Regime::Democracy) {
    if (gsg::coup_risk(c.politics)) {
      return {"Coup risk: the army may seize power", TextStyle::Bad};
    }
    if (c.politics.coup_risk_days > 0) {
      return {"Coup brewing: the army is losing patience", TextStyle::Warning};
    }
    return {};
  }
  const long long days = gsg::days_to_election(world, c);
  if (days < 0) {
    return {};
  }
  const auto count = [](long long n, const char* unit) {
    return std::to_string(n) + " " + unit + (n == 1 ? "" : "s");
  };
  const std::string when = days >= 730  ? count(days / 365, "year")
                           : days >= 60 ? count(days / 30, "month")
                                        : count(days, "day");
  const bool losing = gsg::election_vote_share(c) < gsg::PoliticsParams::k_win_share;
  const bool soon = days < 365;
  return {"Election in " + when + (!soon ? "" : losing ? ", you would lose" : ", you would win"),
          soon && losing ? TextStyle::Warning : TextStyle::Body};
}

[[nodiscard]] std::string format_date(const gsg::CalendarDate& date) {
  static constexpr const char* k_months[] = {
      "January", "February", "March",     "April",   "May",      "June",
      "July",    "August",   "September", "October", "November", "December"};
  if (!date.is_valid()) {
    return date.to_string();
  }
  return std::to_string(date.day) + " " + k_months[date.month - 1] + " " +
         std::to_string(date.year);
}

[[nodiscard]] double mean_unrest(const gsg::WorldState& world, std::string_view country) {
  double sum = 0.0;
  std::size_t owned = 0;
  for (const auto& region : world.regions()) {
    if (region.country == country) {
      sum += region.unrest;
      ++owned;
    }
  }
  return owned > 0 ? sum / static_cast<double>(owned) : 0.0;
}

[[nodiscard]] gsg::ui::TextStyle tone_high_bad(double v, double warn, double bad) noexcept {
  return v >= bad    ? gsg::ui::TextStyle::Bad
         : v >= warn ? gsg::ui::TextStyle::Warning
                     : gsg::ui::TextStyle::Body;
}

[[nodiscard]] gsg::ui::TextStyle tone_low_bad(double v, double warn, double bad) noexcept {
  return v <= bad    ? gsg::ui::TextStyle::Bad
         : v <= warn ? gsg::ui::TextStyle::Warning
                     : gsg::ui::TextStyle::Body;
}

void mark_speed_buttons(gsg::ui::PlayHud& hud, std::uint32_t speed) {
  auto mark = [&](gsg::ui::WidgetId id, bool on) {
    if (auto* button = hud.ui.find(id)) {
      button->selected = on;
    }
  };
  mark(hud.speed_day_btn, speed == 1);
  mark(hud.speed_week_btn, speed == 7);
  mark(hud.speed_month_btn, speed == 30);
}

/// H shows the legend. It stays hidden otherwise: diplomacy already reaches
/// the bottom of the left column, so there is no chrome that is neither a
/// panel nor the globe.
void layout_playing_legend(gsg::ui::PlayHud& hud, gsg::ui::ControlsLegend& legend,
                           int width, int height) {
  gsg::ui::layout_controls_legend(hud.ui, legend, hud.ui.to_layout(width), hud.ui.to_layout(height));
}

void refresh_top_bar(gsg::ui::PlayHud& hud, const gsg::WorldState& world,
                     const gsg::ui::SimTimeController& sim_time) {
  using gsg::ui::TextStyle;
  const auto& clock = sim_time.clock();
  const std::string date = format_date(clock.current_date());
  // The last command's result stays for five seconds of play, however many
  // days those are, and as long as the game is paused.
  constexpr std::uint64_t k_message_seconds = 5;
  const std::uint64_t today = clock.day_index();
  if (const auto* shown = hud.ui.find(hud.message_label)) {
    if (shown->text != hud.message_seen || today < hud.message_day) {
      hud.message_seen = shown->text;
      hud.message_day = today;
    } else if (!shown->text.empty() && today >= hud.message_day + k_message_seconds * clock.speed()) {
      (void)hud.ui.set_label_text(hud.message_label, "");
      hud.message_seen.clear();
    }
  }
  (void)hud.ui.set_label_text(hud.date_label, date);
  (void)hud.ui.set_label_text(hud.state_label, clock.paused() ? "Paused" : "");
  set_button_text(hud.ui, hud.pause_btn, clock.paused() ? "Play" : "Pause");
  mark_speed_buttons(hud, clock.speed());

  const auto* c = world.find_country(world.player_country());
  if (!c) {
    for (std::size_t i = 0; i < hud.top_stats.size(); ++i) {
      gsg::ui::set_top_stat(hud, i, k_no_data, TextStyle::Heading, gsg::ui::Trend::None);
    }
    return;
  }
  const auto plain = [](TextStyle tone) {
    return tone == TextStyle::Body ? TextStyle::Heading : tone;
  };
  const double unrest = mean_unrest(world, c->id);
  gsg::ui::set_top_stat(hud, 0, format_money(cash_musd(world, *c, c->treasury)),
                        c->treasury <= 0.0 ? TextStyle::Bad : TextStyle::Heading,
                        stock_trend(k_trend_treasury, std::fabs(c->treasury) * 0.01));
  const double debt = debt_to_gdp(world, *c);
  gsg::ui::set_top_stat(hud, 1, format_money(treasury_musd(world, *c, c->debt)),
                        plain(debt_tone(*c, debt)),
                        stock_trend(k_trend_debt, std::max(0.001, debt * 0.005),
                                    /*up_is_good=*/false));
  gsg::ui::set_top_stat(hud, 2, format_percent(c->approval),
                        plain(tone_low_bad(c->approval, 0.40, 0.25)),
                        stock_trend(k_trend_approval, 0.002));
  gsg::ui::set_top_stat(hud, 3, format_percent(unrest),
                        plain(tone_high_bad(unrest, 0.30, 0.50)),
                        stock_trend(k_trend_unrest, 0.002, /*up_is_good=*/false));
  gsg::ui::set_top_stat(hud, 4, format_soldiers(c->army_strength), TextStyle::Heading,
                        stock_trend(k_trend_army, std::max(0.01, c->army_strength * 0.005)));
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

void set_country_swatch(gsg::ui::PlayHud& hud, gsg::ui::WidgetId swatch,
                        const gsg::WorldState& world, std::string_view iso) {
  if (iso.empty()) {
    (void)hud.ui.set_fill(swatch, 72, 80, 90, 255);
    return;
  }
  if (iso == world.player_country()) {
    (void)hud.ui.set_fill(swatch, 120, 230, 150, 255);
    return;
  }
  const auto rgb = country_swatch_rgb(iso);
  (void)hud.ui.set_fill(swatch, rgb[0], rgb[1], rgb[2], 255);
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
  return k_no_data;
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

[[nodiscard]] NextMilestone next_milestone(const gsg::CountryState& c, int engine) {
  using gsg::Ratchet;
  using P = gsg::InertiaParams;
  const auto tier = [&](Ratchet r) { return gsg::ratchet_tier(c, r); };
  switch (engine) {
    case 0:
      if (tier(Ratchet::SanctionResistant) == 0) return {"Sanction-resistant", P::k_sanction_resistant_up};
      if (tier(Ratchet::IndispensableSupplier) == 0) return {"Indispensable supplier", P::k_indispensable_up};
      return {};
    case 1:
      if (tier(Ratchet::TrustedBorrower) == 0) return {"Trusted borrower", P::k_trusted_borrower_up};
      if (tier(Ratchet::DurableInstitutions) == 0) return {"Durable institutions", P::k_durable_institutions_up};
      return {};
    default:
      if (tier(Ratchet::VeteranDoctrine) == 0) return {"Veteran doctrine", P::k_veteran_doctrine_up_1};
      if (tier(Ratchet::VeteranDoctrine) == 1) return {"Elite veteran doctrine", P::k_veteran_doctrine_up_2};
      return {};
  }
}

[[nodiscard]] gsg::ui::MeterView engine_meter(const gsg::WorldState& world,
                                              const gsg::CountryState& c, int engine) {
  gsg::ui::MeterView view;
  const auto& n = c.inertia;
  if (!n.seeded) {
    view.value = k_no_data;
    return view;
  }
  const auto& e = c.inertia_explain;
  const auto k = static_cast<std::size_t>(engine);
  view.level = std::array{n.industrial_depth, n.institutional_trust, n.doctrine}[k];
  view.ghost = std::array{e.depth_target, e.trust_target, e.doctrine_target}[k];
  view.value = format_percent(view.level);
  if (c.id == world.player_country()) {
    static constexpr std::size_t k_trends[] = {k_trend_depth, k_trend_trust, k_trend_doctrine};
    view.trend = stock_trend(k_trends[k], 0.001);
  }
  const NextMilestone next = next_milestone(c, engine);
  view.mark = next.at;
  view.note = engine_milestone(c, engine);
  if (!view.note.empty()) {
    view.note_tone = gsg::ui::TextStyle::Good;
  } else if (next.at >= 0.0) {
    view.note = std::string("Next: ") + next.name;
  }
  return view;
}

// The newest milestone of the last 30 days at the tab bar's right, the
// player's own first (P3b).
void refresh_milestone_notice(gsg::ui::PlayHud& hud, const gsg::WorldState& world) {
  // A threat of war comes before good news.
  if (refresh_crisis_notice(hud, world)) {
    return;
  }
  using gsg::ui::DiploTopic;
  using gsg::ui::PlayTab;
  using Link = gsg::ui::PlayHud::NoticeLink;
  if (refresh_nuclear_notice(hud, world)) {
    hud.notice_opens = Link{PlayTab::Diplomacy, DiploTopic::Nuclear};
    return;
  }
  if (refresh_bodies_notice(hud, world)) {
    hud.notice_opens = Link{PlayTab::Diplomacy, DiploTopic::Bodies};
    return;
  }
  if (refresh_budget_notice(hud, world)) {
    return;
  }
  if (refresh_intel_notice(hud, world)) {
    hud.notice_opens = Link{PlayTab::Diplomacy, DiploTopic::Intelligence};
    return;
  }
  // Hired troops that went home, or did not make it.
  constexpr std::uint64_t k_contract_days = 14;
  const auto today = world.forces().day();
  if (const std::string ended =
          market_news(world, today > k_contract_days ? today - k_contract_days : 0);
      !ended.empty()) {
    gsg::ui::set_notice(hud, ended);
    hud.notice_opens = Link{PlayTab::Military, DiploTopic::Relations};
    return;
  }
  constexpr std::uint64_t k_notice_days = 30;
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
  gsg::ui::set_notice(hud, pick ? gsg::milestone_text(world, *pick) : std::string());
  if (pick && pick->country == world.player_country()) {
    // The strength it is about heads a column there.
    hud.notice_opens = Link{PlayTab::Policy, DiploTopic::Relations};
  }
}

} // namespace gsg::game
