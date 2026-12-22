# War exhaustion, war goals and rebuilding (P2d)

Phase P2d of `docs/INERTIA_ARCHITECTURE.md`, wiring PRs #82, #90 and #91 into
the inertia stocks. The coordinator folds this into `DECISIONS.md` (as D-026)
at the phase gate. No save change: every field was in the v51 contract.

**War exhaustion** (`InertiaState::war_exhaustion`) builds from:

- casualties: 3 × (killed + half the wounded) × 0.001 / army strength, for
  each side of a battle;
- destruction: 0.05 × damage01 for the owner of the region fought in;
- Materials strain: 0.5 × Materials drawn for lost vehicles / the country's
  Materials stock (#91);
- decisive battles: 0.05 × territory secured for the loser of a battle in a
  war-goal region or one with a level 2+ resource site;
- war weariness: 0.0006 a day at war, times (1 − 0.5 × trust).

It fades 25% a year at peace and costs 0.0003 approval a day per unit.

**War goals and peace (D-021 reopened).** An AI declaration records its goal:
the target's border region with the most output, or up to three for a
breakaway. Two AI countries make peace when either side reaches 0.30
exhaustion or the aggressor holds its whole goal. #90's one-year timer is
now a three-year safety stop. A goal is dropped when its war ends.

**Rebuilding.** A battle's damage01 also adds to the region's war damage,
which costs the region half its output at full damage and lowers national
potential the same way, so the output gap does not close it. The region
rebuilds up to 0.002 × (0.5 + Materials slider) a day, using 50 Materials per
unit rebuilt, and stalls when its Materials run out.

**Rotation and healing (D-020 reopened).** Wounded return only in the rear
(no neighbouring region at war with the owner), at 4% × (0.5 + national
healthcare) a day, ×1.25 under Universal Healthcare.

**Doctrine** moves toward the troop-weighted mean experience of the army's
companies when that is higher than the effort target. A mean, so a small
army of veterans counts as much as a large one.

**Other couplings.** Tank and mechanized companies march at
(0.5 + 0.5 × Energy coverage) of their speed. A rebel fight's destruction
adds 0.3 × damage01 unrest to the region (D-019 reopened), so careful
counter-insurgency beats brute force. AI armies at war may grow to
12 + 12 × mass companies (#90 capped all at 12).

**Checked:** 593 sim tests pass, including the five-year baseline. The proof
scenarios exit 0 on seed 1.

**Not yet:** crises before war and grievances (next PR), the player's peace
offers on the Diplomacy page (P3d), and the veteran-doctrine floor for new
companies (with the ratchets, P2e).
