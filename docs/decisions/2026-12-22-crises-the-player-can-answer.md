# Crises the player can answer (D-045)

`docs/INERTIA_ARCHITECTURE.md` 2.8 asks for crises "that players can deter or
negotiate down". Crises already opened and ended on their own (D-028); the
player could only act on them sideways, through aid or an alliance, and was not
told why one ended. D-032 left the buttons for later. This adds them.

## Rules (`gsg/sim/crisis.hpp`)

Each answer draws on a different strength, so treasury cash does not settle
everything:

| Answer | Strength | Cost | Effect |
|---|---|---|---|
| Hold talks | trust | 0.5 political capital, once a month | grievance down 0.10 + 0.40 x trust; half that with a militarist government or one reclaiming a breakaway |
| Pay them off | treasury | 1% of GDP, 4 points of approval | grievance down by up to 0.6, less when the sum is small to them; leaves 0.5 behind, so they return sooner |
| Mobilise the army | military | 1 political capital, 0.2% of GDP | own army counts 50 points more. If that deters them the grievance fades; if not it grows by 0.15 |
| Call their bluff | nerve | none | settled today: war at the base chance plus 0.3 per time over the strength they need (90% at most), otherwise they back down and approval rises 3 points |
| Mediate (someone else's crisis) | trust | 0.5 political capital | talks at three quarters strength |
| Promise to defend them | military | 1 political capital | half the player's army joins the defence, and the player joins the war if it comes |

- **Chance of war.** It is now in proportion to the grievance left at the
  deadline: none at 1.0, the old 35% (60% for a breakaway) at 1.5, more above
  that. A crisis nobody touches reaches exactly 1.5, so AI countries behave as
  before.
- **Quiet afterwards.** A crisis the player settled by talks holds for 180
  days, by deterrence or a called bluff for a year. A paid one buys none.
- **Forecasts.** Every answer shows the chance of war it leads to, from the
  same code that decides it. `crisis_option_forecasts_match_what_happens` holds
  the two together.
- **Loose ends.** A crisis closes when its two countries go to war some other
  way, and a month after its deadline when the aggressor was busy fighting
  someone else. Before, it stayed open with no days left.
- **Saves.** Optional `crisis_*` keys. The version stays 54, and older saves
  load with their crises unanswered.

## Screen

The Diplomacy page gets one card at the right edge: who threatens whom and why,
the risk of war, how the defence stands against what makes them back down, and
two columns, "Talk it down" and "Face it down". Each button has one line for
the risk and one for the cost. The crisis line on the left card is gone. A
threat against the player stops the clock, opens the page, and shows as a red
tag on every page until it ends; the tag then says how it ended for 30 days.

On the map, the border between the two countries turns red for as long as the
crisis lasts, on the globe and in the region view. The player's own crises are
heavier and carry a name ("Russia threatens you"); others are named only in the
region view. The line follows who holds each state, so breakaways and conquered
land are right too. Countries that do not touch have no line.

## Checked

- With no player action, five years as the USA give the same 37 crises and 6
  wars on the same days as before the change.
- Belgium, Slovenia and Greece were each threatened within 250 days and played
  through every answer; the USA mediated and defended Malawi against Tanzania.

## AI countries answer too (D-061)

A threatened AI country answers once per crisis, on its monthly turn, with the
same moves at the same price. It takes the one that lowers the chance of war
most, weighed by its government: austerity governments talk, growth ones talk
or pay, populists and militarists mobilise, and a militarist may call the
bluff. It leaves a threat alone below a 5% chance of war. An ally, the player's
included, promises to fight only when that alone stops the attack.

Over four years (seeds 1 and 2) AI countries declared 12 and 11 wars, down from
20 and 20. They answered 58 and 60 times: 26 and 28 by talks, 17 and 18 by
paying, 15 and 14 by mobilising. The crisis card says what was done.

## Left out

The player cannot start a crisis. The numbers are placeholders in
`data/world/rules/tuning.csv` (`CrisisParams`).
