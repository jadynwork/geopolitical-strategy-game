#pragma once

#include "gsg/text/icons.hpp"
#include "gsg/ui/market_page.hpp"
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

/// In-game panels: a top bar with the player's key figures, a tab bar, and one
/// page of cards at a time. Built from the retained UI (no third-party widgets).
///
/// Every page speaks the same visual language, so a player learns it once:
///   - a tile is one big number with an icon and a two-word caption;
///   - a meter is a bar for anything that runs from 0 to 100%, with an arrow
///     for where it is going;
///   - amber and red mean a problem, green means good, everything else is plain.

/// One big number with its icon and caption.
struct Tile {
  WidgetId icon = k_invalid_id;
  WidgetId value = k_invalid_id;
  WidgetId label = k_invalid_id;
};

/// One 0 to 100% level: name, an optional note, arrow, value, and a bar under
/// them.
struct Meter {
  WidgetId label = k_invalid_id;
  WidgetId note = k_invalid_id;
  WidgetId trend = k_invalid_id;
  WidgetId value = k_invalid_id;
  WidgetId bar = k_invalid_id;
};

/// Direction arrow beside a figure. `None` draws nothing.
enum class Trend : std::uint8_t { None, UpGood, UpBad, DownGood, DownBad };

/// What a meter shows. See Widget for `ghost` and `mark`.
struct MeterView {
  std::string value;
  double level = 0.0;
  double ghost = -1.0;
  double mark = -1.0;
  TextStyle tone = TextStyle::Body;
  Trend trend = Trend::None;
  std::string note;
  TextStyle note_tone = TextStyle::Muted;
};

/// A titled card: a row of tiles, then meters.
struct PlayCard {
  WidgetId panel = k_invalid_id;
  WidgetId title = k_invalid_id;
  WidgetId icon = k_invalid_id;  ///< shown before the title when icons load
  gsg::text::Icon glyph = gsg::text::Icon::Target;
  std::vector<Tile> tiles;
  int tile_cols = 2;
  std::vector<Meter> meters;
};

/// One figure in the top bar: icon, value, arrow, and its name underneath.
struct TopStat {
  WidgetId icon = k_invalid_id;
  WidgetId name = k_invalid_id;
  WidgetId value = k_invalid_id;
  WidgetId trend = k_invalid_id;
};

/// Policy row order matches the player's policy levers, five per column:
/// economy (agriculture, energy, materials, research, infrastructure),
/// revenue and security (tax, public spending, debt repayment, military,
/// policing), society (stability, education, healthcare, welfare,
/// anti-corruption).
struct PlayPolicyRow {
  WidgetId name = k_invalid_id;
  WidgetId bar = k_invalid_id;
  WidgetId value = k_invalid_id;
  WidgetId minus = k_invalid_id;
  WidgetId plus = k_invalid_id;
};

/// One law on the Policy page's Laws card: its name, a short status only when
/// there is something to say ("In force", "Needs 4") and an Enact or Repeal
/// button, which the caller hides when the law can't change.
struct PlayLawRow {
  WidgetId name = k_invalid_id;
  WidgetId effect = k_invalid_id;  ///< what it is for, dropped when short of room
  WidgetId status = k_invalid_id;
  WidgetId action = k_invalid_id;
};

inline constexpr std::size_t k_play_law_rows = 9;

/// The Laws card under the three policy columns: political capital in the
/// heading band, then three columns of laws.
struct PlayLawsCard {
  WidgetId panel = k_invalid_id;
  WidgetId title = k_invalid_id;
  WidgetId icon = k_invalid_id;
  gsg::text::Icon glyph = gsg::text::Icon::Scale;
  WidgetId summary = k_invalid_id;  ///< capital, and what blocks a new law
  std::array<PlayLawRow, k_play_law_rows> rows{};
  /// Ends the risk of a coup, at a price. Hidden unless the player's
  /// government may use it.
  WidgetId crackdown_btn = k_invalid_id;
};

/// Pages under the top bar. The globe stays visible behind every page.
enum class PlayTab : std::uint8_t {
  Globe,
  Policy,
  Military,
  Diplomacy,
  Trade,  ///< the Market page
};

inline constexpr std::size_t k_play_tab_count = 5;

