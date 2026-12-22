# Politics plan: regimes, factions, elite support and elections

Fix log item 20: "No factions, regime types, elections or elite support yet."
Laws are already in the game (saved, shown on the Policy page, D-025). This
plan adds the people a government answers to. Status: **built** (steps 1 to 3,
D-039 and D-040; step 4, the Factions card, is with the screen layout work).

## 1. Regime type

Three regimes, seeded from the roster's `government` field and saved per
country:

| Roster government | Regime |
|---|---|
| presidential or parliamentary republic, constitutional monarchy | Democracy |
| one-party state, absolute monarchy | Autocracy |
| missing | Hybrid |

Hybrid sits between the two in every weight below. A regime changes only
through an event (2.4); there is no slider for it.

## 2. Factions and elite support

Four factions, each with a support stock in [0, 1] that moves slowly toward
a target (the same `stock_approach` as the inertia stocks):

| Faction | Wants | Upset by |
|---|---|---|
| Business | low tax, industrial policy laws, GDP growth, low inflation | high tax, sanctions on it, debt crises |
| Labour | welfare, healthcare, low unemployment | austerity, high unemployment, food prices |
| Security | military and policing spending, a won war | defeat, war exhaustion, army cuts |
| Rural | agriculture spending, food stocks, low unrest | food shortages, high fuel prices |

Each regime weighs them differently (influence):

| | Business | Labour | Security | Rural |
|---|---|---|---|---|
| Democracy | 0.25 | 0.35 | 0.15 | 0.25 |
| Hybrid | 0.30 | 0.20 | 0.30 | 0.20 |
| Autocracy | 0.30 | 0.10 | 0.45 | 0.15 |

**Elite support** = the influence-weighted mean. It feeds:
- political capital regeneration, times (0.5 + elite support), so a backed
  government passes laws faster;
- approval, a small daily pull toward elite support in an autocracy (the
  elites shape the public line);
- laws: each law in the catalogue gains a faction it pleases and one it
  angers (a new column in `laws.csv`), so enacting one is a trade.

## 3. Elections (democracies)

- Every 4 years from the game's start (staggered per country so the world
  doesn't vote on one day), plus a snap election when approval stays under
  0.25 for 180 days.
- The vote is decided by approval, nudged by Labour and Rural support, with a
  seeded roll for the last few points: win above about 0.45.
- **Win:** a political capital bonus and a 2-year honeymoon of slower
  approval decay.
- **Lose:** see the decision below. For AI countries the government changes:
  its personality (fiscal hawk, populist and so on) is re-rolled toward what
  the strongest faction wants.
- The news shows elections 60 days ahead and the result.

## 4. Coups and crackdowns (autocracies and hybrids)

- Elite support under 0.30 for 120 days, with Security below 0.35, opens a
  coup risk shown on the screen; a seeded roll each month decides.
- A coup: unrest spike, political capital to 0, Security-friendly laws, the
  regime may move toward Autocracy. The player keeps playing the country.
- A crackdown option (policing spending up, Labour down) lowers the risk at
  a cost.

## 5. What it touches

New `gsg/sim/politics.hpp` and `src/sim/src/world_politics.cpp`; faction
support and regime saved as new keys (save version bump, which the
coordinator owns); tuning constants go in `tuning.csv`; laws gain two
columns. Screen: one Factions card on the Policy page and the election and
coup notices, placed by the screen-layout work. The five-year baseline and
proof scenarios stay in bounds.

## 6. Order

1. Regime, factions, elite support, capital and approval effects, tests.
2. Elections, news, the lose rule.
3. Coups and crackdown.
4. The Factions card with the screen-layout thread.

## Decision (made for Jadyn while away, 2026-12-22)

What happens when the player loses an election? Chosen: the game goes
on. Political capital drops to 0, the most recent law is repealed, approval
resets to 0.5, and a two-year opposition spell halves capital regeneration.
The alternatives are a game over (as in a "lose the country" mode) or no
effect beyond the news.
