# Nuclear weapons (D-052)

The design map lists nuclear deterrence and a reputation cost for nuclear
weapons; the design notes ask for deterrence that bends a rival's calculation
without a fight. Rules in `gsg/sim/nuclear.hpp`, screen in
`gsg/game/nuclear.hpp`.

**Arsenals.** Nine countries start with the military stockpiles of 2026
(`data/world/rules/arsenals.csv`, estimates by the Federation of American
Scientists as published by Our World in Data). An owner can hold, build up
(about 7 a year for the United Kingdom, more for a big industrial country) or
cut its arsenal. Cutting earns reputation slowly.

**Deterrence.** A shield from 0 to 100% covers the owner and, at 60%, its
allies. Half of it comes from the first 15 warheads, so a small arsenal deters
nearly as well as a huge one. An AI country weighing a war needs up to five
times the usual superiority against a full shield, and counts the defence as at
least a fifth of its own army, so numbers alone don't break it. An ally of both
sides protects neither from the other. A nuclear warning strengthens the shield
against one country for 180 days and costs reputation.

**Getting them.** Any country with enough industry and size can run a secret
program: about six or seven years, 0.15% of GDP a year and two political
capital. Each month it may be found out, more likely as it nears its end and
with every foreign spy network that sees that far; sabotage sets it back. Being
found out, and the first weapon, both cost reputation and worry the nuclear
powers.

**Using them.** Only in war, and only on a second click. One region loses a
quarter of its people and all its industry; the army and the will to fight
suffer. The target answers in kind if it can, or its nuclear ally does. Whoever
went first loses every alliance and trade agreement, half a point of relations
with everybody, and all standing in the world.

**AI countries.** They never go first except as a last resort, once the player
holds 30% of their people, at up to 25% a month, halved when the player can
answer. They warn before that, and the risk is on the screen. They don't use
nuclear weapons on each other. A hostile AI country answers the player's
build-up with its own, and may start a program after the player builds, warns
or strikes (two at a time). With no player, arsenals stand still; only the
deterrence is felt.

**Not yet.** Alliances aren't in the starting data, so no country starts under
an ally's umbrella. Delivery systems and missile defence aren't modelled.

The save version stays 54; the keys are optional, and a save without them gets
the 2026 arsenals. All numbers except the arsenals are placeholders.