/// One row of the right-click country menu. A header is a group title; an
/// item is an action button when `enabled`, otherwise a greyed line. `detail`
/// sits beside it (what it does, or why it is closed).
struct CountryMenuEntry {
  std::string label;
  std::string detail;
  bool header = false;
  bool enabled = false;
  int action = -1;  ///< caller's action code, returned on click
  bool danger = false;  ///< drawn red: hard to take back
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

/// One thing a decision would bring: an icon and a few words.
struct DecisionLine {
  gsg::text::Icon icon = gsg::text::Icon::Target;
  std::string text;
  TextStyle tone = TextStyle::Body;
};

/// What the decision card says. `who` sits in the heading band beside the
/// country's swatch, with `when` at its right.
struct DecisionView {
  std::string who;
  std::string when;
  gsg::text::Icon icon = gsg::text::Icon::Flag;
  std::string title;   ///< what is on the table, in large type
  std::string reason;  ///< why
  std::vector<DecisionLine> lines;
  std::string note;    ///< small print, what refusing costs
  std::string accept = "Accept";
  std::string decline = "Decline";
  std::string later = "Decide later";
};

inline constexpr std::size_t k_decision_lines = 5;

/// A card in the middle of the screen, over every page, for a choice someone
/// else put to the player. Made once and hidden; `open_decision` fills it.
struct DecisionCard {
  WidgetId panel = k_invalid_id;
  WidgetId swatch = k_invalid_id;
  WidgetId who = k_invalid_id;
  WidgetId when = k_invalid_id;
  WidgetId icon = k_invalid_id;
  WidgetId title = k_invalid_id;
  WidgetId reason = k_invalid_id;
  struct Line {
    WidgetId icon = k_invalid_id;
    WidgetId text = k_invalid_id;
  };
  std::array<Line, k_decision_lines> lines{};
  WidgetId note = k_invalid_id;
  WidgetId accept_btn = k_invalid_id;
  WidgetId decline_btn = k_invalid_id;
  WidgetId later_btn = k_invalid_id;
  bool open = false;
  /// The caller's id for what is being decided.
  std::uint32_t subject = 0;
};

inline constexpr std::size_t k_offer_rows = 3;

/// Open offers from other countries, under the Diplomacy card.
struct OffersCard {
  WidgetId panel = k_invalid_id;
  WidgetId title = k_invalid_id;
  WidgetId icon = k_invalid_id;
  gsg::text::Icon glyph = gsg::text::Icon::Flag;
  struct Row {
    WidgetId swatch = k_invalid_id;
    WidgetId text = k_invalid_id;
    WidgetId when = k_invalid_id;
    WidgetId button = k_invalid_id;
  };
  std::array<Row, k_offer_rows> rows{};
};

struct OfferRowView {
  std::string text;
  std::string when;
  TextStyle when_tone = TextStyle::Muted;
};

inline constexpr std::size_t k_peace_rows = 5;

/// Peace terms with the country on the Diplomacy page, shown only while the
/// player is at war with it: one row per region the two took from each other,
/// with who gets it. The player's choices live here until the war ends.
struct PeaceCard {
  WidgetId panel = k_invalid_id;
  WidgetId title = k_invalid_id;
  WidgetId icon = k_invalid_id;
  WidgetId answer = k_invalid_id;  ///< "They accept: it is exhausted"
  struct Row {
    WidgetId swatch = k_invalid_id;  ///< colour of who gets the region
    WidgetId name = k_invalid_id;
    WidgetId keep_btn = k_invalid_id;  ///< stays with who holds it now
    WidgetId back_btn = k_invalid_id;  ///< goes back to its owner
    std::string region;                ///< caller's region id, empty when unused
  };
  std::array<Row, k_peace_rows> rows{};
  WidgetId more_label = k_invalid_id;  ///< "1 to 5 of 12"
  WidgetId more_btn = k_invalid_id;
  Meter ask;  ///< what the terms cost them, with a tick at their limit
  WidgetId best_btn = k_invalid_id;
  bool on = false;
  std::string target;
  /// The player asked for the best deal, even if it costs them land.
  bool best = false;
  /// Region id and whether it stays with its holder, once the player has
  /// chosen for themselves.
  std::vector<std::pair<std::string, bool>> choices;
  std::size_t first = 0;  ///< first region on view
};

/// One answer to a crisis: a button, what it does to the risk of war, and what
/// it costs (or why it is closed).
struct CrisisAction {
  WidgetId button = k_invalid_id;
  WidgetId effect = k_invalid_id;
  WidgetId cost = k_invalid_id;
};

inline constexpr std::size_t k_crisis_rows = 2;
inline constexpr std::size_t k_crisis_others = 3;

/// The crisis on the Diplomacy page, at the right edge so the globe stays in
/// view: who threatens whom and why, the risk of war, how the defence stands,
/// and the answers in two columns, talking it down and facing it down. Filled
/// by `set_crisis_card`, hidden while there is no crisis.
struct CrisisCard {
  WidgetId panel = k_invalid_id;
  WidgetId icon = k_invalid_id;
  WidgetId title = k_invalid_id;
  WidgetId cause = k_invalid_id;
  Meter risk;
  Meter defence;
  std::array<WidgetId, 2> heads{};  ///< talk it down, face it down
  std::array<std::array<CrisisAction, k_crisis_rows>, 2> actions{};
  WidgetId reply = k_invalid_id;
  WidgetId others_head = k_invalid_id;
  std::array<WidgetId, k_crisis_others> others{};
  bool on = false;
};

/// What the crisis card shows.
struct CrisisCardView {
  struct Action {
    std::string label;
    std::string effect;
    TextStyle effect_tone = TextStyle::Body;
    std::string cost;
    bool enabled = false;
    bool danger = false;  ///< drawn red: can start a war today
  };
  std::string title;
  std::string cause;
  std::string defence_label;
  MeterView risk;
  MeterView defence;
  std::array<std::vector<Action>, 2> actions;
  std::string reply;
  TextStyle reply_tone = TextStyle::Body;
  /// Other open crises, one button each.
  std::vector<std::string> others;
};

inline constexpr std::size_t k_roster_rows = 8;

/// The player's companies on the Military page, best first (D-055): name, how
/// good it is, the way to the next tier as a bar, and where it stands. Two
/// columns under the cards; hidden without companies.
struct RosterCard {
  struct Row {
    WidgetId name = k_invalid_id;
    WidgetId tier = k_invalid_id;
    WidgetId bar = k_invalid_id;
    WidgetId place = k_invalid_id;
  };
  WidgetId panel = k_invalid_id;
  WidgetId title = k_invalid_id;
  WidgetId icon = k_invalid_id;
  WidgetId summary = k_invalid_id;  ///< at the heading's right
  std::array<Row, k_roster_rows> rows{};
  std::size_t shown = 0;
};

struct RosterEntry {
  std::string name;
  std::string tier;
  TextStyle tier_tone = TextStyle::Body;
  double progress = 0.0;
  bool favored = false;  ///< bold name
  std::string place;
  TextStyle place_tone = TextStyle::Muted;
};

/// What the left column of the Diplomacy page is about, picked on the strip of
/// buttons above it. Relations is the country card and its peace terms; every
/// other topic fills the topic card.
enum class DiploTopic : std::uint8_t {
  Relations,
  Intelligence,
  Nuclear,
  Bodies,
};

inline constexpr std::size_t k_diplo_topic_count = 4;
/// The Security Council: the five permanent seats, then the ten elected ones.
inline constexpr std::size_t k_council_seats = 15;
inline constexpr std::size_t k_council_permanent = 5;
inline constexpr std::size_t k_topic_meters = 7;
inline constexpr std::size_t k_topic_lines = 6;
inline constexpr std::size_t k_topic_actions = 6;

/// One card for every topic but Relations: the council's seats when the topic
/// is about them, meters, then lines with an icon,
/// then actions two to a row, each with what it does and what it costs. Filled
/// by `set_topic_card`; anything unused takes no room.
struct TopicCard {
  WidgetId panel = k_invalid_id;
  WidgetId swatch = k_invalid_id;
  WidgetId icon = k_invalid_id;
  WidgetId title = k_invalid_id;
  WidgetId seats_head = k_invalid_id;
  struct Seat {
    WidgetId tile = k_invalid_id;
    WidgetId text = k_invalid_id;
  };
  std::array<Seat, k_council_seats> seats{};
  std::array<Meter, k_topic_meters> meters{};
  struct Line {
    WidgetId icon = k_invalid_id;
    WidgetId text = k_invalid_id;
  };
  std::array<Line, k_topic_lines> lines{};
  std::array<CrisisAction, k_topic_actions> actions{};
  WidgetId reply = k_invalid_id;
};

struct TopicCardView {
  struct Gauge {
    std::string name;
    MeterView view;
    bool centered = false;  ///< runs from -1 to 1
  };
  /// About one country, whose swatch the caller colours, or about the topic.
  bool country = false;
  gsg::text::Icon icon = gsg::text::Icon::Target;
  std::string title;
  /// Two rows of tiles, the permanent seats first. Good is green, Bad is red,
  /// anything else is plain.
  struct Seat {
    std::string text;
    TextStyle tone = TextStyle::Body;
  };
  std::string seats_head;
  std::vector<Seat> seats;
  std::vector<Gauge> meters;
  std::vector<DecisionLine> lines;
  /// The same as the crisis card's: a closed action is greyed, with the reason
  /// in `cost`.
  std::vector<CrisisCardView::Action> actions;
  std::string reply;
  TextStyle reply_tone = TextStyle::Body;
};

struct PlayHud {
  Ui ui;
  PlayTab tab = PlayTab::Globe;
  /// Y of the first free row under the current page's cards. Set by
  /// `layout_play_hud`; the page's charts start here and may run down to
  /// `page_end`.
  int page_bottom = 0;
  int page_end = 0;

