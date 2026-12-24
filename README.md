# Geopolitical strategy game

Run a country in the real 2026 world. All 195 countries and their 3,360
first-level regions are on a 3D globe, a sourced economy runs underneath, and
wars and rebellions are fought as companies on the strategic map and as
XCOM-style turn-based battles on the ground.

The game is written in C++20 with CMake. It has no engine and no third-party
UI library: the window, DirectX 12 renderer, UI, text, map drawing and battle
rasterizer are written in this repo.

> **Which branch?** Day-to-day work merges into
> [`integration/playable-build`](https://github.com/jadynwork/geopolitical-strategy-game/tree/integration/playable-build),
> and `main` is brought up to date from it. On Dec 18, 2026 the two matched.

## What you can do now

- **Start a game.** Main menu with New Game, Load Game and Quit, and
  Continue while a game is open. New Game opens
  a searchable country list; pick one and you start on your country.
- **The globe.** A DirectX 12 globe with real colour and elevation, country
  borders and first-level region borders (`R`), and a sun and planets behind
  it. Drag to rotate, wheel to zoom, click a country or region to inspect it.
- **Run your country.** Pages for the map, Policy, Military, Diplomacy and the Market.
  The overview shows sourced figures with their source tag, graphs over time
  (population, budget, approval, treasury), a "why did this change" cash-flow
  panel, and the daily causes of unrest. Policy sliders cover every spending,
  tax and investment lever in the simulation. Debt is always on screen, and
  people and lenders remember your budget: tax rises and cuts cost votes, and
  too much debt forces cuts on you.
- **A real economy.** Population, GDP, unemployment, debt, inflation, tax
  revenue, trade and military figures come from World Bank, IMF and other open
  data. The model has a macro core (potential output, Okun, Phillips, Taylor
  rule, debt dynamics), budgets in GDP units, a debt brake, a real exchange
  rate with trade volumes, current account and reserves, and five-sector
  supply chains that break under sanctions and war. AI countries set their own
  budgets.
- **Unrest and rebellion.** Unrest moves through five stages: grumbling,
  protests, strikes and riots, insurgency and civil war. Harsh tax rises and
  spending cuts lead to protests and then revolt. Rebels take their share of
  the army, locals join them, and the region is fought over town by town, on
  the map and in squad battles. Fixing what drove people to it drains their
  support. If they take every town the region can secede.
- **Diplomacy.** Stances, relations, alliances, sanctions, aid, war and peace.
  Countries with a reason come to you with offers of their own: an alliance, a
  trade agreement, goods one of you is short of, or peace.
  Right-click any country you do not control for every option toward it, each
  with what it will do or why it is closed right now.
- **Peace settlements.** Captured land is occupied until a peace settles it:
  pick region by region what changes hands, and the rest goes back.
- **A market.** Buy and sell food, energy and materials, weapons and vehicles,
  licences to build a design, trainers, and whole companies for hire. Who deals
  with you and at what price depends on your relations, and a seller you fall
  out with stops sending spare parts. AI countries trade on the same rules.
- **Ships.** Companies cross water on ships, each with room for so many units:
  transport boats, landing craft, landing ships and assault ships, with patrol
  boats, frigates and destroyers to guard them. Order a company to a place no
  road leads to and it marches to port, sails, lands and marches on, so island
  countries can move between their islands and invade others. Fleets fight when
  they meet, and sunk transports take their men with them. AI countries cross
  the sea to reach an enemy too.
- **Missiles you can fire.** Spare Smart missiles and Guided rockets are launched
  in a war: right-click a state the enemy holds. Smart missiles hit its troops,
  rockets reach further and wreck the state itself.
- **Trade between countries.** Trade agreements pay both treasuries and warm
  relations every day; one-off government deals sell or buy food, energy and
  materials and add goodwill. Money that crosses a border keeps its dollar value.
- **War room.** Companies of rifle, mechanized, tank, recon, artillery and
  anti-tank platoons. Raise and buy them, order them to march along the region
  graph, and capture regions and resource sites (oil, gas, minerals, farmland,
  timber, and tourism where there is nothing better). When hostile companies meet, you choose Fight or Auto-resolve.
- **Companies worth keeping.** Each one is Militia, Regular, Veteran or Elite.
  Schools and trust decide how good recruits are; the top tiers are earned in
  battle. Favor one at the others' expense, and give it cheap, standard or
  modern equipment. One that is wiped out is gone for good.
- **Design your own vehicles.** Share points between firepower, armor and speed.
  Research opens modern and next-generation designs, which your factories then
  build for your companies.
- **Region view.** Zoom all the way in (or click a company) to fly down over
  one region: a sector map that follows real state borders, with rivers,
  towns, roads, coasts, fields and mountains in every biome, and companies
  placed in their sectors.
- **Tactical battles.** An isometric turn-based squad battle.
  There is no grid: each unit walks anywhere within its reach, shown as an
  outline on the ground, and takes cover behind what is really there. Line of
  sight, action points, reaction fire, and maps for urban, desert, forest, plains, mountain, industrial, jungle, arctic and coast
  ground. Results feed back into the strategic map. Press `V` at any time to
  drop into the region in view.
- **Save and load.** One save slot (`gsg_save.txt`). The simulation is
  deterministic, so the same choices from the same save give the same result.

Units and props in battle are models built in code (soldiers, a BMP-2, BTR-60,
T-72 and gun trucks); there are no imported assets.

## Status

The plan has nine phases. Each one ends with something you can run.

| Phase | What it covers | Status |
|---|---|---|
| 0 | Foundation: repo, build, window, DirectX 12, day ticks, deterministic RNG, save and load, CI | Done |
| 1 | World data and the globe: 195 countries, their regions, sourced statistics, the 3D globe | Done |
| 2 | First playable slice: pick a country, panels and graphs, levers, unrest to secession, save and reload | Done |
| 3 | Deeper country: debt, rates, supply chains, laws, cause-chain views | Partly built. Laws exist as a mechanism but are not in play yet. Labour and wages (economy stage 4) and R&D capital (stage 7) are planned |
| 4 | The world acts: trade, diplomacy, sanctions, alliances, AI countries | Partly built. AI countries set budgets, make offers, start crises, spy on the player, weigh nuclear weapons and vote in the UN Security Council |
| 5 | War, strategic layer: forces, procurement, marching, capture, auto-resolve | Partly built |
| 6 | Tactical land battles wired to the strategic map | Partly built |
| 7 | Tactical air and naval | Not started |
| 8 | Content, mod tools and polish: scenarios, balance, sound, difficulty | Not started |

The economy's own stage plan, and which stage each pull request delivered, is
in [`docs/ECONOMY_PLAN.md`](docs/ECONOMY_PLAN.md). Decisions that change what
the simulation or its tests judge are in [`DECISIONS.md`](DECISIONS.md) and
[`docs/decisions/`](docs/decisions/).

The globe and region view draw on the GPU with DirectX 12. The tactical
battle is still drawn by a software rasterizer on the CPU.

## Controls

On the map:

| Key | Action |
|---|---|
| Drag / wheel / click | Rotate, zoom, select |
| Right-click | Send the selected company or fleet to a region, by sea where no road leads; with no company selected, open the menu of a country you do not control |
| `R` or `1` | Show or hide region borders |
| `Space` | Pause or resume |
| `2` / `3` / `4` | 1, 7 or 30 days a second |
| `+` / `-` | Faster / slower |
| `M` `F` `T` `E` `W` | Company orders: move, defend, retreat, reinforce, waypoint |
| `K` | Company card: tier, record, favor, refill and equipment |
| `N` | Design a tank, carrier, artillery piece or scout car |
| `C` / `G` | Raise a company / resource sites |
| `L` | Build ships |
| `D` | Show or hide the policy and diplomacy panels |
| `V` | Tactical view of the region in view |
| `H` | Show or hide the controls list (also the Help button) |
| `S` | Save |
| `Esc` | Back one step: close a card, return to the map, leave the region view, then the menu, where Continue goes back to the game |
| `X` | Quit (press twice during a game) |

In battle: wheel to zoom, drag to pan, `Q` / `E` to rotate, `Tab` for the
next soldier, `C` to centre on the squad, `Enter` to end the turn or skip
through the enemy's, `Esc` to pause. Orders: `M` move, `F` shoot, `P` pin
down, `W` watch, `G` grenade, `H` heal, `R` reload.

## Build and run

### Requirements

- CMake 3.20 or newer
- A C++20 compiler
  - **Windows:** Visual Studio Community 2026 (MSVC, CMake generator
    `Visual Studio 18 2026`) for the game window
  - **Linux:** g++ 10+ or clang++ 12+ for the simulation, the libraries and
    the tests (there is no Linux game window; it needs DirectX 12)

### Play on Windows

From a Developer PowerShell for VS 2026, in the repo root:

```powershell
cmake -S src/platform -B build/platform -G "Visual Studio 18 2026" -A x64
cmake --build build/platform --config Release --parallel
.\build\platform\Release\gsg_blank.exe
```

The executable reads `data/` from the folder it was built from, so keep the
repo where it is. The save file `gsg_save.txt` is written to the folder you
start the game from. Without a DirectX 12 graphics card the game falls back
to the WARP software adapter.

### Simulation and tests

The root project builds the simulation (`gsg::sim`), the data loader
(`gsg::data`), the headless runner and the tests.

Windows:

```powershell
cmake -S . -B build -G "Visual Studio 18 2026" -A x64 -DGSG_BUILD_TESTS=ON
cmake --build build --config Release --parallel
ctest --test-dir build --output-on-failure -C Release
```

Linux:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=g++ -DGSG_BUILD_TESTS=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

`ctest` runs the simulation tests (`gsg_tests`), the data loader tests, the
statistics pipeline check and the roster validator.

Each library under `src/` (`text`, `ui`, `draw`, `globe`, `borders`,
`tactical`, `terrain`, `tacmap`, `warroom`, `data`) also builds and tests on
its own:

```bash
cmake -S src/tactical -B build/tactical -DCMAKE_BUILD_TYPE=Release
cmake --build build/tactical --parallel
ctest --test-dir build/tactical --output-on-failure
```

| CMake option | Default | Meaning |
|---|---|---|
| `GSG_BUILD_TESTS` | `ON` | Register the tests with CTest |
| `GSG_BUILD_DATA` | `ON` | Build `gsg_data` (required) |
| `GSG_BUILD_APP` | `ON` | Build `gsg_headless` |

### Headless runner

`gsg_headless` loads the world and runs days with no window. It is how the
economy is checked without a GPU.

```bash
./build/src/app/gsg_headless --days 30 --seed 1
./build/src/app/gsg_headless --days 365 --report USA
./build/src/app/gsg_headless --player FRA --tax FRA 0.6 --days 90 --summary
./build/src/app/gsg_headless --forces --days 30
./build/src/app/gsg_headless --days 10 --save save.txt
./build/src/app/gsg_headless --load save.txt --days 10
```

On Windows the runner is `build\src\app\Release\gsg_headless.exe`. Run it with
`--help` for every option: each policy lever, stances, aid, sanctions, war and
peace, the player country, `--world DIR` for another data pack, and
`--forces` to give every country its starting companies.

## Project layout

| Path | Contents |
|---|---|
| `src/platform/` | Win32 window and the game executable `gsg_blank`, plus `gsg_globe_snapshot` (renders the globe to images on the WARP adapter for review) |
| `src/render/` | DirectX 12 renderer for the globe, terrain, borders and space backdrop |
| `src/globe/` | Globe mesh, camera, picking and border overlays |
| `src/terrain/` | Terrain packs, sector maps for any region, admin outlines and map features |
| `src/sim/` | The simulation: clock, RNG, world state, economy, unrest, diplomacy, forces, laws, save and load |
| `src/data/` | Loader for the `.gsd` world files |
| `src/app/` | `gsg_headless`, the command-line runner |
| `src/warroom/` | Strategic military layer: companies, orders and engagements on the map |
| `src/tacmap/` | Vector drawing for military map icons, badges and panels |
| `src/tactical/` | Battle rules, map generation, AI, procedural models and the battle screen |
| `src/ui/`, `src/text/`, `src/draw/` | In-house UI, text (bitmap and TrueType) and CPU painting |
| `src/borders/` | Loader for the country and region border packs |
| `data/world/roster/` | The default world: 195 countries and 3,360 regions, with sources |
| `data/world/statistics/` | Sourced national indicators with provenance |
| `data/world/example/` | A small placeholder world for tests |
| `data/borders/` | geoBoundaries and Natural Earth border packs |
| `data/terrain/` | World colour and elevation, imagery theaters, map features |
| `data/fonts/` | Inter and a Tabler Icons subset, with licences |
| `tests/` | Simulation tests and the balance diagnostic |
| `docs/` | Game design (`DESIGN.md`), economy plan and decision records |

## CI

GitHub Actions builds and tests on every pull request and on pushes to `main`
and `integration/playable-build`:

- **CI**: the root project and every standalone library on Linux (g++), and
  the root project on Windows (MSVC 2026), plus a headless smoke run.
- **Windows platform + CPU libs**: builds `gsg_blank.exe`, tests the libraries
  with MSVC, and renders globe snapshots on WARP (uploaded as the
  `globe-snapshots` artifact).

## Data and licences

Every statistic in `data/world/` names its source, licence and retrieval date
in that folder's `SOURCES.md`, which also lists the fields that stay at model
defaults because no open source exists. Borders are from geoBoundaries
(gbOpen) and Natural Earth. Terrain is from Natural Earth, Copernicus
Sentinel-2 and AWS Terrain Tiles. The `ATTRIBUTION.md` files under `data/`
give the full credits. Fonts are Inter (OFL) and Tabler Icons (MIT).
