# World roster (`data/world/roster/`)

Real-country starting map: **193 UN Member States** plus **2 UN non-member
observer States** (**195** total), split into **3194** sim regions, one per geoBoundaries ADM1 unit (the Holy See has one placeholder region because it has no ADM1 layer).

## Contents

| File | Contents |
|------|----------|
| `countries.gsd` | One `[country]` per roster entry. `id` is ISO 3166-1 alpha-3, `iso2` is alpha-2, `capital_region` is a region in `regions.gsd`. `corruption`, `debt`, `inflation`, `tax_revenue_share`, `government`, `leader`, `active_personnel`, and `military_gdp_share` are set for every country. |
| `regions.gsd` | Sim regions grouped from geoBoundaries ADM1 units. `population`, `gdp`, `unemployment`, and `healthcare` are set where a source exists. `unrest` is 0.10 on every region and is not a statistic. |
| `SOURCES.md` | Each dataset, its license, the retrieval date (2026-12-16), the grouping rule, and the fields that were not imported. |
| `observed/` | National figures before the game-unit conversion, ADM1 membership, and the list of gaps. |
| `tools/build_roster.py` | Regenerates this pack from a local cache and `data/borders/`. It does not download. |
| `tools/split_to_adm1.py` | Turns the grouped pack into one region per ADM1 unit from the committed files (rules in `SOURCES.md`, "One region per ADM1 unit"). |
| `tools/validate_roster.py` | Checks ids, ADM1 membership, population totals, ranges, and missing-data markers. Runs in ctest as `gsg_roster_validate`. `--borders` and `--iso` add slower cross-checks. |
| `AUDIT.md` | Latest audit result and the ADM1 layers that do not match real first-level divisions. |

`data/world/example/` is still a placeholder pack for tests. Do not treat it as this roster.

## What is real, and what is still the simulation default

Real, or a documented conversion of a real series: population, GDP (as a
per-capita index, not raw dollars), unemployment, healthcare, corruption,
government debt (as debt/GDP times game GDP), inflation, central-government
tax revenue as a share of GDP, government type, the head of state or
government, active military personnel, and military spending as a share of
GDP. See `SOURCES.md` for the formula, the median fallback, and the one
inflation value that is clamped.

Not imported, because no usable open license or no open global series exists:
interest rate, approval, infrastructure, education, crime, and food / energy /
materials stocks. Those keys are absent and the simulation defaults apply.
`active_personnel` seeds army strength at 10,000 people per point.
`military_gdp_share` seeds the military slider (0.02 of GDP is 0.25).
A country file that omits either field keeps army 10 and slider 0.25.
`tax_revenue_share` does not change the tax-rate slider (it stays 0.5).
Do not invent a number for the omitted fields.

## Grouping

Every country is grouped. Small countries (under 25,000 km²) have 1–3
regions. Larger countries scale with land area and ADM1 count, up to 12.
Each unit joins the nearest populous seed, so a group stays a clump.
Membership is
`observed/region_members.csv`. The full rule is in `SOURCES.md`.

## Saves

Save files are `GSGSAVE` v41 (`readiness`). v2–v40 still load; a v40 save
has no readiness and comes back at 0.25. A save stores the world it started
from.
