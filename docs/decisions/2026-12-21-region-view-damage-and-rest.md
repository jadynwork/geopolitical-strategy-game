# Region view and war map: war damage and companies that need rest (P3f)

## Decision

- **War damage** tints a state in the region view, stronger with more damage. A
  plate under the state's name gives the figure ("War damage 34%") and a bar
  that empties as the state rebuilds.
- **Companies that need rest** (a quarter or more of their men wounded, the rule
  the Military page counts by, now `gsg::needs_rotation`) are counted on the
  same plate. On the map the company's badge carries an amber cross, its
  subtitle reads "24 wounded // needs rest", and the order box of a selected
  company says to heal it away from the front.
- Only the player's own companies are marked. Enemy wounded would be
  intelligence the player doesn't have.
- States too small on screen for a plate (under 90 px across) keep the tint
  only. Everything fades with the sector grid, like the state names.

The tint is drawn on the CPU into the HUD image (`globe::shade_rings`) from the
grouped region outlines, thinned to about 400 steps across a ring, and only for states
with damage.

## Reopen when

- The land patch gains a per-state data layer: the tint could move to the GPU.
- Crisis borders should show on the map too. (Done: `gsg/globe/shared_border.hpp`.)