  WidgetId top_panel = k_invalid_id;
  /// The player's country at the left of the top bar.
  WidgetId player_swatch = k_invalid_id;
  WidgetId player_label = k_invalid_id;
  /// Treasury, debt, approval, unrest and army, always on screen.
  std::array<TopStat, 5> top_stats{};
  WidgetId date_label = k_invalid_id;
  /// "Paused", empty while time runs.
  WidgetId state_label = k_invalid_id;
  WidgetId pause_btn = k_invalid_id;
  WidgetId speed_day_btn = k_invalid_id;
  WidgetId speed_week_btn = k_invalid_id;
  WidgetId speed_month_btn = k_invalid_id;
  WidgetId save_btn = k_invalid_id;
  /// Shows the controls list, the same as the H key.
  WidgetId help_btn = k_invalid_id;
  WidgetId menu_btn = k_invalid_id;

  /// One button per page, in `PlayTab` order.
  std::array<WidgetId, k_play_tab_count> tab_buttons{};
  /// Short result of the last command ("Saved"), right of the tabs, on a plate
  /// so that it reads over the map too.
  WidgetId message_panel = k_invalid_id;
  WidgetId message_label = k_invalid_id;
  /// The message on screen and the day it came, so it stays long enough to
  /// read however fast the days go by (refresh_top_bar).
  std::string message_seen;
  std::uint64_t message_day = 0;
  /// The newest milestone ("United Kingdom became a trusted borrower"), a
  /// bright tag at the right of the tab bar on every page (P3b). Hidden while
  /// there is none.
  WidgetId notice_panel = k_invalid_id;
  WidgetId notice_icon = k_invalid_id;
  WidgetId notice_label = k_invalid_id;
  /// The tag is about a crisis: a click on it opens the Diplomacy page.
  bool notice_is_crisis = false;
  /// Where a click on the tag leads when it is not a crisis. Cleared by
  /// `set_notice`, so whoever writes the tag sets it afterwards.
  struct NoticeLink {
    PlayTab tab = PlayTab::Globe;
    DiploTopic topic = DiploTopic::Relations;
  };
  std::optional<NoticeLink> notice_opens;

