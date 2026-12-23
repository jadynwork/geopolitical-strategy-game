# Wars end in land settlements (D-046)

The design notes ask for wars that "end in meaningful settlements rather than
total-annexation slogs". Before this, captured land stayed wherever the front
stopped, and a peace only switched the war off.

**Occupied land** (`Occupation` in `forces.hpp`; `settlement.hpp`). A capture
records the region, its owner before the war, its holder and the day. The
holder owns it for every daily rule, as before. An owner that retakes its
region gets it back calm (the 0.25 capture unrest is removed). A country that
takes land from an occupier frees it for its owner, unless it is at war with
that owner too. Occupied land that revolts long enough to secede goes home
instead of founding a new state. If a war ends with no terms, everything goes
back on the next day.

**Terms** (`PeaceTerms`) list the occupied regions that stay with their holder.
All others the two took from each other return. Signing also stops their
battles, drops their war goals and logs the peace for the war room news.

**What a country accepts** (`weigh_peace`). The reasons of D-035 still decide
whether it will talk. An aggressor now also has to keep its goal in the terms,
and a country that keeps all it took and loses nothing says yes at any time.
Then the terms are weighed as a share of the country (half output, half
people): its own land signed away, plus half the worth of land it hands back,
minus half the worth of land it keeps. The most it yields is

    0.05 + 0.25 * (exhaustion / 0.30) + 0.35 if its capital fell
         + 0.25 * share of the country occupied

It never signs its capital away while it holds any land. With none left it
accepts anything.

**AI countries** (`settlement_terms`). In a war between two of them the
aggressor keeps the goal regions it holds and the rest returns. The capital is
spared, except when a breakaway is reclaimed whole. Against the player, a
losing AI (exhausted, without its capital, or a quarter occupied) also offers half of what it would yield, which leaves room to
bargain. A war to defend an ally now aims at the ally's captured regions, and
other goals pick a capital only when nothing else borders the aggressor.

**The player** gets a Peace terms card under the Diplomacy card, only while at
war with the selected country: one row per region with who gets it, their
answer, and a bar for how much is asked against their limit. It starts on the
best deal that costs the player no land. Giving up land always takes a click
on the card, so "Make peace" in the right-click menu never does it.

**Measured.** Two five-year worlds (seeds 1 and 2, no player) had 29 AI wars
each; 22 regions changed hands for good, one or two per pair of countries, no
country disappeared and nothing was left occupied. In a scripted war of the
USA against Mexico, Mexico would sign away 9 of 32 states after 90 days, 13
after 120, and 25 once its capital fell.

**Save.** Optional `occupation*` keys; still version 54. Older saves have no
record of land captured before this change, so that land stays where it is.

**Revert.** Set `r.country` directly in `resolve_engagement` instead of calling
`capture_region`: with nothing occupied, every settlement is a white peace.
