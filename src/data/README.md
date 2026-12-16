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
| `country` | `id`, `name`, `iso2`, `capital_region` | `iso2` is two letters (identifier). `capital_region` must be a region id owned by this country. |
| `region` | `id`, `country`, `name`, `unrest` | `unrest` is a float in `[0, 1]`. Regions are the unit of unrest. |

Ids use letters, digits, `_`, and `-`. Duplicate ids and unknown references are
errors. The loader reports `file:line: message`.

Keep countries in one file and regions in another (see `data/world/example/`).
No JSON/YAML library: this format is intentionally hand-editable.

### Sample data policy

`data/world/example/` is **placeholder / example data**, not real statistics.
Real country names and ISO-style codes appear only as identifiers. Numbers such
as `unrest` are fake. Do not import population, GDP, military, or boundary
datasets until licenses are checked (Natural Earth boundaries are a public-domain
candidate but are not included here).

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

## Adding to the root CMake project later

When the parallel build-system work lands, wire this in without rewriting the
loader:

1. From the root `CMakeLists.txt`: `add_subdirectory(src/data)`  
   (or extract the `gsg_data` library target if root tests are organized differently).
2. Link game/sim targets with `gsg::data` (or `gsg_data`).
3. Ensure `data/world/` is available at runtime (copy/install next to the binary).
4. Point the game at real content paths once datasets are licensed; keep
   `example/` for loader tests.

Do not fold real figures into `example/` — keep placeholders separate from
production world packs.