  /// A question in the middle of the screen that a key answers ("Press X again
  /// to quit"), over everything else (`set_prompt`).
  bool prompt_open = false;
  WidgetId prompt_panel = k_invalid_id;
  WidgetId prompt_title = k_invalid_id;
  WidgetId prompt_note = k_invalid_id;

  /// The country on view: the selected one, or the player's own.
  PlayCard country;
  WidgetId country_swatch = k_invalid_id;
  /// Government, then who leads it. Empty without that data.
  WidgetId country_note = k_invalid_id;
  WidgetId country_leader = k_invalid_id;
  /// Next election, or the risk of a coup. Empty when neither applies.
  WidgetId country_politics = k_invalid_id;
  /// The selected state or province, under the country card. Hidden without
  /// one.
  PlayCard region;
  bool region_on = false;
  /// Way back to the player's country while another one is on view.
  WidgetId back_to_player_btn = k_invalid_id;

  /// Economy, revenue and security, and society: one column each. Each card
  /// has one meter, the national strength its sliders build.
  std::vector<PlayCard> policy_sections;
  /// Under each strength: "A year:" and the two things moving it most (D-048).
  struct WhyLine {
    WidgetId lead = k_invalid_id;
    std::array<WidgetId, 2> causes{};
  };
  std::array<WhyLine, 3> policy_why{};
  std::array<PlayPolicyRow, 15> rows{};
  PlayLawsCard laws;

