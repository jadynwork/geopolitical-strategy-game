#include "gsg/game/policy.hpp"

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

[[nodiscard]] const gsg::CountryState* find_sim_country(
    const gsg::WorldState& world, std::string_view iso_or_id) noexcept {
  if (iso_or_id.empty()) {
    return nullptr;
  }
  if (const auto* by_id = world.find_country(iso_or_id)) {
    return by_id;
  }
  for (const auto& c : world.countries()) {
    if (c.iso2 == iso_or_id) {
      return &c;
    }
  }
  return nullptr;
}

[[nodiscard]] double read_decision_value(const gsg::CountryState& c,
                                         DecisionField field) noexcept {
  switch (field) {
    case DecisionField::Agriculture:
      return c.agriculture_spending;
    case DecisionField::Energy:
      return c.energy_spending;
    case DecisionField::Materials:
      return c.materials_spending;
    case DecisionField::Research:
      return c.research_spending;
    case DecisionField::Military:
      return c.military_spending;
    case DecisionField::Tax:
      return c.tax_rate;
    case DecisionField::Stability:
      return c.stability_spending;
    case DecisionField::Education:
      return c.education_investment;
    case DecisionField::Healthcare:
      return c.healthcare_investment;
    case DecisionField::Infrastructure:
      return c.infrastructure_investment;
    case DecisionField::PublicSpending:
      return c.spending_level;
    case DecisionField::DebtRepayment:
      return c.debt_repayment;
    case DecisionField::Policing:
      return c.policing_spending;
    case DecisionField::Welfare:
      return c.welfare_spending;
    case DecisionField::AntiCorruption:
      return c.anti_corruption_spending;
  }
  return 0.0;
}

bool apply_decision_value(gsg::WorldState& world, std::string_view country_id,
                          DecisionField field, double value) noexcept {
  switch (field) {
    case DecisionField::Agriculture:
      return world.set_agriculture_spending(country_id, value);
    case DecisionField::Energy:
      return world.set_energy_spending(country_id, value);
    case DecisionField::Materials:
      return world.set_materials_spending(country_id, value);
    case DecisionField::Research:
      return world.set_research_spending(country_id, value);
    case DecisionField::Military:
      return world.set_military_spending(country_id, value);
    case DecisionField::Tax:
      return world.set_tax_rate(country_id, value);
    case DecisionField::Stability:
      return world.set_stability_spending(country_id, value);
    case DecisionField::Education:
      return world.set_education_investment(country_id, value);
    case DecisionField::Healthcare:
      return world.set_healthcare_investment(country_id, value);
    case DecisionField::Infrastructure:
      return world.set_infrastructure_investment(country_id, value);
    case DecisionField::PublicSpending:
      return world.set_spending_level(country_id, value);
    case DecisionField::DebtRepayment:
      return world.set_debt_repayment(country_id, value);
    case DecisionField::Policing:
      return world.set_policing_spending(country_id, value);
    case DecisionField::Welfare:
      return world.set_welfare_spending(country_id, value);
    case DecisionField::AntiCorruption:
      return world.set_anti_corruption_spending(country_id, value);
  }
  return false;
}

// Slider levels run from 0 to 1 and show as a whole percentage.
[[nodiscard]] std::string format_decision_value(double v) {
  char buf[16];
  std::snprintf(buf, sizeof(buf), "%.0f%%", v * 100.0);
  return buf;
}

void set_hud_line(gsg::ui::Ui& ui, gsg::ui::WidgetId id, const char* label,
                  const std::string& value) {
  std::string line = std::string(label) + "    " + value;
  // Bitmap glyphs are 6px wide; keep a line inside the 340px column.
  constexpr std::size_t k_max_chars = 50;
  if (line.size() > k_max_chars) {
    line.resize(k_max_chars);
  }
  (void)ui.set_label_text(id, std::move(line));
}

