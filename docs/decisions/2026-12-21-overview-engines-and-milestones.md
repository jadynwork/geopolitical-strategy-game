# Overview engine lines and milestone notices (P3b)

Phase P3b of `docs/INERTIA_ARCHITECTURE.md` (section 3). UI plus one sim
helper; no save change. The coordinator folds this into `DECISIONS.md`
(as D-030).

- **Trust replaces Stability** on the Globe page's country card. The old line
  showed stability programme spending, which D-016 already called confusing.
- **Three engine lines** under the resources row: economy (industrial depth),
  legitimacy (trust) and military (doctrine), each with its level, the 30-day
  velocity for the player's own country ("-" for others, which keep no
  history), and the strongest milestone held (Indispensable supplier or
  Sanction-resistant; Durable institutions or Trusted borrower; Credible
  deterrent, Elite veteran doctrine or Veteran doctrine).
- **Milestone notice.** The newest ratchet crossing of the last 30 days shows
  at the right of the tab bar on every page, the player's own first
  ("United Kingdom became a trusted borrower"). `milestone_text` in the sim
  writes the line, for the war room report card later too. Milestones are not
  saved, so a loaded game shows none until the next crossing.
- **Deferred.** A marker on the matching graph and the war room report card
  line wait for P3c.
