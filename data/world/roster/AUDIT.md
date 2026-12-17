# Roster and region audit (2026-12-17)

Checked `integration/playable-build` @ `f491736`. Re-run the checks with:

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
| Countries left out | The 54 ISO 3166-1 entries not in the roster are all non-UN territories or areas (Taiwan, Hong Kong, Macao, Western Sahara, Puerto Rico, Greenland, and other dependencies). Kosovo has no ISO code and is not in the roster. |
| Every country has at least one region; capital region belongs to the country | Pass |
| Region ids `{ISO3}_slug`, unique, known country | Pass, 1,121 regions |
| ADM1 → sim region mapping (the globe pick chain) | Pass. 3,194 geoBoundaries ADM1 units, each in exactly one sim region of its own country. Every ADM1 unit of a roster country in `data/borders` is mapped. |
| Regional population sums to the World Bank national total | Pass, all 194 countries with a total (Holy See has none) |
| Missing-data markers | Pass. Every field listed in `observed/gaps.json` is omitted, and every omitted field is listed. Nothing is filled in silently. |
| Numeric fields finite and inside loader ranges | Pass |

## How regions relate to real first-level regions

Sim regions are **groups** of real ADM1 units (1 to 12 per country), not the
ADM1 units themselves. The 3,194 units are kept as members in
`observed/region_members.csv`. Only the Holy See has a single placeholder region
(`VAT_main`), because geoBoundaries has no ADM1 layer for it. Monaco has one
region because its ADM1 layer is one unit.

## ADM1 layers that need a closer look

`--iso` compares each geoBoundaries gbOpen ADM1 layer with the ISO 3166-2
top-level list. Many differences are expected (ISO lists a different level, for
example Ireland's 4 provinces against 26 counties, or Indonesia's 7 geographical
units against 34 provinces). These do not match the real first-level divisions
and should get a replacement layer:

| Country | gbOpen ADM1 | Real first level | Problem |
|---|---|---|---|
| Italy | 5 (Nord-Ovest, Nord-Est, Centro, Sud, Isole) | 20 regions | NUTS-1 statistical macro-regions, not regions |
| Azerbaijan | 2 (Contiguous Azerbaijan, Nakhchivan) | ~66 districts, 11 cities, Nakhchivan | Not an administrative level |
| North Macedonia | 2 (East, Northeast) | 8 statistical regions / 80 municipalities | Covers about a third of the country's area |
| Slovenia | 2 (Vzhodna, Zahodna) | 12 statistical regions / 212 municipalities | NUTS-2 cohesion regions |
| Ethiopia | 6 | 12 regional states, 2 chartered cities | Missing Afar, Gambela, Harari, SNNP, Sidama, South West, Dire Dawa (merged into neighbours) |
| Myanmar | 12 | 7 states, 7 regions, Naypyidaw | Chin, Kayah and Naypyidaw are missing; names misspelled (Saigang, Tanitharyi) |
| Greece | 8 | 13 regions + Mount Athos | Pre-2011 groupings |
| Niger | 6 (Tahoua/Agadez, Zinder/Diffa merged) | 7 regions + Niamey | Merged units |
| Kazakhstan | 16 | 17 regions, 3 cities (2022 reform) | Out of date (Abai, Jetisu, Ulytau missing; Shymkent) |
| Algeria | 48 | 58 provinces (2019 reform) | Out of date |
| Mali | 9 | 10 regions + Bamako (2016+) | Out of date |
| Oman | 7 | 11 governorates | Out of date |
| Kyrgyzstan | 7 | 7 regions + Bishkek, Osh city | Cities missing |
| Palestine | 2 (West Bank, Gaza) | 16 governorates | Coarser level |
| São Tomé and Príncipe | 2 | 6 districts + Príncipe | Coarser level |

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
governorates), São Tomé and Príncipe (7). Each new unit sits in the old sim
group that contains it, so sim regions and populations are unchanged; group
names such as Italy's "Centro" and "West Bank" are kept.

Still open: Slovenia (gbOpen has 2 cohesion regions or 213 municipalities, not
the 12 statistical regions), Algeria (48 provinces, pre-2019), Kazakhstan (pre-2022),
Kyrgyzstan, Mali, Oman, Niger (older or merged layers). No open replacement was
found in gbOpen for these.

Not fixable from gbOpen: Hungary has no Budapest unit and Turkmenistan has no
Ashgabat unit in the source layer (the metadata counts one more unit than the
file holds).

Other spot findings: Afghanistan's "Ghanzi" is Ghazni (spelling in the source).
geoBoundaries ADM1 for Russia covers about 64% of the ADM0 area by this
equal-area estimate; that may be a dateline artifact of the estimate and needs a
closer look before any change.

## Licenses

Unchanged and recorded in `SOURCES.md` and `data/borders/ATTRIBUTION.md`. The
validator reads only repository files. `--iso` uses pycountry (LGPL-2.1, data
from Debian iso-codes) at check time and copies nothing into the repo.
