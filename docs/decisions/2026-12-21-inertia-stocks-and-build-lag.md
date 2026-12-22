# Inertia stocks and build lag (P2a, save v52)

Phase P2a of `docs/INERTIA_ARCHITECTURE.md`. The coordinator folds this into
`DECISIONS.md` (as D-024) at the phase gate.

**Decided:**

- A new game seeds every country's inertia state in
  `WorldState::seed_starting_programs`, the game's single start call (D-017):
  mass from the pack's `gdp_usd`; industrial depth from manufacturing value
  added plus half of gross capital formation, over 70 (China 0.64, Estonia 0.33, the USA
  0.29, the UK 0.25); institutional trust
  from roster approval and corruption (the pack has no governance index);
  doctrine 0.3. The starting stocks are saved as anchors (save v52).
- Each day (`apply_inertia_day`, before GDP), each engine's effort moves toward
  what its sliders ask over its build lag (365, 180 and 270 days, times
  0.5 + 1.5 × mass, so the USA's economy lag is about two years and
  Estonia's about 9 months). Each stock moves toward
  `anchor + 0.55 × (effort − effort at the start)`: up at 35–45% of the gap a
  year, down at 6% a year.
- Industrial depth and trust scale **potential** output
  (`exp(0.35 × Δdepth + 0.25 × Δtrust)`), and GDP moves by the day's change, as
  the stage 6a supply factor does. The output gap therefore does not close a
  built stock back down.
- Below the starting effort the target does not fall (slope 0). AI governments
  trim the neutral starting programs to almost nothing in default play, and the
  USA's year-2 growth already sits 0.02 points inside the five-year bound
  (−2.98% against −3%), so any drag there fails
  `default_sliders_five_year_economy_stays_in_bounds`. Neglect gets its cost
  from the bandwidth and trust drains in P2e instead.

**Measured** (`gsg_headless --proof tanker`, seed 1, USA maxes education,
healthcare, research and infrastructure for two years then cuts back): a year
after the cut the GDP lead keeps 81% of its size (54% before), and the new
stocks gain 0.3% of their two-year rise in the first 90 days, then more in
year 2 than in year 1. Those three checks are now on. The first-quarter fall
after the cut is still 1.3% because the demand flows stay as they are; that
check waits for P2e.

**Not yet:** ratchet floors, mass beyond build lag, doctrine effects, war
exhaustion inputs, and knowledge (still `research_level`, without a pipeline).
Saves from before v51 load with no inertia state, so an old game keeps playing
as before.

**Revert:** stop calling `seed_inertia`; unseeded countries are untouched.
