# Five unrest stages (D-013)

The design map (DESIGN.md, "Stability and rebellion") calls for stages
grumbling → protests → strikes/riots → insurgency → civil war/secession. The
sim had two (rebelling, then secession). This adds the other three and splits
rebellion into insurgency and civil war, built on the existing timers.

| Stage | Entered when | Effect each day (scaled by the stage's population share of the owner) |
|---|---|---|
| Grumbling | unrest ≥ 0.45 | none; a warning shown in the overview and region label |
| Protests | unrest ≥ 0.60 | approval −0.002 × share |
| Strikes and riots | unrest ≥ 0.75, before the 30-day timer makes the region rebel | region GDP −0.1%; approval −0.003 × share; siblings +0.005 × (share − own) unrest |
| Insurgency | rebelling (30 days at ≥ 0.75, as before) | unchanged: GDP out of national income, army tied down, spread, approval |
| Civil war | 30 or more rebelling days | insurgency plus another 0.25 × share army tied down and 0.01 × (share − own) sibling unrest |
| Secession | 60 rebelling days (unchanged) | unchanged, including no self-secession (D-012) |

All numbers are PLACEHOLDER constants in `EconomyParams`.

**Why derived, not saved:** the stage is a function of `unrest`, `rebelling`
and `rebelling_days` (`unrest_stage()`), so the save format (v43) and state
equality are unchanged. Grumbling and protests can flicker at a threshold with
the daily ±0.001 unrest jitter; their effects are small enough that this does
not matter. Add hysteresis with a saved field if it shows in play.

**Balance:** on the real roster with default sliders no region reaches 0.45
unrest in five years (measured on `integration/playable-build` d2425ce, daily
count of regions per stage), so the new effects do not touch
`default_sliders_five_year_economy_stays_in_bounds`. They only act once a
player or AI drives a region into unrest.

**Not done here:** reasons shown per region (which driver pushed unrest up),
and stage-specific player responses (e.g. negotiate with protesters, curfew).

**Revert:** set the new `k_*` stage constants to 0 and the thresholds to 1.0;
civil war then behaves as insurgency.
