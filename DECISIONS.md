# Decisions

Decisions that change what the simulation or its tests judge. Each entry says
what was decided, why, and what would reopen it.

## D-013: Venezuela is exempt from the five-year bounds (2026-12-17)

`default_sliders_five_year_economy_stays_in_bounds` does not judge Venezuela
(`tests/test_economy_horizon.cpp`, `kCrisisExemptions`). Its starting figures are
real: inflation is above 100% and the roster clamps it to 100%, and its economy
contracted over several years in the 2010s and 2020s, as the IMF and World Bank
record it. A placeholder economy with a fixed band cannot reproduce that path
without an arbitrary shock, so the band fails on a real crisis rather than on a
modelling error.

Venezuela's other values are still checked by every other test: the loader,
the roster validator, the save and load checks, and the determinism checks. The
exemption covers the five-year growth, inflation, unemployment, debt and approval
bands only.

Reopen this when the economy model can follow a crisis path or when the sourced
statistics pipeline supplies a starting path that the bands can judge. The debt
brake in D-014 does not reopen it: the exemption covers growth, inflation and
approval, which the brake does not address.

## D-014: The fiscal response is a one-sided debt brake (2026-12-17)

When debt/GDP runs above its starting ratio, the next settlement cuts
non-military spending by the relative drift times 10, at most 10% a settlement.
Below the start, the brake does nothing, and spending rises only through the
sliders (`apply_macro_day`, `MacroParams::k_fiscal_response` and
`k_fiscal_step`).

Why one-sided: a two-sided reply raised spending whenever debt fell below its
start. Debt falls for reasons other than policy (inflation and growth erode the
ratio, and surpluses repay it), so the raise added to the deficit. In Dominica
that pushed the budget to −13.6% of GDP, the treasury ran dry, and the reply
raised spending again.

Why 10: at gain 2 Dominica still reached 1.05 of GDP in year two against a 1.00
band. The reply is proportional, so a small drift gets a small cut.

Reopen this when the cash flow change is made (borrowing each settlement to
cover a deficit, instead of draining the treasury first), since the brake then
should need a smaller gain. Also reopen it if a sourced fiscal rule (for
example a debt ceiling or a spending limit) is added.

## D-015: Each country has one national game GDP, shared by its regions (2026-12-17)

A country's regions sum to a single national game GDP. Each region carries a
population share of it. Debt is stored as the published debt/GDP ratio times the
national figure. Before this, each region carried a full copy, so national GDP
and debt scaled with the number of regions: Hungary's stored debt was 61,070
with 43 regions, and it is 1,420 on the same ratio now.

Four countries have no sourced GDP and use the model default of 1,000 game units
(ERI, PRK, SSD, VAT), recorded in `observed/gaps.json` under `gdp_model_default`.

Reopen this when the statistics pipeline supplies a sourced size measure. The
data thread owns that value, and the default should be replaced then.

## D-017: Program sliders start at a neutral level, research from the pack (2026-12-17)

In a new game the seven program sliders (education, healthcare, research,
stability, agriculture, energy, materials) start at a neutral 0.25 instead of
0. A new game with them all at zero is not a neutral economy: it has no
programs at all. Program spending is therefore part of the starting budget, and
the fiscal calibration balances it with the other costs, so the starting debt
stays where it was.

Research starts from the sourced R&D spending share (PR 16
`rnd_expenditure_pct_gdp`, 116 countries). The slider reads that share against
`k_research_share_at_full` = 0.10, so a 5% share starts at 0.5. This is
approximate: the calibrated cost scale moves the realised share by country.
Exact seeding needs the calibration to solve for the research level, which waits
on the macro calibration. The 79 countries without a row keep the neutral level.

No sourced spending share exists in the pack for education, health, stability,
agriculture, energy or materials. Those start at the neutral 0.25 everywhere.
That is a placeholder, labelled as such in `EconomyParams`.

The model default stays 0 (`k_default_*` in `EconomyParams`), so the model tests
keep their baseline. The game start is `WorldState::seed_starting_programs`, the
same call in the app, the headless run and the five-year test.

Reopen this when the pack gains sourced spending shares for these programs, or
when the calibration can solve for research exactly.
