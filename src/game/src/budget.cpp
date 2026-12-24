#include "gsg/game/budget.hpp"

#include "gsg/game/hud.hpp"
#include "gsg/sim/explain.hpp"
#include "gsg/sim/fiscal.hpp"
#include "gsg/sim/forces.hpp"
#include "gsg/sim/macro.hpp"
#include "gsg/sim/politics.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace gsg::game {

namespace {

using gsg::ui::TextStyle;

constexpr std::uint64_t k_vote_notice_days = 60;
/// Services cut to less than this read as 99% or lower.
constexpr double k_cut_shown = 0.995;
/// Without cuts for this long, the next ones are news again.
constexpr std::uint64_t k_cut_news_days = 180;

/// Points of approval, "+3 pts".
[[nodiscard]] BudgetLine approval_line(const char* name, double share) {
  const double points = share * 100.0;
  return {name, (points > 0.0 ? "+" : "") + format_fixed(points, 0) + " pts",
          points > 0.0 ? TextStyle::Good : TextStyle::Bad};
}

[[nodiscard]] const gsg::PoliticsEvent* last_vote_lost(const gsg::WorldState& world) {
  const auto& events = world.politics_events();
  const auto it = std::find_if(events.rbegin(), events.rend(), [&](const auto& e) {
    return e.country == world.player_country() && e.kind == gsg::PoliticsEventKind::ElectionLost;
  });
  return it == events.rend() ? nullptr : &*it;
}

} // namespace

double debt_to_gdp(const gsg::WorldState& world, const gsg::CountryState& country) {
  double gdp = 0.0;
  for (const auto& region : world.regions()) {
    if (region.country == country.id && region.gdp > 0.0) {
      gdp += region.gdp;
    }
  }
  return gdp > 0.0 ? country.debt / gdp : 0.0;
}

TextStyle debt_tone(const gsg::CountryState& country, double ratio) {
  if (!country.fiscal.active || !country.macro.fiscal_calibrated()) {
    return TextStyle::Body;
  }
  const double limit = gsg::lender_limit(country);
  return tone_high_bad(ratio, 0.95 * limit, limit);
}

std::vector<BudgetLine> debt_outlook_lines(const gsg::WorldState& world,
                                           const gsg::CountryState& country) {
  std::vector<BudgetLine> lines;
  if (!country.fiscal.active || !country.macro.fiscal_calibrated()) {
    return lines;
  }
  const double share = gsg::lender_share(country);
  if (share < k_cut_shown) {
    lines.push_back({"Lenders cut services to", format_percent(share), TextStyle::Bad});
  } else {
    const TextStyle tone = debt_tone(country, debt_to_gdp(world, country));
    lines.push_back({"Lenders step in at", format_percent(gsg::lender_limit(country)), tone});
  }
  double change = 0.0;
  for (const auto& term : gsg::debt_causes(country.period)) {
    change += term.amount * gsg::MacroParams::k_days_per_year;
  }
  if (country.debt > 0.0 && change < 0.0) {
    const double years = country.debt / -change;
    lines.push_back({"Paid off in",
                     years > 99.0 ? "over 99 years"
                     : years < 1.5 ? "about a year"
                                   : format_fixed(years, 0) + " years",
                     TextStyle::Body});
  }
  return lines;
}

std::vector<BudgetLine> approval_budget_lines(const gsg::CountryState& country) {
  using P = gsg::FiscalParams;
  std::vector<BudgetLine> lines;
  if (!country.fiscal.active) {
    return lines;
  }
  constexpr double k_shown = 0.005;  // rounds to a point
  const double rise = P::k_approval_tax_rise * gsg::tax_shock(country);
  const double taxes = rise + P::k_approval_tax_burden * gsg::tax_burden(country);
  if (taxes >= k_shown) {
    lines.push_back(approval_line(rise >= k_shown ? "Higher taxes" : "High taxes", -taxes));
  }
  const double cuts = P::k_approval_service_cut * gsg::service_cut(country);
  const double better =
      P::k_approval_better *
      std::max(0.0, gsg::services_felt(country) - gsg::services_used_to(country));
  if (cuts >= k_shown) {
    lines.push_back(approval_line("Service cuts", -cuts));
  } else if (better >= k_shown) {
    lines.push_back(approval_line("Better services", better));
  }
  return lines;
}

