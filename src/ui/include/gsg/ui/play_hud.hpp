#pragma once

#include "gsg/text/icons.hpp"
#include "gsg/ui/ui.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gsg::ui {

/// In-game panels: top bar with the player badge, a tab bar, and one page of
/// cards at a time. Built from the retained UI (no third-party widgets).
/// Policy row order matches the player's policy levers, five per column:
/// economy (agriculture, energy, materials, research, infrastructure),
/// revenue and security (tax, public spending, debt repayment, military,
/// policing), society (stability, education, healthcare, welfare,
/// anti-corruption).
struct PlayPolicyRow {
  WidgetId name = k_invalid_id;
  WidgetId value = k_invalid_id;
  WidgetId minus = k_invalid_id;
  WidgetId plus = k_invalid_id;
  WidgetId track = k_invalid_id;  ///< bar behind the level
  WidgetId fill = k_invalid_id;   ///< filled part of the bar
  /// Level from 0 to 1, set by the caller. The bar width follows it.
  double level = 0.0;
  /// Thin bar under the level bar: how far the row's build pipeline has
  /// caught up with its slider, 0 to 1. Below 0 hides it (rows that feed no
  /// engine).
  WidgetId pipe = k_invalid_id;
  double pipeline = -1.0;
};

/// One law on the Policy page's Laws card: its name, a short status
/// ("In force 120 d", "Costs 3", "Cooldown 42 d") and an Enact or Repeal
/// button, which the caller hides when the law can't change.
struct PlayLawRow {
  WidgetId name = k_invalid_id;
  WidgetId status = k_invalid_id;
  WidgetId action = k_invalid_id;
};

inline constexpr std::size_t k_play_law_rows = 9;

/// The Laws card under the three policy columns: political capital and the
/// legislative cooldown in the heading band, then three columns of laws.
struct PlayLawsCard {
  WidgetId panel = k_invalid_id;
  WidgetId title = k_invalid_id;
  WidgetId icon = k_invalid_id;
  gsg::text::Icon glyph = gsg::text::Icon::Scale;
  WidgetId summary = k_invalid_id;  ///< capital, cooldown, bandwidth
  std::array<PlayLawRow, k_play_law_rows> rows{};
};

/// Pages under the top bar. The globe stays visible behind every page.
enum class PlayTab : std::uint8_t {
  Globe,
  Policy,
  Military,
  Diplomacy,
  Trade,
};

inline constexpr std::size_t k_play_tab_count = 5;

/// One section card on a page: its own panel and heading, showing a run of
/// the page's rows.
struct PlayCardSection {
  WidgetId panel = k_invalid_id;
  WidgetId title = k_invalid_id;
  WidgetId icon = k_invalid_id;  ///< shown before the title when icons load
  gsg::text::Icon glyph = gsg::text::Icon::Target;
  std::size_t first = 0;  ///< index of the first row it shows
  std::size_t count = 0;  ///< number of rows it shows
};

/// Label / value rows (military and trade pages), grouped into sections.
struct PlayInfoCard {
  std::vector<PlayCardSection> sections;            ///< one column each
  std::vector<std::pair<WidgetId, WidgetId>> rows;  ///< label, value
};

/// One row of the right-click country menu. A header is a group title; an
/// item is an action button when `enabled`, otherwise a greyed line. `detail`
/// sits beside it (what it does, or why it is closed).
struct CountryMenuEntry {
  std::string label;
  std::string detail;
  bool header = false;
  bool enabled = false;
  int action = -1;  ///< caller's action code, returned on click
};

inline constexpr std::size_t k_country_menu_rows = 24;

/// Pop-up menu over the globe for a country the player does not control.
/// Widgets are made once and hidden; `open_country_menu` fills them.
struct CountryMenu {
  WidgetId panel = k_invalid_id;
  WidgetId title = k_invalid_id;
  WidgetId summary = k_invalid_id;
  WidgetId result = k_invalid_id;
  WidgetId close_btn = k_invalid_id;
  struct Row {
    WidgetId button = k_invalid_id;  ///< enabled item
    WidgetId label = k_invalid_id;   ///< header or disabled item
    WidgetId detail = k_invalid_id;
    int action = -1;
  };
  std::array<Row, k_country_menu_rows> rows{};
  bool open = false;
  int anchor_x = 0;
  int anchor_y = 0;
  /// Target the menu is about (caller's id, e.g. a country id).
  std::string target;
};

