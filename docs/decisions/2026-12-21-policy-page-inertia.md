# Policy page: pipelines, stock headings and laws (P3a)

Phase P3a of `docs/INERTIA_ARCHITECTURE.md` (section 3). UI only; no sim or
save change. The coordinator folds this into `DECISIONS.md` (as D-029).

- **Pipeline bars.** Each slider row that feeds an engine gets a thin bar under
  its level bar: how far the engine's effort pipeline has caught up with the
  engine's input (min / max of the two, so it also shows a cut draining).
  Economy rows feed the economy engine, Military feeds the military engine,
  the five Society rows feed legitimacy; tax, public spending, debt repayment
  and policing feed none and show no bar.
- **Stock headings.** The three section titles carry the stock each column
  builds: "Economy  Industrial depth 0.42  +0.06/yr", "Revenue & security
  Doctrine 0.30 ...", "Society  Trust 0.60 ...". The velocity is the change over
  the last 30 days, scaled to a year, from a daily history kept beside the
  graphs (not saved, reset on load); it shows "-" until 30 days have passed
  (D-016).
- **Laws card.** A full-width card under the three columns lists the nine laws
  with their status (in force for how long, cost, capital needed or cooldown)
  and an Enact or Repeal button that shows only when the change is allowed.
  The heading band shows political capital, the legislative cooldown and how
  much of the bandwidth is in use. Law rows are 22 px apart so the page's
  graphs and cash list still fit at 720p.
- **Deferred.** The "why a stock moved" cause list (section 3) does not fit at
  720p beside the cash list; it waits for P4, when the page can trade the
  population or treasury graph for it. Law slider bands are not yet drawn as
  stops on the bars.
