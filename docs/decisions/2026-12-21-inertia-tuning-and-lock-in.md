# Inertia tuning and lock-in proofs (P4)

Phase P4 of `docs/INERTIA_ARCHITECTURE.md`. Folded into `DECISIONS.md` as
D-034.

**Trusted borrower moves to 0.62 (down 0.47).** At 0.60 the UK started on the
threshold and held the ratchet in every run, so its legitimacy plan could not
show what the ratchet does. At 0.62 the UK and the USA must earn it (Estonia,
at 0.63, still starts with it); the five-year baseline and every unit test
still pass.

**New proof scenario `lockin`** (ctest `proof_lockin`), the RFC's S2 checks
that P2 left out:

- A mutual USA-China sanction at day 1,095: China's worst supply loss in the
  next 180 days is 0.61% with its economy plan against 1.23% without (at least
  40% smaller required).
- A debt shock at day 1,095 taking the UK's debt to half a year's GDP above
  its starting ratio: its risk premium rises 0 points with its legitimacy plan
  (trusted borrower and fiscal rule) against 1.34 points without (at least 30%
  less required).
- Path dependence: a UK that builds legitimacy for two years and then its army
  for two ends with trust 0.687 against 0.600 and doctrine 0.342 against 0.409
  for a UK that built its army all along.

**S3 additions** in `small`: Estonia's new companies start at 20% experience by
the end (doctrine is a mean, so a small veteran army passes it on), and the
USA's law cooldown is longer (163 days against 102).

**Seeds.** Every proof check passes on seeds 1, 2 and 3. The USA's first
ratchet in `small` lands on day 1,099 on seed 1, just past the 1,095 the check
asks; that margin is the one to watch if constants move.

**Still open.** AI law adoption (D-028), the S3 deterrence check (it needs an
alliance the scenario would have to script), the "why a stock moved" cause
list (D-029) and the region overlays (P3f, after #88).
