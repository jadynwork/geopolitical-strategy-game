#include "gsg/game/policy.hpp"

#include "gsg/game/play_pages.hpp"
#include "gsg/sim/assessment.hpp"
#include "gsg/sim/diplomacy.hpp"
#include "gsg/sim/explain.hpp"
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

namespace {

/// The two things moving a strength most, in points a year.
void show_why(gsg::ui::PlayHud& hud, const gsg::ui::PlayHud::WhyLine& why,
              const gsg::CountryState& c, gsg::Engine engine) {
  using gsg::ui::TextStyle;
  std::vector<gsg::ui::CauseLine> lines;
  for (auto& term : gsg::stock_causes(c, engine)) {
    lines.push_back({std::move(term.label), term.amount});
  }
  lines = gsg::ui::largest_causes(std::move(lines), why.causes.size(), 0.05);
  (void)hud.ui.set_label_text(why.lead, lines.empty() ? "Holding steady" : "A year:");
  for (std::size_t i = 0; i < why.causes.size(); ++i) {
    std::string text;
    if (i < lines.size()) {
      const double v = lines[i].amount;
      text = (v > 0.0 ? "+" : "") + format_fixed(v, 1) + " " + lines[i].label;
      (void)hud.ui.set_label_style(why.causes[i], v > 0.0 ? TextStyle::Good : TextStyle::Bad);
    }
    (void)hud.ui.set_label_text(why.causes[i], text);
  }
}

/// Where the laws in force stop a slider: the floor they set, or else the
/// ceiling. Below 0 when no law holds it.
[[nodiscard]] double law_stop(const gsg::GovernmentState& gov, DecisionField field) {
  const auto lever = [&] {
    switch (field) {
      case DecisionField::Tax: return gsg::PolicyLever::TaxRate;
      case DecisionField::Military: return gsg::PolicyLever::Military;
      case DecisionField::AntiCorruption: return gsg::PolicyLever::AntiCorruption;
      case DecisionField::Healthcare: return gsg::PolicyLever::Healthcare;
      case DecisionField::Energy: return gsg::PolicyLever::Energy;
      case DecisionField::Materials: return gsg::PolicyLever::Materials;
      case DecisionField::DebtRepayment: return gsg::PolicyLever::DebtRepayment;
      default: return gsg::PolicyLever::None;
    }
  }();
  if (lever == gsg::PolicyLever::None) {
    return -1.0;
  }
  double low = 0.0;
  double high = 1.0;
  for (const auto& law : gsg::law_catalogue()) {
    if (!gsg::is_adopted(gov, law.id)) {
      continue;
    }
    for (const auto& band : law.bands) {
      if (band.lever == lever) {
        low = std::max(low, band.min);
        high = std::min(high, band.max);
      }
    }
  }
  return low > 0.0 ? low : high < 1.0 ? high : -1.0;
}

/// What a program or tax rate comes to today: new spending takes months to
/// build, collectors catch up with a tax rise, and lenders can hold services
/// back (gsg/sim/fiscal.hpp).
[[nodiscard]] double running_level(const gsg::CountryState& c, DecisionField field) {
  using gsg::Service;
  switch (field) {
    case DecisionField::Agriculture: return gsg::service_running(c, Service::Agriculture);
    case DecisionField::Energy: return gsg::service_running(c, Service::Energy);
    case DecisionField::Materials: return gsg::service_running(c, Service::Materials);
    case DecisionField::Research: return gsg::service_running(c, Service::Research);
    case DecisionField::Infrastructure: return gsg::service_running(c, Service::Infrastructure);
    case DecisionField::PublicSpending: return gsg::service_running(c, Service::PublicSpending);
    case DecisionField::Policing: return gsg::service_running(c, Service::Policing);
    case DecisionField::Stability: return gsg::service_running(c, Service::Stability);
    case DecisionField::Education: return gsg::service_running(c, Service::Education);
    case DecisionField::Healthcare: return gsg::service_running(c, Service::Healthcare);
    case DecisionField::Welfare: return gsg::service_running(c, Service::Welfare);
    case DecisionField::AntiCorruption: return gsg::service_running(c, Service::AntiCorruption);
    case DecisionField::Tax:
      return c.fiscal.active ? std::min(c.tax_rate, c.fiscal.collected) : c.tax_rate;
    case DecisionField::Military:
    case DecisionField::DebtRepayment: break;
  }
  return read_decision_value(c, field);
}

} // namespace

