# The Security Council and the IMF (D-053)

The design map lists international bodies and a reputation cost for broken
promises. Rules in `gsg/sim/world_bodies.hpp`, screen in
`gsg/game/bodies.hpp`.

**The council.** The real fifteen members of 2026, five with a veto and ten
elected (`data/world/rules/council.csv`, with every UN member's regional
group). Next year's real winners join in January 2027. After that each seat
that falls free goes to a country of the same group, picked by standing, size,
a seeded roll, and whether it campaigned. The player never sits without
running.

**A case.** A country can only be brought up for something it did: starting a
war, attacking without cause, using or threatening nuclear weapons or being
found building them, threatening a neighbour, or a poor reputation. That gives
a case from 0 to 100%.

**A vote.** One resolution at a time, 30 days on the floor, nine votes to pass
and no veto. Asking for one sours relations with the target. Condemning a country needs the weakest case and costs it
reputation. Sanctions need more: every AI country that is no friend of the
target stops trading with it for a year, and the player has 60 days to join or
loses reputation. A mandate for war needs the most and makes a war on the
target cost no reputation for a year. A member weighs the case against its ties
to the target and to whoever asked, its regional group and regime, and how far
the target outweighs it, so the strong are hard to condemn. The screen shows
the same sum before the player asks, and lobbying shows its effect at once. A
veto that decides the matter costs reputation.

**The IMF.** A country whose treasury holds under 2% of a year's GDP can borrow
3% of GDP, added to its debt. For two years it has to keep taxes at 50% or more
and spending at 45% or less. Keeping the terms earns reputation. Breaking them
costs it and shuts the door for ten years.

**AI countries.** They vote on everything, but only bring resolutions against
the player, at most one every six months, and only with a real case. With no
player nothing is brought, so that world is unchanged except for who holds a
seat.

**Not yet.** AI countries don't take IMF loans or accuse each other. Peacekeepers,
the World Bank and regional bodies aren't modelled.

The save version stays 54; the keys are optional, and a save without them gets
the seats of 2026. All numbers except the membership are placeholders.
