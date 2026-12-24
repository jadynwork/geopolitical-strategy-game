// The player's debt, and what the budget is doing to them: the lines on the
// Policy page's Debt and Approval cards, the tag by the tabs, and when time
// should stop (gsg/sim/fiscal.hpp, D-073). Portable: no Win32 or DirectX.
#pragma once

#include "gsg/sim/world_state.hpp"
#include "gsg/ui/play_hud.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace gsg::game {

/// Government debt as a share of the country's GDP, 0 without a GDP.
[[nodiscard]] double debt_to_gdp(const gsg::WorldState& world, const gsg::CountryState& country);

/// Warning when lenders are close to forcing cuts, bad once they may.
[[nodiscard]] gsg::ui::TextStyle debt_tone(const gsg::CountryState& country, double ratio);

struct BudgetLine {
  std::string name;
  std::string value;
  gsg::ui::TextStyle tone = gsg::ui::TextStyle::Body;
};

/// The debt at which lenders step in, and when it is paid off at today's pace.
[[nodiscard]] std::vector<BudgetLine> debt_outlook_lines(const gsg::WorldState& world,
                                                         const gsg::CountryState& country);

/// Points of approval that taxes and services cost or earn.
[[nodiscard]] std::vector<BudgetLine> approval_budget_lines(const gsg::CountryState& country);

/// Puts a lost vote, forced cuts, strikes or a vote about to be lost on the tag.
/// Returns whether there was anything to say.
bool refresh_budget_notice(gsg::ui::PlayHud& hud, const gsg::WorldState& world);

/// What the budget has brought on the player's country today.
struct BudgetTrouble {
  bool forced_cuts = false;  ///< lenders hold back part of the services
  int strikes = 0;           ///< regions on strike or worse over taxes or cuts
};
[[nodiscard]] BudgetTrouble budget_trouble(const gsg::WorldState& world);

/// Remembers between days when lenders last held services back. Debt that
/// hovers at the limit brings small cuts and lifts them again, and time should
/// stop for the first of them only.
struct LenderWatch {
  std::optional<std::uint64_t> cut_day;
};

/// Time should stop for the budget: since `day`, when the trouble was
/// `before`, lenders began to cut services, the first strikes broke out, a
/// vote the player would lose was called, or the player was voted out. Ask
/// once after every day.
[[nodiscard]] bool budget_needs_player(const gsg::WorldState& world, std::uint64_t day,
                                       const BudgetTrouble& before, LenderWatch& lenders);

} // namespace gsg::game
