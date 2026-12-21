# Military page: doctrine, credibility, exhaustion and rotation (P3c)

Phase P3c of `docs/INERTIA_ARCHITECTURE.md` (section 3). UI only; no sim or
save change. The coordinator folds this into `DECISIONS.md` (as D-031).

The Military page's info card now reads, in three columns:

- **Strength**: army strength, readiness, and doctrine with the milestone held
  (Veteran, Elite veteran, Credible deterrent).
- **Spending**: military budget, and the experience a newly raised company
  starts with under veteran doctrine ("20% experience").
- **Posture**: credible defence (army × (1 + doctrine gained) + half of each
  ally's army, the figure an AI weighs before attacking, "deters 3:1" with the
  Credible deterrent), units tied down, war exhaustion (in the warning colour
  at the 0.30 at which AI countries make peace), and how many companies have a
  quarter or more of their men wounded and should rotate out to heal.

The old Deterrence row (army × readiness) goes, as section 3 asked. The page's
graph now plots doctrine instead of population, which the overview already
shows. Materials strain and the war room cards wait for P3f, where the war map
overlays land.
