# Corruption unrest ramp and no self-secession (D-011, D-012)

Part of the real-data balance work Jadyn approved on 2026-12-17. Numbering
continues D-005 to D-010 on `fix/real-data-balance` (that branch predates the
economy stages and is not meant to merge). Append to `docs/DECISIONS.md` on
`audit/claude-infra` when the branches meet.

**Measured on `integration/playable-build` b1b48f3** with `gsg_diag_balance`
(real roster, default sliders, 195 countries, 3,194 regions): year 1 has no
breakaways, but by year 3 there are 338 new countries, all from five
starting countries (VEN 85, TZA 85, HUN 78, SDN 66, TTO 22).

| ID | Decision | Reason | Revert |
|---|---|---|---|
| D-011 | Corruption above 0.6 adds `k_corruption_high_unrest` (0.001/day) times min(1, excess / 0.1), in both the daily corruption step and the calibrated chronic offset. | Hungary and Tanzania start at exactly 0.600 and Trinidad and Tobago at 0.590, so their chronic offset is 0. When computer budgets spend a little under 0.5, corruption creeps to 0.601-0.605 and the full 0.001/day switched on at once. Unrest then fed unemployment and approval, and the countries split. | Set `k_corruption_unrest_ramp` to a tiny value (e.g. 1e-9). |
| D-012 | Regions do not secede when every region their country still owns is ready to secede on the same day: a country cannot break away from itself. | The last rebelling regions of a collapsed country formed a new country, kept their unrest, rebelled again and formed another, over and over (25 Venezuelan regions became 85 countries). | Remove the `group.size() >= owned` check in `apply_rebellion_day`. |

**Result:**

| | Before | After |
|---|---|---|
| Breakaway countries, year 2 | 49 | 24 |
| Breakaway countries, year 3 | 338 | 28 |
| Origins, year 3 | VEN, TZA, HUN, SDN, TTO | VEN 16, SDN 10, MWI 2 |

**Still open:** Venezuela (real inflation near 100%) and Sudan are in real
collapse and still lose regions; a fully rebelling country now stays in
rebellion instead of cascading. Whether a whole-country rebellion should end
in a change of government (unrest reset, approval reset) is a design question
for the owner, not done here. `default_sliders_five_year_economy_stays_in_bounds`
still fails on SDN year-1 growth, as it did on b1b48f3 before these changes
(KI-017).

`gsg_diag_balance` (tests/diag_balance.cpp) is the diagnostic used: per-year
counts of countries outside the economy bounds, breakaways by origin, and
`--country ISO` monthly traces. Its bounds still assume the old money scale
(e.g. unemployment at least 2%), so its "failing" counts overstate problems
on the stage-3 economy; the breakaway counts are exact.
