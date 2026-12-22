# World content data layer

Data-driven countries and regions for the geopolitical strategy game.
Tactical combat is out of scope here.

## Format (`.gsd`)

Plain UTF-8 text. `#` starts a comment. Blank lines are ignored. Records are
blocks:

```text
[country]
id = usa
name = United States of America
iso2 = US
capital_region = usa_dc

[region]
id = usa_dc
country = usa
name = Capital District
unrest = 0.10
```

| Block | Required fields | Notes |
|-------|-----------------|-------|
| `country` | `id`, `name`, `iso2`, `capital_region` | `iso2` is two letters (identifier). `capital_region` must be a region id owned by this country. Optional `debt` (≥ 0) → `0`. Optional `corruption` in `[0, 1]` → `0.3`. Optional `approval` in `[0, 1]` → `0.5`. Optional `inflation` in `[-0.05, 1]` → `0.02`. Optional `interest_rate` in `[0, 1]` → `0.04`. Optional `tax_revenue_share` in `[0, 1]` is central-government tax revenue / GDP. It is not the live `tax_rate` (that stays `0.5`). Optional `government` is `presidential_republic`, `parliamentary_republic`, `constitutional_monarchy`, `absolute_monarchy`, or `one_party_state`. Optional `regime` is `democracy`, `hybrid`, or `autocracy`; it overrides the regime the government type implies (republics are democracies, absolute monarchies and one-party states autocracies). Optional `leader` is a non-empty name and office. Optional `active_personnel` (≥ 0) and `military_gdp_share` in `[0, 1]` are data only. They do not change the live army or the military-spending slider. |
| `region` | `id`, `country`, `name`, `unrest` | `unrest` in `[0, 1]`. Optional `population` (≥ 0) → `1_000_000`. Optional `infrastructure` / `unemployment` / `education` / `healthcare` / `crime` in `[0, 1]` → `0.5` / `0.05` / `0.4` / `0.4` / `0.3`. Optional `food` / `energy` / `materials` / `gdp` (≥ 0) → `100` / `100` / `100` / `1000`. |

Ids use letters, digits, `_`, and `-`. Duplicate ids and unknown references are
errors. The loader reports `file:line: message`.

Keep countries in one file and regions in another (see `data/world/roster/` and
`data/world/example/`). No JSON/YAML library: this format is intentionally
hand-editable.

### World packs

| Pack | Role |
|------|------|
| `data/world/roster/` | Default headless world: **195** real countries and **3,360** regions. Sources, licenses, and the fields left at defaults are in that pack’s `SOURCES.md`. |
| `data/world/example/` | Small placeholder pack kept for tests and `--world`. |

### Sample data policy

Country **identifiers** in the roster are real (UN membership + ISO 3166 codes).
The roster now also stores open-data population, a GDP-per-capita index,
unemployment, healthcare, corruption, debt, inflation, tax revenue share,
government type, the head of state or government, active personnel, and
military spending as a share of GDP, and groups geoBoundaries ADM1 units into
sim regions. Fields with no usable open source are left absent so the
simulation default applies. Do not invent approval figures. Debt is the
published debt-to-GDP ratio times game GDP, not a raw dollar stock.
`tax_revenue_share` does not replace `tax_rate`. `military_gdp_share` does
not replace the military-spending slider, and `active_personnel` does not
replace army strength.
`data/world/example/` stays placeholder-only.

## Loader

| Piece | Path |
|-------|------|
| Structs | `include/gsg/data/types.hpp` |
| Errors | `include/gsg/data/load_error.hpp` |
| API | `include/gsg/data/loader.hpp` — `load_world(countries_path, regions_path)` |
| Impl | `src/loader.cpp` |

C++20, standard library only. No rendering dependency.

`LoadResult::ok()` is true when parsing and cross-checks succeed. On failure,
`errors` lists every problem with file and line; `world` is empty.

## First playable slice (fields later)

Documented for the sim team; **not** implemented as systems here:

- **Population** — national and/or regional headcount once a licensed source is chosen
- **Economy** — national strength / output seed for budget
- **Budget** — treasury and spending hooks
- **Approval** — national approval rating
- **Regional mood** — extends `unrest` into a fuller regional mood model

Optional keys for those may be added to `.gsd` later without changing the block
layout.

## Standalone build (this folder)

Requires a C++20 toolchain. If the default `c++` cannot link `libstdc++`,
pass a working compiler explicitly (for example `g++`):

```bash
cmake -S src/data -B build/data -DCMAKE_CXX_COMPILER=g++
cmake --build build/data
ctest --test-dir build/data --output-on-failure
```

## Root CMake integration

The repo root `CMakeLists.txt` calls `add_subdirectory(src/data)` when
`GSG_BUILD_DATA=ON` (default). That builds `gsg::data`, registers
`gsg_data_loader` with the root CTest run, and lets `gsg_headless` link the
loader. Standalone configure (`cmake -S src/data ...`) still works as above.

Keep `data/world/example/` as placeholder-only. Point the game at licensed
content packs later; do not fold real figures into `example/`.
