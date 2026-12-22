# Spy networks and reputation (D-051)

The design map lists espionage under Diplomacy, and the design notes ask for
stocks that build slowly, fade slowly and change how other countries treat the
player. Rules in `gsg/sim/espionage.hpp` and `gsg/sim/reputation.hpp`, screens
in `gsg/game/intel.hpp`.

**Spy networks.** A network in another country has a reach from 0 to 100% that
climbs toward a ceiling over about a year and fades over the next when it is
left alone. The ceiling is the owner's skill against the target's guard. Guard
comes from policing, trust, honest officials and the country's own service; an
autocracy watches everybody, so it is harder to get into, while a democracy's
trusted institutions start with a better service.

| Reach | Opens |
|-------|-------|
| 20% | Early warning: the case a government is building against you, months before it is a crisis, and whether it spies on you |
| 35% | Steal technology (industrial depth from a country that leads you), leak its war plans (takes half a crisis off what it holds against you) |
| 45% | Sabotage its biggest industry, stir up unrest in its angriest region |

Every operation shows its odds of working and of being traced before it is
ordered, takes 60 days, and is followed by 90 days of lying low.

**Size.** A big country runs up to five networks and a small one runs one, but
the small one's service learns faster. At 60% skill a service becomes a master
service, caught half as often, and stays one until it falls under 45%. Money
only keeps networks running; it doesn't make them better.

**Reputation.** One number per country, zero for one that keeps its word.
Leaving an ally, tearing up a trade agreement, attacking a partner, attacking
without cause and being caught spying each take some off at once, and 0.06 a
year comes back. Every AI country reads it in its monthly assessment
(`AssessmentParams::k_reputation`), so a broken promise to one country costs
trust in all of them. A war has cause when relations are hostile, there is a
crisis or grievance between the two, an ally is under attack, or the target
broke away from the attacker. The page and the country menu warn before an
attack that would cost reputation.

**AI countries.** They follow the same rules, but only spy on the player, and
only when hostile, in a dispute or at war with it, from day 180, three at a
time. They don't spy on each other yet, so a world without a player, and the
proof runs, are unchanged.

**On screen.** The Diplomacy page gets a strip over its left column: Relations
and Intelligence. With a country picked, Intelligence shows reach with a mark at
what opens next, the country's guard, what is known, and the operations. With
none picked it shows the player's own service and every network. No new window.

Chances are seeded rolls, so a loaded game plays on the same way. The save
version stays 54; networks and reputation are optional keys. All numbers are
placeholders awaiting calibration.