  /// The strip at the top of the Diplomacy page's left column.
  DiploTopic topic = DiploTopic::Relations;
  std::array<WidgetId, k_diplo_topic_count> topic_buttons{};
  TopicCard topic_card;
  /// Widgets that belong to one side of the strip: true for Relations, false
  /// for the topic card.
  std::vector<std::pair<WidgetId, bool>> topic_members;

  /// The country the player is dealing with, or an overview of the player's
  /// wars, allies and threats while none is selected.
  WidgetId diplo_panel = k_invalid_id;
  WidgetId diplo_swatch = k_invalid_id;
  WidgetId diplo_title = k_invalid_id;
  WidgetId diplo_status = k_invalid_id;
  Meter diplo_stance;                 ///< how they see the player, -1 to 1
  /// The player's name in the world, -1 to 1, on the overview (D-051).
  Meter diplo_reputation;
  std::array<WidgetId, 6> diplo_lines{};
  std::array<Meter, 2> diplo_exhaustion{};  ///< the player's, then theirs
  WidgetId sanction_btn = k_invalid_id;
  WidgetId lift_btn = k_invalid_id;
  WidgetId aid_btn = k_invalid_id;
  WidgetId war_btn = k_invalid_id;
  WidgetId peace_btn = k_invalid_id;
  WidgetId alliance_btn = k_invalid_id;
  /// Under the Diplomacy card. `peace_btn` sits on it.
  PeaceCard peace;

  CrisisCard crisis;

  /// Hidden while nobody has an offer open.
  OffersCard offers;

  CountryMenu country_menu;
  DecisionCard decision;

  /// One column each.
  std::vector<PlayCard> military;
  RosterCard roster;
  /// Under the market's shelf: one card with the country's trade figures.
  std::vector<PlayCard> trade;
  MarketPage market;
  Rect market_strip{};  ///< where the trade figures go, set by the layout

