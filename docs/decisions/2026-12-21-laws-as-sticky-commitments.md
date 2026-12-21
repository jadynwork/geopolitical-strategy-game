# Laws as sticky commitments (P2c, save v53)

Phase P2c of `docs/INERTIA_ARCHITECTURE.md`. The coordinator folds this into
`DECISIONS.md` (as D-025) at the phase gate.

**Decided:** the dormant Laws mechanism (`laws.hpp`) becomes the nine-law
catalogue of RFC 2.6, three per engine, and is applied every day
(`WorldState::apply_laws_day`, first in `advance_day`):

- A law in force holds one or two sliders in a band (for example Universal
  Healthcare keeps healthcare at 0.40 or more), so cutting a committed
  program means repealing the law first. The band holds whatever set the
  slider: the player, the AI or the headless runner.
- It multiplies the rise rate of its engine's stock (Professional Army ×1.4,
  Civil Service Reform ×1.3 and every build lag ×0.85), and some shift
  approval each day.
- Enacting costs political capital (2 to 4); repealing costs half. A new
  game gives each country 3, regenerating at about one point every 230 days,
  faster with approval and trust, up to 10.
- Any enactment or repeal starts a legislative cooldown of
  `120 × (0.6 + 0.8 × mass) × (1.2 − 0.4 × trust)` days (58 to 202), and adds
  `0.03 × (1 − trust)` unrest to every region of the country over 30 days,
  shown as the new cause "New or repealed law".
- Repealing within a year of enacting costs 0.03 trust the next day.

Each law's further effect (Fiscal Rule's risk premium, Strategic Reserves'
sanction cushion, Conscription's army ceiling and others) is named in the
catalogue's `later` text and arrives with P2d and P2e.

AI governments do not enact laws yet (P2f), so default play is unchanged and
`default_sliders_five_year_economy_stays_in_bounds` still passes.
`gsg_headless --law COUNTRY LAW` enacts laws at the start, and the
divergence and small proof plans now enact their laws as soon as capital and
the cooldown allow.

Save v53 adds each law's days in force, the days since the last change, and
a pending trust hit. No country could hold a law before v53, so older saves
load with none.

**Revert:** an empty catalogue turns every law off; bands, unrest and trust
hits then never apply.