bool refresh_budget_notice(gsg::ui::PlayHud& hud, const gsg::WorldState& world) {
  const auto* c = world.find_country(world.player_country());
  if (!c) {
    return false;
  }
  const auto day = world.forces().day();
  if (const auto* lost = last_vote_lost(world); lost && day <= lost->day + k_vote_notice_days) {
    gsg::ui::set_notice(hud,
                        lost->budget_undone ? "You were voted out: taxes and cuts are undone"
                                            : "You were voted out",
                        TextStyle::Bad);
    return true;
  }
  if (const double share = gsg::lender_share(*c); share < k_cut_shown) {
    const bool army = world.forces().summary_of(c->id).unpaid01 > 0.0;
    gsg::ui::set_notice(hud,
                        std::string("Debt is too high: lenders cut services ") +
                            (army ? "and army pay " : "") + "to " + format_percent(share),
                        TextStyle::Bad);
    return true;
  }
  if (const int strikes = budget_trouble(world).strikes; strikes > 0) {
    gsg::ui::set_notice(hud,
                        "Strikes over taxes and cuts in " + std::to_string(strikes) +
                            (strikes == 1 ? " region" : " regions"),
                        TextStyle::Bad);
    return true;
  }
  const auto left = gsg::days_to_election(world, *c);
  if (left >= 0 && left <= static_cast<long long>(k_vote_notice_days) &&
      gsg::election_vote_share(*c) < gsg::PoliticsParams::k_win_share) {
    gsg::ui::set_notice(hud,
                        "Election in " + std::to_string(left) + (left == 1 ? " day" : " days") +
                            ": you would lose",
                        TextStyle::Warning);
    return true;
  }
  return false;
}

BudgetTrouble budget_trouble(const gsg::WorldState& world) {
  BudgetTrouble t;
  const auto* c = world.find_country(world.player_country());
  if (!c || !c->fiscal.active) {
    return t;
  }
  t.forced_cuts = gsg::lender_share(*c) < k_cut_shown;
  // Strikes with other causes, such as an occupation, are not about the budget.
  if (gsg::tax_shock(*c) + gsg::service_cut(*c) > 0.02) {
    t.strikes = static_cast<int>(
        std::count_if(world.regions().begin(), world.regions().end(), [&](const auto& r) {
          return r.country == c->id && gsg::unrest_stage(r) >= gsg::UnrestStage::StrikesRiots;
        }));
  }
  return t;
}

bool budget_needs_player(const gsg::WorldState& world, std::uint64_t day,
                         const BudgetTrouble& before, LenderWatch& lenders) {
  const auto* c = world.find_country(world.player_country());
  if (!c) {
    return false;
  }
  const BudgetTrouble now = budget_trouble(world);
  const std::uint64_t today = world.forces().day();
  const bool cuts_begin = now.forced_cuts && !before.forced_cuts &&
                          (!lenders.cut_day || today < *lenders.cut_day ||
                           today > *lenders.cut_day + k_cut_news_days);
  if (now.forced_cuts) {
    lenders.cut_day = today;
  }
  if (cuts_begin || (now.strikes > 0 && before.strikes == 0)) {
    return true;
  }
  return std::any_of(
      world.politics_events().begin(), world.politics_events().end(), [&](const auto& e) {
        if (e.country != c->id || e.day < day) {
          return false;
        }
        switch (e.kind) {
          case gsg::PoliticsEventKind::ElectionLost: return true;
          case gsg::PoliticsEventKind::ElectionAhead:
          case gsg::PoliticsEventKind::SnapElection:
            return gsg::election_vote_share(*c) < gsg::PoliticsParams::k_win_share;
          default: return false;
        }
      });
}

} // namespace gsg::game