struct PlayHud {
  Ui ui;
  PlayTab tab = PlayTab::Globe;
  /// Y of the first free row under the current page's cards. Set by
  /// `layout_play_hud`; the page's charts start here.
  int page_bottom = 0;

  WidgetId top_panel = k_invalid_id;
  WidgetId date_label = k_invalid_id;
  /// Pause state, separate from the date so the two never share a string.
  WidgetId state_label = k_invalid_id;
  WidgetId pause_btn = k_invalid_id;
  WidgetId speed_day_btn = k_invalid_id;
  WidgetId speed_week_btn = k_invalid_id;
  WidgetId speed_month_btn = k_invalid_id;
  WidgetId save_btn = k_invalid_id;
  WidgetId menu_btn = k_invalid_id;
  WidgetId frame_label = k_invalid_id;
  WidgetId adm1_label = k_invalid_id;

  /// Player country badge at the right of the top bar: colour swatch and name.
  WidgetId player_swatch = k_invalid_id;
  WidgetId player_label = k_invalid_id;

  /// One button per page, in `PlayTab` order.
  std::array<WidgetId, k_play_tab_count> tab_buttons{};

  WidgetId inspector_panel = k_invalid_id;
  WidgetId insp_title = k_invalid_id;
  WidgetId insp_name = k_invalid_id;
  WidgetId insp_iso = k_invalid_id;
  WidgetId insp_region = k_invalid_id;
  WidgetId insp_coords = k_invalid_id;
  // Values sit in a column to the right of their keys (insp_name etc.).
  WidgetId insp_name_val = k_invalid_id;
  WidgetId insp_iso_val = k_invalid_id;
  WidgetId insp_region_val = k_invalid_id;
  WidgetId insp_coords_val = k_invalid_id;

  /// Selected-country block. Government and leader stay hidden unless the
  /// caller shows them: world state has no government or leader fields.
  WidgetId overview_panel = k_invalid_id;
  WidgetId overview_swatch = k_invalid_id;
  WidgetId overview_name = k_invalid_id;
  WidgetId overview_gov_label = k_invalid_id;
  WidgetId overview_gov_value = k_invalid_id;
  WidgetId overview_leader_label = k_invalid_id;
  WidgetId overview_leader_value = k_invalid_id;
  WidgetId overview_pop_label = k_invalid_id;
  WidgetId overview_pop_value = k_invalid_id;
  WidgetId overview_gdp_label = k_invalid_id;
  WidgetId overview_gdp_value = k_invalid_id;
  WidgetId overview_per_label = k_invalid_id;
  WidgetId overview_per_value = k_invalid_id;
  WidgetId overview_treasury_label = k_invalid_id;
  WidgetId overview_treasury_value = k_invalid_id;
  WidgetId overview_approval_label = k_invalid_id;
  WidgetId overview_approval_value = k_invalid_id;
  WidgetId overview_stability_label = k_invalid_id;
  WidgetId overview_stability_value = k_invalid_id;
  WidgetId overview_debt_label = k_invalid_id;
  WidgetId overview_debt_value = k_invalid_id;
  WidgetId overview_army_label = k_invalid_id;
  WidgetId overview_army_value = k_invalid_id;
  WidgetId overview_upkeep_label = k_invalid_id;
  WidgetId overview_upkeep_value = k_invalid_id;
  WidgetId overview_unrest_label = k_invalid_id;
  WidgetId overview_unrest_value = k_invalid_id;
  WidgetId overview_resources_label = k_invalid_id;
  WidgetId overview_resources_value = k_invalid_id;
  /// Engine lines under the stats (P3b): economy, legitimacy, military, each
  /// "level  velocity  milestone".
  std::array<WidgetId, 3> overview_engine_labels{};
  std::array<WidgetId, 3> overview_engine_values{};
  /// The newest milestone ("United Kingdom became a trusted borrower"), at the
  /// right of the tab bar on every page (P3b). Hidden while there is none.
  WidgetId notice_label = k_invalid_id;
  /// Banner over the country card when it shows a country that is not the
  /// player's, with a button back to the player's country.
  WidgetId overview_banner = k_invalid_id;
  WidgetId overview_banner_label = k_invalid_id;
  WidgetId back_to_player_btn = k_invalid_id;
  bool overview_banner_on = false;

