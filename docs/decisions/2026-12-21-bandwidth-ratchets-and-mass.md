# Bandwidth, ratchets and mass (P2e)

Phase P2e of `docs/INERTIA_ARCHITECTURE.md`. The coordinator folds this into
`DECISIONS.md` (as D-027) at the phase gate. Save version 54: each country
keeps the program sliders it started with (`inertia.start_sliders`); older
saves take their current sliders.

**Shared bandwidth.** Load is the effort above the calibrated start, summed
over the three engines, times (1 + 0.3 × mass). Capacity is
(0.25 + 0.15 × mass) × (0.7 + 0.6 × trust). Efficiency is capacity / load,
capped at 1, and multiplies every rise rate. Above capacity a country also
loses 0.01 political capital a day per unit of overload, and the stocks of
engines it is not pushing wear toward their floor at 0.10 a year per unit of
(load / capacity − 1): spreading thin leaves blind spots.

**Mass.** Rise rates also take an agility factor of 1.25 − 0.6 × mass, on top
of P2a's build lag, so a light country like Estonia builds roughly twice as
fast as the USA from the same effort. Unrest recovers at
(0.6 + 0.8 × trust) against the same at the starting trust.

**Flows damped.** The demand flows from the program sliders (program spend,
sector spend, trend effects) keep their value at the starting sliders but
take only 25% of any change from there, times bandwidth efficiency. Lasting
output comes from the stocks; spending alone is no longer a free lunch.

**Ratchets.** Up at a threshold, down only well below it, and a crossed tier
raises the stock's floor:

| Ratchet | Stock | Up | Down | Effect |
| --- | --- | --- | --- | --- |
| Sanction-resistant | industrial depth | 0.38 | 0.28 | 70% of blocked trade re-routed at once, adaptation × 2 |
| Indispensable supplier | industrial depth | 0.70 | 0.52 | (effect waits for P2f stance reactions) |
| Trusted borrower | trust | 0.60 | 0.45 | safe debt ratio +0.3, premium slope × 0.5 |
| Durable institutions | trust | 0.70 | 0.58 | trust floor |
| Veteran doctrine | doctrine | 0.36 / 0.55 | 0.28 / 0.45 | new companies start at 0.20 / 0.35 experience, readiness ≥ 0.5 × doctrine |
| Credible deterrent | doctrine tier 1 and deterrence above the median | | | an AI needs a 3:1 army ratio to attack (#90 asks 2:1) |

Tiers a country already holds at the start are seeded quietly; a crossing in
play is a milestone (kept for the news and the UI, last 32, not saved).

**Law effects.** Fiscal Rule: risk premium −0.01 and its holder skips the
automatic debt brake (D-014). Strategic Reserves: +0.15 of blocked trade
re-routed at once. Professional Army: upkeep × 1.1. Conscription:
mobilisation ceiling × 1.5. Forward Basing: power projection × 1.3.

**Proofs.** The flows, mass and bandwidth checks are on. "No free lunch" now
passes when debt is higher or the D-014 brake cut other spending, since the
brake is how the bill arrives. All thresholds are placeholders for P4.