// Pipeline bars, stock headings and the Laws card (P3a), from the player's
// inertia state.
void refresh_inertia_policy(gsg::ui::PlayHud& hud, const gsg::CountryState& player) {
  static constexpr const char* k_section_names[] = {"Economy", "Revenue & security", "Society"};
  static constexpr const char* k_stock_names[] = {"Industrial depth", "Doctrine", "Trust"};
  const auto& n = player.inertia;
  const auto& e = player.inertia_explain;
  if (!n.seeded) {
    for (std::size_t k = 0; k < hud.policy_sections.size() && k < 3; ++k) {
      (void)hud.ui.set_label_text(hud.policy_sections[k].title, k_section_names[k]);
    }
    (void)hud.ui.set_label_text(hud.laws.summary, "Laws unavailable");
    for (const auto& law : hud.laws.rows) {
      (void)hud.ui.set_label_text(law.name, "");
      (void)hud.ui.set_label_text(law.status, "");
      gsg::ui::set_content_visible(hud, law.action, false);
    }
    return;
  }
  // A row's pipeline is full when its engine's effort has caught up with the
  // engine's input, either way.
  for (std::size_t i = 0; i < hud.rows.size(); ++i) {
    const int engine = k_row_engine[i];
    if (engine < 0) {
      continue;
    }
    const double effort = n.effort[static_cast<std::size_t>(engine)];
    const double input = e.input[static_cast<std::size_t>(engine)];
    const double hi = std::max(effort, input);
    hud.rows[i].pipeline = hi > 1e-9 ? std::min(effort, input) / hi : 1.0;
  }
  const double stocks[] = {n.industrial_depth, n.doctrine, n.institutional_trust};
  for (std::size_t k = 0; k < hud.policy_sections.size() && k < 3; ++k) {
    const std::string title = std::string(k_section_names[k]) + "  " + k_stock_names[k] + " " +
                              format_percent(stocks[k]) + "  " + stock_velocity(stock_trends().stocks[k]);
    (void)hud.ui.set_label_text(hud.policy_sections[k].title, title);
  }
  const auto& gov = player.government;
  char summary[96];
  const double used = e.capacity > 0.0 ? 100.0 * e.load / e.capacity : 0.0;
  if (gov.cooldown_days > 0) {
    std::snprintf(summary, sizeof(summary), "Capital %.1f / %.0f   Next law in %u d   Bandwidth %.0f%%",
                  gov.political_capital, gsg::LawParams::k_capital_cap, gov.cooldown_days, used);
  } else {
    std::snprintf(summary, sizeof(summary), "Capital %.1f / %.0f   Laws can pass now   Bandwidth %.0f%%",
                  gov.political_capital, gsg::LawParams::k_capital_cap, used);
  }
  (void)hud.ui.set_label_text(hud.laws.summary, summary);
  const auto catalogue = gsg::law_catalogue();
  for (std::size_t i = 0; i < hud.laws.rows.size(); ++i) {
    const auto& row = hud.laws.rows[i];
    if (i >= catalogue.size()) {
      (void)hud.ui.set_label_text(row.name, "");
      (void)hud.ui.set_label_text(row.status, "");
      gsg::ui::set_content_visible(hud, row.action, false);
      continue;
    }
    const auto& law = catalogue[i];
    (void)hud.ui.set_label_text(row.name, std::string(law.name));
    char status[32];
    const bool adopted = gsg::is_adopted(gov, law.id);
    const auto error = adopted ? gsg::can_repeal(gov, law) : gsg::can_enact(gov, law);
    if (adopted) {
      std::uint32_t days = 0;
      for (std::size_t k = 0; k < gov.adopted.size() && k < gov.days_in_force.size(); ++k) {
        if (gov.adopted[k] == law.id) days = gov.days_in_force[k];
      }
      std::snprintf(status, sizeof(status), "In force %u d", days);
    } else if (error == gsg::LawError::Cooldown) {
      std::snprintf(status, sizeof(status), "Cooldown %u d", gov.cooldown_days);
    } else if (error == gsg::LawError::NotEnoughCapital) {
      std::snprintf(status, sizeof(status), "Needs %.0f capital", law.political_capital_cost);
    } else {
      std::snprintf(status, sizeof(status), "Costs %.0f", law.political_capital_cost);
    }
    (void)hud.ui.set_label_text(row.status, status);
    set_button_text(hud.ui, row.action, adopted ? "Repeal" : "Enact");
    gsg::ui::set_content_visible(hud, row.action, error == gsg::LawError::None);
  }
}

void refresh_policy_rows(gsg::ui::PlayHud& hud, const gsg::WorldState& world) {
  const auto& player_id = world.player_country();
  const auto* player = world.find_country(player_id);
  if (!player) {
    (void)hud.ui.set_label_text(hud.policy_title, "National policy");
    set_hud_line(hud.ui, hud.policy_treasury, "Treasury", k_unavailable);
    for (auto& row : hud.rows) {
      (void)hud.ui.set_label_text(row.value, k_unavailable);
      row.level = 0.0;
      row.pipeline = -1.0;
    }
    (void)hud.ui.set_label_text(hud.laws.summary, "Laws unavailable");
    for (const auto& law : hud.laws.rows) {
      (void)hud.ui.set_label_text(law.name, "");
      (void)hud.ui.set_label_text(law.status, "");
      gsg::ui::set_content_visible(hud, law.action, false);
    }
    return;
  }
  (void)hud.ui.set_label_text(hud.policy_title, "National policy");
  set_hud_line(hud.ui, hud.policy_treasury, "Treasury",
               format_fixed(player->treasury, 1));
  for (std::size_t i = 0; i < hud.rows.size(); ++i) {
    const double level = read_decision_value(*player, k_policy_fields[i]);
    (void)hud.ui.set_label_text(hud.rows[i].value,
                                format_decision_value(level));
    // Levels run from 0 to 1, so the bar is the level as a share of its track.
    hud.rows[i].level = std::clamp(level, 0.0, 1.0);
    hud.rows[i].pipeline = -1.0;
  }
  refresh_inertia_policy(hud, *player);
}

/// The law whose row on the Policy page is under the pointer, or -1.
[[nodiscard]] int hovered_law(const gsg::ui::PlayHud& hud, int x, int y) {
  if (hud.tab != gsg::ui::PlayTab::Policy) {
    return -1;
  }
  const auto catalogue = gsg::law_catalogue();
  for (std::size_t i = 0; i < hud.laws.rows.size() && i < catalogue.size(); ++i) {
    const auto* name = hud.ui.find(hud.laws.rows[i].name);
    const auto* action = hud.ui.find(hud.laws.rows[i].action);
    if (name && action && x >= name->bounds.x &&
        x < action->bounds.x + action->bounds.width && y >= action->bounds.y &&
        y < action->bounds.y + action->bounds.height) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

} // namespace gsg::game