// The three strengths the columns build, political capital and the laws (P3a).
void refresh_inertia_policy(gsg::ui::PlayHud& hud, const gsg::WorldState& world,
                            const gsg::CountryState& player) {
  using gsg::ui::TextStyle;
  // Columns are economy, revenue and security, society.
  static constexpr int k_section_engine[] = {0, 2, 1};
  for (std::size_t k = 0; k < hud.policy_sections.size() && k < std::size(k_section_engine); ++k) {
    gsg::ui::set_meter(hud, hud.policy_sections[k].meters.front(),
                       engine_meter(world, player, k_section_engine[k]));
    show_why(hud, hud.policy_why[k], player, static_cast<gsg::Engine>(k_section_engine[k]));
  }

  const auto& gov = player.government;
  const auto& e = player.inertia_explain;
  std::string summary = "Political capital " + format_fixed(gov.political_capital, 1) + " of " +
                        format_fixed(gsg::LawParams::k_capital_cap, 0) + ", +" +
                        format_fixed(gsg::political_capital_regen(player) * 30.0, 1) + " a month";
  if (gov.cooldown_days > 0) {
    summary += "     Next law in " + std::to_string(gov.cooldown_days) + " days";
  }
  const bool stretched = e.capacity > 0.0 && e.load > e.capacity;
  if (stretched) {
    summary += "     Too many programs at once: everything builds slower";
  }
  (void)hud.ui.set_label_text(hud.laws.summary, summary);
  (void)hud.ui.set_label_style(hud.laws.summary, stretched ? TextStyle::Warning : TextStyle::Muted);

  // Offered while it solves something: the army has begun to turn.
  gsg::ui::set_content_visible(hud, hud.laws.crackdown_btn,
                               player.politics.seeded && player.politics.coup_risk_days > 0 &&
                                   player.politics.regime != gsg::Regime::Democracy &&
                                   player.politics.crackdown_cooldown == 0);

  const auto catalogue = gsg::law_catalogue();
  for (std::size_t i = 0; i < hud.laws.rows.size(); ++i) {
    const auto& row = hud.laws.rows[i];
    if (i >= catalogue.size()) {
      (void)hud.ui.set_label_text(row.name, "");
      (void)hud.ui.set_label_text(row.status, "");
      (void)hud.ui.set_label_text(row.effect, "");
      gsg::ui::set_content_visible(hud, row.action, false);
      continue;
    }
    const auto& law = catalogue[i];
    const std::string cost = format_fixed(law.political_capital_cost, 0);
    const bool adopted = gsg::is_adopted(gov, law.id);
    const auto error = adopted ? gsg::can_repeal(gov, law) : gsg::can_enact(gov, law);
    (void)hud.ui.set_label_text(row.name, std::string(law.name));
    (void)hud.ui.set_label_style(row.name, adopted ? TextStyle::Heading : TextStyle::Body);
    static constexpr const char* k_speeds[] = {"Industry", "Trust", "Doctrine"};
    const auto faster = std::lround((law.gain_multiplier - 1.0) * 100.0);
    (void)hud.ui.set_label_text(
        row.effect, law.engine < std::size(k_speeds) && faster > 0
                        ? std::string(k_speeds[law.engine]) + " grows " + std::to_string(faster) + "% faster"
                        : std::string());
    std::string status;
    if (adopted) {
      status = "In force";
    } else if (error == gsg::LawError::NotEnoughCapital) {
      status = "Needs " + cost + " capital";
    } else if (error == gsg::LawError::Cooldown) {
      status = "Costs " + cost + " capital";
    }
    (void)hud.ui.set_label_text(row.status, status);
    (void)hud.ui.set_label_style(row.status, adopted ? TextStyle::Good : TextStyle::Muted);
    const std::string action = adopted ? "Repeal" : "Enact (" + cost + ")";
    set_button_text(hud.ui, row.action, action.c_str());
    gsg::ui::set_content_visible(hud, row.action, error == gsg::LawError::None);
  }
}

void refresh_policy_rows(gsg::ui::PlayHud& hud, const gsg::WorldState& world) {
  const auto* player = world.find_country(world.player_country());
  for (std::size_t i = 0; i < hud.rows.size(); ++i) {
    const auto& row = hud.rows[i];
    const double level = player ? read_decision_value(*player, k_policy_fields[i]) : 0.0;
    (void)hud.ui.set_label_text(row.value, player ? format_decision_value(level) : k_no_data);
    if (auto* bar = hud.ui.find(row.bar)) {
      // Filled up to what works today; the paler part is still being built.
      bar->level = player ? running_level(*player, k_policy_fields[i]) : level;
      bar->ghost = player ? level : -1.0;
      bar->mark = player ? law_stop(player->government, k_policy_fields[i]) : -1.0;
    }
  }
  if (player && player->inertia.seeded) {
    refresh_inertia_policy(hud, world, *player);
    return;
  }
  gsg::ui::MeterView empty;
  empty.value = k_no_data;
  for (const auto& card : hud.policy_sections) {
    gsg::ui::set_meter(hud, card.meters.front(), empty);
  }
  for (const auto& why : hud.policy_why) {
    (void)hud.ui.set_label_text(why.lead, "");
    for (const auto id : why.causes) {
      (void)hud.ui.set_label_text(id, "");
    }
  }
  (void)hud.ui.set_label_text(hud.laws.summary, "No laws can be passed");
  for (const auto& law : hud.laws.rows) {
    (void)hud.ui.set_label_text(law.name, "");
    (void)hud.ui.set_label_text(law.status, "");
    (void)hud.ui.set_label_text(law.effect, "");
    gsg::ui::set_content_visible(hud, law.action, false);
  }
}

/// The law whose row on the Policy page is under the pointer, or -1.
[[nodiscard]] int hovered_law(const gsg::ui::PlayHud& hud, int x, int y) {
  if (hud.tab != gsg::ui::PlayTab::Policy) {
    return -1;
  }
  x = hud.ui.to_layout(x);
  y = hud.ui.to_layout(y);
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

std::string change_law(gsg::WorldState& world, std::size_t index) {
  const auto catalogue = gsg::law_catalogue();
  const std::string me = world.player_country();
  const auto* player = world.find_country(me);
  if (!player || index >= catalogue.size()) {
    return {};
  }
  const auto& law = catalogue[index];
  const bool repeal = gsg::is_adopted(player->government, law.id);
  const auto error = repeal ? world.repeal_law(me, law.id) : world.enact_law(me, law.id);
  const std::string name(law.name);
  if (error != gsg::LawError::None) {
    return name + ": " + std::string(gsg::law_error_text(error));
  }
  return repeal ? name + " is repealed" : name + " is now law";
}

} // namespace gsg::game
