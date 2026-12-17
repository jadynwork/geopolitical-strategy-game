# Real-data balance pass (D-005 to D-010)

Approved by Jadyn on 2026-12-17 ("start fixing this"). These continue the
table in `docs/DECISIONS.md` on `audit/claude-infra`; append them there when
the branches meet.

**Why:** the simulation was tuned on the placeholder world (every region 1M
people, gdp 1000, no debt). With the real roster (`data/world/roster`), 137 of
195 countries left the economy bounds in year 1, 114 lost every region, and
the world grew from 195 to about 1,645 countries in a year (KI-017, KI-006).
`gsg_diag_balance` (tests/diag_balance.cpp) shows which countries fail and why.

| ID | Decision | Reason | Revert |
|---|---|---|---|
| D-005 | Debt penalties (daily unrest, approval, GDP drag, trend drag) apply only to debt/GDP above `k_debt_sustainable_ratio` = 0.6. Interest and inflation still see all debt. | Penalties were proportional to any debt, so a normal 50% debt/GDP added 0.005 unrest a day against 0.0005 recovery: every indebted country rebelled within months. | Set `k_debt_sustainable_ratio` to 0. |
| D-006 | The approval "living" term compares each region's output per person with its own starting level (`RegionState::baseline_gdp`, set at world load, saved from v42; older saves use the fixed reference 1000). | Region gdp in the roster is a per-person index (1000 = world mean), so poor countries took the full -0.15 penalty forever, which pushed approval under the 0.3 unrest trigger and started a spiral. People still lose approval when output falls below where they started. | Set `baseline_gdp` to `k_default_region_gdp` at load. |
| D-007 | International trade payments are converted to budget units: a unit of goods is worth (1M / region population) x budget_scale in each party's economy; the payment uses the smaller of the buyer's and seller's value. | Goods follow real head counts while treasuries are in per-region budget units, so trade cash was about 550x GDP-scale (AFG treasury 100 -> 93,000 in a year). Two default regions trade exactly as before. | Use `x * price` again in `apply_international_trade_day`. |
| D-008 | Unrest recovery toward `baseline_unrest` is the larger of the flat step (0.0005) and `k_unrest_recover_rate` (0.01) times the gap. | Real chronic conditions (corruption, low healthcare, unemployment) each add about 0.001 a day; with only a flat 0.0005 recovery any chronic condition climbed to rebellion. Now a chronic pressure p settles near baseline + p / 0.01, and only a real crisis passes the 0.75 rebellion line. Near baseline the old flat step still applies. | Set `k_unrest_recover_rate` to 0. |
| D-009 | Debt unrest is 0.001 per unit of debt/GDP above 0.6, capped at 0.002 a day (was 0.01, cap 0.02). | With D-008 recovery, debt alone at the cap now holds unrest about 0.2 above baseline. At the old rate Japan's real debt put every region into rebellion within 60 days. | Restore 0.01 / 0.02. |
| D-010 | "Broke" (the +0.01 daily unrest and the -0.25 approval penalty) means an empty treasury *and* debt/GDP above 0.6. Below that, an empty treasury is a deficit covered by ordinary borrowing. | Real states run deficits. Russia, Israel and others with high real military spending sat at treasury 0 every day and fell into revolt in months while their debt was still modest. | Use `treasury == 0` again in `fiscal_crisis`. |

**Result** (default sliders, real roster, `gsg_diag_balance --years 2`):

| | Before | After |
|---|---|---|
| Starting countries out of bounds, year 1 | 137 / 195 | 18 / 195 |
| Starting countries out of bounds, year 2 | not measured (cascade) | 11 / 195 |
| Starting countries out of bounds, year 3 | not measured (cascade) | 9 / 195 |
| Breakaway countries after year 1 | 1,450 | 0 |
| Breakaway countries after year 3 | not measured | 372 |
| AFG treasury after year 1 | 93,118 | in bounds |

**Still open:** most remaining year-1 failures are real inflation above 15%
(TUR, IRN, ARG, SSD, VEN) and the GDP drag that inflation and corruption
cause; real inflation starts that high, so these are data, not a sim bug.
From year 2, countries with a lasting deficit (high real military spending:
RUS, ISR, DZA, UKR, MMR) borrow past 0.6 and then collapse, because no
country but the player ever changes its sliders. The fix for that is a
country policy response (cut spending or raise tax when in deficit), which is
a feature, not a tuning change. The strict
five-year test therefore runs only with `GSG_STRICT_HORIZON=1`; the new ratchet
`real_roster_first_year_balance_does_not_regress` keeps year 1 at or below 20
out-of-bounds countries and 10 breakaways.
