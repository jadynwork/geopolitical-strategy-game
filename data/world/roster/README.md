# World roster (`data/world/roster/`)

Real-country starting map: **193 UN Member States** plus **2 UN non-member
observer States** (**195** total), split into **1121** sim regions.

## Contents

| File | Contents |
|------|----------|
| `countries.gsd` | One `[country]` per roster entry. `id` is ISO 3166-1 alpha-3, `iso2` is alpha-2, `capital_region` is a region in `regions.gsd`. `corruption` is set where a CPI 2025 score exists. |
| `regions.gsd` | Sim regions grouped from geoBoundaries ADM1 units. `population`, `gdp`, `unemployment`, and `healthcare` are set where a source exists. `unrest` is 0.10 on every region and is not a statistic. |
| `SOURCES.md` | Each dataset, its license, the retrieval date (2026-12-16), the grouping rule, and the fields that were not imported. |
| `observed/` | National figures before the game-unit conversion, ADM1 membership, and the list of gaps. |
| `tools/build_roster.py` | Regenerates this pack from a local cache and `data/borders/`. It does not download. |

`data/world/example/` is still a placeholder pack for tests. Do not treat it as this roster.

## What is real, and what is still the simulation default

Real, or a documented conversion of a real series: population, GDP (as a
per-capita index, not raw dollars), unemployment, healthcare, and corruption.
See `SOURCES.md` for the formula and the countries that lack a value.

Not imported, because no usable open license or no open global series exists:
army strength, debt, inflation, interest rate, approval, infrastructure,
education, crime, and food / energy / materials stocks. Those keys are absent
and the simulation defaults apply. Army strength stays 10. Do not invent a
number for them.

## Grouping

Every country is grouped. Small countries (under 25,000 km²) have 1–3
regions. Larger countries scale with land area and ADM1 count, up to 12.
Each unit joins the nearest populous seed, so a group stays a clump.
Membership is
`observed/region_members.csv`. The full rule is in `SOURCES.md`.

## Saves

Save files stay `GSGSAVE` v40. A save stores the world it started from, so
this roster does not require a version bump and older saves still load.