  /// Widgets that belong to one page: visible only while `tab` is that page
  /// and they are not in `content_hidden`.
  std::vector<std::pair<WidgetId, PlayTab>> page_members;
  /// Hidden by the data behind them (no government, action not allowed),
  /// whatever the page.
  std::vector<WidgetId> content_hidden;
};

[[nodiscard]] PlayHud build_play_hud(int width, int height);

/// The Market page (market_page.hpp): makes its widgets, fills them, and places
/// them from (x, y) across `w`, returning the first free row. build_play_hud
/// and layout_play_hud call the first and the last.
void build_market_page(PlayHud& hud);
void set_market(PlayHud& hud, const MarketView& view);
int place_market_page(PlayHud& hud, int x, int y, int w);

/// What a click on this widget asks of the market, or nullopt for any other.
[[nodiscard]] std::optional<MarketClick> market_click(const PlayHud& hud, WidgetId id);

/// Reposition the top bar, tab bar and the cards of the current page for a
/// new window size. Does not reset label text.
void layout_play_hud(PlayHud& hud, int width, int height);

/// Switch page: updates the tab buttons, page visibility and layout inputs.
/// Call `layout_play_hud` afterwards.
void set_play_tab(PlayHud& hud, PlayTab tab);

/// The page a tab button opens, or nullopt for any other widget.
[[nodiscard]] std::optional<PlayTab> tab_for_button(const PlayHud& hud,
                                                    WidgetId id);

/// Switch the Diplomacy page to another topic. Refill the page and call
/// `layout_play_hud` afterwards.
void set_diplo_topic(PlayHud& hud, DiploTopic topic);

/// The topic a button of the strip opens, or nullopt for any other widget.
[[nodiscard]] std::optional<DiploTopic> topic_for_button(const PlayHud& hud, WidgetId id);

/// Fill the topic card. Entries past the ones it has are dropped.
void set_topic_card(PlayHud& hud, const TopicCardView& view);

/// Action of the topic card whose button this is.
[[nodiscard]] std::optional<std::size_t> topic_action_for_button(const PlayHud& hud, WidgetId id);

/// Show or hide a widget because of its data. Pages still decide whether it
/// can show at all.
void set_content_visible(PlayHud& hud, WidgetId id, bool visible);

/// Fills the list of companies on the Military page; the first k_roster_rows
/// show. Empty hides the card.
void set_roster(PlayHud& hud, const std::vector<RosterEntry>& entries, std::string_view summary);

/// Text and colour for the player badge in the top bar.
void set_player_badge(PlayHud& hud, std::string_view text, std::uint8_t r,
                      std::uint8_t g, std::uint8_t b);

/// Fill one tile. `caption` keeps the old one when empty.
void set_tile(PlayHud& hud, const Tile& tile, std::string_view value,
              TextStyle tone = TextStyle::Heading, std::string_view caption = {});

/// Fill one meter.
void set_meter(PlayHud& hud, const Meter& meter, const MeterView& view);

/// Show or hide a whole tile because of its data. The others close the gap.
void set_tile_visible(PlayHud& hud, const Tile& tile, bool on);

/// Show or hide a whole meter because of its data.
void set_meter_visible(PlayHud& hud, const Meter& meter, bool on);

/// Fill one figure of the top bar.
void set_top_stat(PlayHud& hud, std::size_t index, std::string_view value,
                  TextStyle tone, Trend trend);

/// Show the arrow for `trend` on an icon widget, or hide it.
void set_trend(PlayHud& hud, WidgetId icon, Trend trend);

/// Show or hide the way back to the player's country. `text` names it.
void set_back_to_player(PlayHud& hud, bool on, std::string_view text);

/// Show or hide the selected region's card.
void set_region_card(PlayHud& hud, bool on);

/// Tag at the right of the tab bar. Empty text hides it. The tone colours it:
/// red for a threat, green for one that is over, amber for a milestone.
void set_notice(PlayHud& hud, std::string_view text,
                TextStyle tone = TextStyle::Warning);

/// Whether `id` is part of the tag.
[[nodiscard]] bool is_notice(const PlayHud& hud, WidgetId id) noexcept;

/// Shows the question in the middle of the screen, or hides it when `title` is
/// empty. `layout_play_hud` places it.
void set_prompt(PlayHud& hud, std::string_view title, std::string_view note);

/// Fill and show the crisis card. Rows past the ones it has are dropped.
void set_crisis_card(PlayHud& hud, const CrisisCardView& view);

void hide_crisis_card(PlayHud& hud);

/// The text lines of the Diplomacy card, top to bottom. Extra lines are
/// dropped and unused ones cleared.
void set_diplo_lines(PlayHud& hud,
                     const std::vector<std::pair<std::string, TextStyle>>& lines);

/// Show or hide the peace card's frame, heading and answer.
void set_peace_card(PlayHud& hud, bool on);

/// Fill a row of the peace card. An empty `region` hides it. `stays`: the
/// region stays with who holds it now.
void set_peace_row(PlayHud& hud, std::size_t index, std::string_view region,
                   std::string_view name, std::string_view keep_text,
                   std::string_view back_text, bool stays);

/// `text` cut with "..." so it is at most `max_width` pixels wide.
[[nodiscard]] std::string elide(std::string_view text, int max_width, int px = 0);

/// Show the country menu with its top-left corner near (x, y), kept inside a
/// `screen_w` x `screen_h` window (all in window pixels). Rows past k_country_menu_rows are dropped.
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

/// Fill the Offers card, oldest first; no rows hides it. Rows past
/// k_offer_rows are dropped. The Diplomacy tab shows how many are open.
void set_offers(PlayHud& hud, const std::vector<OfferRowView>& rows);

/// Row of the Offers card whose button this is.
[[nodiscard]] std::optional<std::size_t> offer_row_for_button(const PlayHud& hud, WidgetId id);

/// Show the decision card, or refill it in place. `layout_play_hud` keeps it
/// in the middle of the window.
void open_decision(PlayHud& hud, std::uint32_t subject, const DecisionView& view);
void close_decision(PlayHud& hud);

/// True when (x, y), in window pixels, is over the open card.
[[nodiscard]] bool decision_contains(const PlayHud& hud, int x, int y);

/// Outcome line at the bottom of the menu (good = green, else red).
void set_country_menu_result(PlayHud& hud, std::string_view text, bool good);

}  // namespace gsg::ui
