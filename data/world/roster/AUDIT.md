# Roster and region audit (2026-12-17)

Checked on `feature/adm1-natural-earth` (from `integration/playable-build` @ 3878845).
Re-run the checks with:

```bash
python3 data/world/roster/tools/validate_roster.py              # fast, also runs in ctest as gsg_roster_validate
python3 data/world/roster/tools/validate_roster.py --borders    # + data/borders packs (~2 min)
python3 data/world/roster/tools/validate_roster.py --iso        # + ISO 3166 (pip install pycountry)
```

## Result

| Check | Result |
|---|---|
| 195 countries, unique ISO 3166-1 alpha-3 ids | Pass |
| alpha-2 codes match ISO 3166-1 (pycountry 26.2.16) | Pass, 195 of 195 |
| Countries left out | The 54 ISO 3166-1 entries not in the roster are all non-UN territories or areas (Taiwan, Hong Kong, Macao, Western Sahara, Puerto Rico, Greenland, Niue, and other dependencies). Kosovo has no ISO code and is not in the roster. |
| Every country has at least one region; capital region belongs to the country | Pass |
| Region ids `{ISO3}_slug`, unique, known country | Pass, 3,360 regions |
| ADM1 → sim region mapping (the globe pick chain) | Pass. Every roster ADM1 unit is one sim region of its own country: 3,360 roster units, 3,360 regions. `data/borders` holds 3,409 ADM1 units after the overrides; the other 49 belong to Taiwan (22), Niue (14), Kosovo (7) and Greenland (6), which are not roster countries. |
| Regional population sums to the World Bank national total | Pass, all 194 countries with a total (Holy See has none) |
| Missing-data markers | Pass. Every field listed in `observed/gaps.json` is omitted, and every omitted field is listed. Nothing is filled in silently. |
| Numeric fields finite and inside loader ranges | Pass |

## How regions relate to real first-level regions

Since PR 17 each sim region is one real ADM1 unit, listed in
`observed/region_members.csv`. Only the Holy See has a single placeholder region
(`VAT_main`), because geoBoundaries has no ADM1 layer for it. Monaco has one
region because its ADM1 layer is one unit.

## ADM1 layers that need a closer look

`--iso` compares each geoBoundaries gbOpen ADM1 layer with the ISO 3166-2
top-level list. Many differences are expected (ISO lists a different level, for
example Ireland's 4 provinces against 26 counties, or Indonesia's 7 geographical
units against 34 provinces). These do not match the real first-level divisions
and should get a replacement layer:

| Country | gbOpen ADM1 | Real first level | Status |
|---|---|---|---|
| Italy | 5 (Nord-Ovest, Nord-Est, Centro, Sud, Isole) | 20 regions | Fixed (ADM2, below) |
| Azerbaijan | 2 (Contiguous Azerbaijan, Nakhchivan) | ~66 districts, 11 cities, Nakhchivan | Fixed (ADM2, below) |
| North Macedonia | 2 (East, Northeast) | 8 statistical regions / 80 municipalities | Fixed (ADM1 override); GHS-POP weights not yet re-summed |
| Slovenia | 2 (Vzhodna, Zahodna) | 12 statistical regions / 212 municipalities | **Open** (see below) |
| Ethiopia | 6 | 12 regional states, 2 chartered cities | Fixed (ADM1 override) |
| Myanmar | 12 | 7 states, 7 regions, Naypyidaw | Fixed (ADM1 override) |
| Greece | 8 | 13 regions + Mount Athos | Fixed (ADM2, below) |
| Niger | 6 (Tahoua/Agadez, Zinder/Diffa merged) | 7 regions + Niamey | Fixed (Natural Earth, 8 units) |
| Kazakhstan | 16 | 17 regions, 3 cities (2022 reform) | **Open**: Natural Earth has the same 16 |
| Algeria | 48 | 58 provinces (2019 reform) | **Open**: Natural Earth has the same 48 |
| Mali | 9 | 10 regions + Bamako (2016+) | **Open**: Ménaka is missing in both layers |
| Oman | 7 | 11 governorates | Fixed (Natural Earth, 11 units) |
| Kyrgyzstan | 7 | 7 regions + Bishkek, Osh city | Fixed in part (Natural Earth, 8 units: Bishkek added). **Open**: Osh city is inside the Osh region |
| Hungary | 19 counties | 19 counties + 23 urban counties + Budapest | Fixed (Natural Earth, 43 units) |
| Palestine | 2 (West Bank, Gaza) | 16 governorates | Fixed (ADM2, below) |
| São Tomé and Príncipe | 2 | 6 districts + Príncipe | Fixed (ADM2, below) |

