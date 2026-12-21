# AI gravity, crises before war and durable alliances (P2f)

Phase P2f of `docs/INERTIA_ARCHITECTURE.md` (2.7 and the crisis part of 2.8).
The coordinator folds this into `DECISIONS.md` (as D-028) at the phase gate.
No save change: gravity, grievances and crises were in the v51 contract, and
AI stances were already saved.

**Gravity.** G = mass × (depth + trust + doctrine) / 3. Its one-year average
(`gravity_slow`) follows it day by day; a save from before P2f starts the
average at today's value.

**Monthly assessment** (`assessment.hpp`, run at the end of the AI's monthly
turn). Each AI country reads its neighbours, its allies and the ten
highest-gravity countries. Every term is change since the start, so the 2026
world stays the equilibrium:

- trade: the other's share of world dollar GDP × (its depth × (1 − own depth)),
  against the same at the start; positive dependency counts 50% more per
  Indispensable supplier tier;
- security (non-neighbours): the other's doctrine gain × its trust, half as
  much without Forward Basing or Credible deterrent, 1.5× for an ally;
- trust: the other's trust gain;
- threat: the other's doctrine gain, × 1 next door, × 0.3 far away when it
  projects power, 0 for an ally.

Stance = 8 × trade + 2.5 × security + 1 × trust − 2 × threat, clamped to ±0.6,
and zero below 0.02. The reason is the largest term in the stance's direction;
a growing threat next door from a country whose gravity is 2% above its
one-year average is "rising power". The AI now owns its stances toward the
countries it assesses (a scripted `--stance` from an AI is overwritten there).
The Diplomacy page can recompute the reason with `assess_pair`.

**Rising power.** An AI adds up to 0.06 to its military target, in full when a
rising neighbour's gravity is 6% above its average.

**War readiness (#90).** Defence = target army × (1 + doctrine gain) + half of
each ally's army; the aggressor needs 2× that, or 3× against a Credible
deterrent.

**Crises before war (D-021 reopened again).** Reclaiming a breakaway, a hostile
border and opportunism no longer roll monthly. While a reason holds its
grievance grows 0.25 a month, and it falls 0.5 a month when it doesn't. At 1 a
60-day crisis opens (`crisis_text`: "X threatens Y over a hostile border").
If the grievance still stands when it ends, war follows on a seeded roll of
35% (60% for a breakaway); either way the grievance starts again. The target
defuses it by mending relations, deterring or finding an ally. Defending an
ally next door keeps its monthly 30% roll.

**Durable alliances.** Once formed, an alliance holds until a stance falls
below 0.5 − 0.3 × the lower trust of the two, instead of breaking the day it
dips under 0.5.

**Not in this phase.** AI law adoption by personality (2.6) waits for P4:
AI governments trim their programs toward zero, so most laws' bands would
force spending back up and move the five-year baseline. The S2 "ratchets do
something" shocks, S2 path dependence and the S3 density, deterrence and
mass-cost checks are P4 proof work.

**Proofs.** The AI checks are on and pass: 194, 188 and 193 AI countries change
stance toward the UK (trust), the USA (security) and China (trade), and six AI
neighbours of a rising power raise their military. The effect is wide; P4
tunes how many countries notice.
