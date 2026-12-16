# World roster (`data/world/roster/`)

Real-country identifiers for the simulation’s starting map: **193 UN Member
States** plus **2 UN non-member observer States** (**195** total).

## Contents

| File | Contents |
|------|----------|
| `countries.gsd` | One `[country]` per roster entry: `id` = ISO 3166-1 **alpha-3**, `iso2` = alpha-2, English short `name`, `capital_region` |
| `regions.gsd` | One placeholder `[region]` per country (`{ISO3}_main`), owned by that country, named after it |

## Sources

- **Membership set (193 + 2):** [United Nations — Member States](https://www.un.org/en/about-us/member-states) and [Non-Member States](https://www.un.org/en/about-us/non-member-states) (Holy See; State of Palestine). Retrieved for this pack on 2026-12-16.
- **ISO 3166-1 alpha-2 / alpha-3 codes:** [ISO 3166 Countries with Regional Codes](https://github.com/lukes/ISO-3166-Countries-with-Regional-Codes) (`all/all.csv`), derived from the ISO 3166 country codes.
- **English short names:** primarily the UN Member States listing wording; a few display forms are normalized (e.g. Bahamas, China, Gambia, Nauru for UN “Naoero”, Netherlands) while keeping ISO codes unchanged.

## Placeholders (not real statistics)

Do **not** treat any numeric gameplay fields as real data. This pack does **not**
encode real population, GDP, production, military strength, unemployment rates,
or infrastructure. The simulation applies its existing PLACEHOLDER defaults
(and the tiny seeded `unrest` values in `regions.gsd` are fake mood seeds only).

First-level administrative regions from licensed border data will replace the
one-region-per-country stubs later. Until then, each country has a single
`{ISO3}_main` region.