**Fixed (ADM1 overrides):** Ethiopia, North Macedonia, Myanmar, and Nicaragua.
Their snapshot units were merged under one label, not a source problem: the
gbOpen release of the same build has one feature per unit. `data/borders` now
has a small override pack (see `data/borders/README.md`), and
`tools/apply_adm1_overrides.py` put each new unit in the sim region whose old
shape contains it, so regional populations are unchanged. Two sim regions were
renamed because the old label was on the wrong shape: `ETH_somali` → `ETH_afar`,
`NIC_south_atlantic_autonomous_region` → `NIC_rio_san_juan`. North Macedonia's
old shapes covered only about a third of the country, so its national
population still sits in 2 sim regions until GHS-POP weights are recomputed for
the new units (their `pop_weight` is blank in `observed/region_members.csv`).

**Fixed (gbOpen ADM2 as the first level):** Italy (20 regions), Greece (13
regions + Mount Athos), Azerbaijan (79 districts and cities), Palestine (16
governorates), São Tomé and Príncipe (7). The names of the old groups (Italy's
"Centro", "West Bank") are kept on the sim regions they came from.

**Fixed (Natural Earth 10m admin-1, public domain):** Hungary (43), Niger (8),
Oman (11), Kyrgyzstan (8). The reshape (`tools/reshape_countries.py`) gives each
new unit its own region and splits the old region's population by area, so the
national total does not move. Capitals are Budapest, Niamey, Muscat, and Bishkek.
Their pop_weight is blank, because GHS-POP was not re-summed for the new shapes.
Each capital is a hole in the unit around it (for example Niamey inside Tillabéri),
so capital lookup uses even-odd containment. Natural Earth is recorded in
`SOURCES.md` and `data/borders/ATTRIBUTION.md`.

**Still open (no replacement layer found):**

* **Slovenia.** Natural Earth's Slovenia rows are municipalities. Its 12
  "Statistical Region" rows cover about 10 percent of the country, so they were
  rejected. gbOpen has 2 cohesion regions or 213 municipalities. Slovenia keeps
  the 2 gbOpen units for now.
* **Algeria** (48 provinces, pre-2019) and **Kazakhstan** (16 regions, pre-2022):
  Natural Earth has the same units as gbOpen.
* **Mali:** Ménaka is missing from both layers (9 units, not 10 regions + Bamako).
* **Kyrgyzstan:** Osh city is not a separate unit in either layer.
* **Turkmenistan:** Ashgabat is missing from gbOpen (its metadata counts one more
  unit than the file holds) and from Natural Earth.

**OpenStreetMap was not used.** The next step for the open items above was OSM
boundaries (ODbL). The environment's network proxy refuses
`overpass-api.de`, `nominatim.openstreetmap.org`, `www.openstreetmap.org`, and
`download.geofabrik.de` (HTTP 403), so no OSM data was fetched. GADM was not used
(non-commercial license).

Other spot findings: Afghanistan's "Ghanzi" is Ghazni (spelling in the source).
geoBoundaries ADM1 for Russia covers about 64% of the ADM0 area by this
equal-area estimate; that may be a dateline artifact of the estimate and needs a
closer look before any change.

## Open findings for the economy owner

* **Regional gdp is the national value on every region.** `gdp_game` in
  `observed/national_statistics.csv` is copied to each region of a country, so
  the regional sum is n times the national value. In 190 of 193 multi-region
  countries the sum is not the national figure. Example: Hungary's 19 old regions
  hold 1,804.6 each, a sum of 34,288 against a national 1,804.6.
* **Debt is multiplied by the same n.** `debt_game` is debt/GDP times the regional
  sum, so it is about n times the intended value. The Natural Earth reshape keeps
  this convention, so Hungary's `debt_game` rose from 26,984 to 61,070 with its
  43 regions. Not changed here: it affects nearly every country, so the economy
  owner should pick the fix (divide gdp by the region count, or compute debt from
  the national gdp).

## Licenses

Unchanged and recorded in `SOURCES.md` and `data/borders/ATTRIBUTION.md`. The
validator reads only repository files. `--iso` uses pycountry (LGPL-2.1, data
from Debian iso-codes) at check time and copies nothing into the repo.
