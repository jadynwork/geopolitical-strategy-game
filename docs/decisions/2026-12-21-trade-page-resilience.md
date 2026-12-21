# Trade page: supply chains and resilience (P3e)

Phase P3e of `docs/INERTIA_ARCHITECTURE.md` (section 3). UI plus one sim
helper; no sim behaviour or save change. The coordinator folds this into
`DECISIONS.md` (as D-033).

The Trade page's placeholder food, energy and materials export and import
pairs go (the overview's stage 5 external figures already cover trade). Its
three columns now read:

- **Balance**: trade balance a day, and goods exports and imports.
- **Supply chains**: the stage 6a supply factor F on potential output (in the
  bad colour below 99.5%), and the share of inputs still cut off after
  re-routing and adaptation.
- **Resilience**: industrial depth with the milestone held (Sanction-resistant,
  Indispensable supplier), and the share of newly blocked trade re-routed at
  once (50%, 70% when Sanction-resistant, +15 points under the Strategic
  Reserves Act).

`immediate_diversion(country)` now holds that last rule in one place for both
the supply-chain step and the page.
