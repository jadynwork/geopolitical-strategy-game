// Policy page: sliders the player sets (decision fields) and the inertia rows.
// Split out of src/platform/src/blank_main.cpp (fix log item 27). Portable:
// no Win32 or DirectX, so the pages can be built and drawn on Linux.
#pragma once

#include "gsg/sim/world_state.hpp"
#include "gsg/ui/play_hud.hpp"
#include "gsg/ui/ui.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace gsg::game {

/// Domestic policy knobs the decisions panel edits (player country only).
enum class DecisionField : std::uint8_t {
  Agriculture,
  Energy,
  Materials,
  Research,
  Military,
  Tax,
  Stability,
  Education,
  Healthcare,
  Infrastructure,
  PublicSpending,
  DebtRepayment,
  Policing,
  Welfare,
  AntiCorruption,
};

constexpr double k_decision_step = 0.05;

[[nodiscard]] const gsg::CountryState* find_sim_country(
    const gsg::WorldState& world, std::string_view iso_or_id) noexcept;

[[nodiscard]] double read_decision_value(const gsg::CountryState& c,
                                         DecisionField field) noexcept;

bool apply_decision_value(gsg::WorldState& world, std::string_view country_id,
                          DecisionField field, double value) noexcept;

// Slider levels run from 0 to 1 and show as a whole percentage.
[[nodiscard]] std::string format_decision_value(double v);

// Same order as the policy page rows (play_hud.hpp): five per column.
constexpr DecisionField k_policy_fields[] = {
    DecisionField::Agriculture, DecisionField::Energy,
    DecisionField::Materials,   DecisionField::Research,
    DecisionField::Infrastructure,
    DecisionField::Tax,         DecisionField::PublicSpending,
    DecisionField::DebtRepayment, DecisionField::Military,
    DecisionField::Policing,
    DecisionField::Stability,   DecisionField::Education,
    DecisionField::Healthcare,  DecisionField::Welfare,
    DecisionField::AntiCorruption,
};

static_assert(std::size(k_policy_fields) ==
                  std::tuple_size_v<decltype(gsg::ui::PlayHud::rows)>,
              "one policy field per policy page row");

/// The three strengths the columns build, political capital and the Laws card
/// (P3a), from the player's inertia state.
void refresh_inertia_policy(gsg::ui::PlayHud& hud, const gsg::WorldState& world,
                            const gsg::CountryState& player);

/// The whole Policy page.
void refresh_policy_rows(gsg::ui::PlayHud& hud, const gsg::WorldState& world);

/// The law whose row on the Policy page is under the pointer, or -1.
[[nodiscard]] int hovered_law(const gsg::ui::PlayHud& hud, int x, int y);

/// Enacts the law in this row of the Laws card, or repeals it when it is in
/// force. Returns what happened, to show the player.
std::string change_law(gsg::WorldState& world, std::size_t index);

} // namespace gsg::game