  WidgetId policy_title = k_invalid_id;
  WidgetId policy_treasury = k_invalid_id;
  /// Sectors, revenue and security, and society: one column each.
  std::vector<PlayCardSection> policy_sections;
  std::array<PlayPolicyRow, 15> rows{};
  PlayLawsCard laws;

  WidgetId diplo_panel = k_invalid_id;
  WidgetId diplo_title = k_invalid_id;
  WidgetId diplo_target = k_invalid_id;
  WidgetId diplo_status = k_invalid_id;
  /// P3d: the target's stance toward the player and why, any crisis it is in,
  /// and the war goal and exhaustion while at war.
  WidgetId diplo_stance = k_invalid_id;
  WidgetId diplo_crisis = k_invalid_id;
  WidgetId diplo_war = k_invalid_id;
  WidgetId sanction_btn = k_invalid_id;
  WidgetId lift_btn = k_invalid_id;
  WidgetId aid_btn = k_invalid_id;
  WidgetId war_btn = k_invalid_id;
  WidgetId peace_btn = k_invalid_id;
  WidgetId alliance_btn = k_invalid_id;

  CountryMenu country_menu;

  PlayInfoCard military;
  PlayInfoCard trade;

  /// Widgets that belong to one page: visible only while `tab` is that page
  /// and they are not in `content_hidden`.
  std::vector<std::pair<WidgetId, PlayTab>> page_members;
  /// Hidden by the data behind them (no government, action not allowed),
  /// whatever the page.
  std::vector<WidgetId> content_hidden;
};

[[nodiscard]] PlayHud build_play_hud(int width, int height);

/// Reposition the top bar, tab bar and the cards of the current page for a
/// new window size. Does not reset label text.
void layout_play_hud(PlayHud& hud, int width, int height);

/// Switch page: updates the tab buttons, page visibility and layout inputs.
/// Call `layout_play_hud` afterwards.
void set_play_tab(PlayHud& hud, PlayTab tab);

/// The page a tab button opens, or nullopt for any other widget.
[[nodiscard]] std::optional<PlayTab> tab_for_button(const PlayHud& hud,
                                                    WidgetId id);

/// Show or hide a widget because of its data. Pages still decide whether it
/// can show at all.
void set_content_visible(PlayHud& hud, WidgetId id, bool visible);

/// Text and colour for the player badge in the top bar.
void set_player_badge(PlayHud& hud, std::string_view text, std::uint8_t r,
                      std::uint8_t g, std::uint8_t b);

/// Show or hide the banner over the country card. `banner_text` names the
/// country on view, `button_text` is the label of the way back to the player.
void set_overview_banner(PlayHud& hud, bool on, std::string_view banner_text,
                         std::string_view button_text);

/// Show the country menu with its top-left corner near (x, y), kept inside a
/// `screen_w` x `screen_h` window. Rows past k_country_menu_rows are dropped.
/// The result line keeps its text when the same target is reopened.
void open_country_menu(PlayHud& hud, int x, int y, int screen_w, int screen_h,
                       std::string_view target, std::string_view title,
                       std::string_view summary,
                       const std::vector<CountryMenuEntry>& entries);

void close_country_menu(PlayHud& hud);

/// Action code of a menu button, or nullopt for any other widget.
[[nodiscard]] std::optional<int> country_menu_action(const PlayHud& hud, WidgetId id);

/// True when (x, y) is over the open menu.
[[nodiscard]] bool country_menu_contains(const PlayHud& hud, int x, int y);

/// Outcome line at the bottom of the menu (good = green, else red).
void set_country_menu_result(PlayHud& hud, std::string_view text, bool good);

}  // namespace gsg::ui
