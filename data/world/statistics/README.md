# National statistics (`data/world/statistics/`)

Sourced national indicators for the 195 roster countries
(`data/world/roster/countries.gsd`), with the provenance of every value.
Nothing here is invented: a value is either published by the named provider
or the row says it is missing.

This pack is reference data for the simulation and for the roster build.
The game and `gsg_headless` read `indicators.csv` at start: it seeds the
external sector (economy stage 5) and the sector accounts (stage 6a), and the
country overview shows its figures with their sourced or estimated tag. A
missing file leaves those parts off rather than stopping the game. The
economy model (and the roster build) should take numbers from here rather
than from new hand-typed constants.

## Files

| File | Contents |
|------|----------|
| `sources.json` | The catalog: every indicator, its provider, source code, unit, allowed range, and license. The only place a new series is added. |
| `indicators.csv` | One row per (country, indicator). Generated. |
| `provenance.json` | Per indicator: the exact URL, SHA-256 of the downloaded response, retrieval time, license, citation, provider metadata, and sourced / estimated / missing counts. Generated. |
| `tools/fetch_stats.py` | Downloads every catalog URL into a cache folder and writes `manifest.json` (URL, SHA-256, bytes, UTC time). The cache is not committed. |
| `tools/build_stats.py` | Cache to `indicators.csv` and `provenance.json`. Refuses a cache whose files do not match its manifest. No network. |
| `tools/validate_stats.py` | Checks `indicators.csv` against the catalog and the roster. Exit 1 on any error. |
| `tools/roster_audit.py` | Compares the roster's seeded debt, inflation, tax, and military share with this pack and writes `roster_audit.csv`: which roster values are medians standing in for data, which medians now have a sourced value, and which differ. A report, not a gate. |
| `tools/test_stats.py` | Fixture tests for all three tools, plus validation of the committed CSV. Registered in CTest as `statistics_pipeline`. |

## `indicators.csv`

| Column | Meaning |
|--------|---------|
| `iso3` | ISO 3166-1 alpha-3, the roster `id`. IMF `WBG` is stored as `PSE`. |
| `indicator` | Catalog id, e.g. `gov_gross_debt_pct_gdp`. |
| `value` | The published number, unchanged (no unit conversion, no clamping). Empty when missing. |
| `unit` | As published, e.g. `percent of GDP`, `current US$`, `billion current US$`. |
| `year` | Year of the observation. Empty when missing. |
| `status` | `sourced`, `estimated`, or `missing` (below). |
| `provider`, `source_code` | Catalog provider id and the provider's own series code. |
| `license` | License id from `sources.json`. |
| `retrieved` | Date the response was downloaded (UTC). |
| `note` | Why a row is `estimated` or `missing`. Empty for `sourced`. |

### Status

* **sourced**: the newest observation in the window (2018–2026). For the IMF
  WEO, the newest year *before* the retrieval year, because the current and
  later years in the WEO are projections.
* **estimated**: the provider published a number, but it is an estimate or a
  projection: an IMF value whose only in-window year is the retrieval year or
  later, or a World Bank value whose observation status flag is `E` or `F`.
  The note says which.
* **missing**: no finite observation in the window. `value` and `year` are
  empty. The note says whether the provider has an older value (with its
  year) or none at all. Missing values are never filled with a median, an
  older year, or another provider's number. A consumer that needs a number
  must make that choice itself and document it.
  A published value outside the catalog's plausible range (for example a
  negative debt ratio, or a tax take of 61,000 % of GDP) is also stored as
  missing. It is not rescaled or corrected; the note keeps the raw number
  and its year, starting with `rejected:`.

Where two providers publish the same quantity (population, GDP, growth,
unemployment, inflation, debt), both are kept as separate indicators
(`_imf` suffix). The validator warns when they disagree by more than a
tolerance; it does not pick one.

## Validation

`validate_stats.py` fails on: a header change, a country not in the roster
or a roster country with no row, a duplicate or absent (country, indicator)
pair, a unit / provider / code / license that disagrees with the catalog, an
unknown status or license, a sourced or estimated value that is empty,
non-numeric, NaN or infinite (the same rule as the `.gsd` loader), out of the
catalog range or out of the year window, an estimated or missing row without
a note, and a missing row with a value or year.

It warns (exit 0, or 1 with `--strict`) when World Bank and IMF disagree on
population (>10 %), GDP (>20 %), or unemployment (>5 points), and when GDP
per capita × population is more than 10 % away from GDP.

## Rebuild

```sh
python data/world/statistics/tools/fetch_stats.py --out <cache>
python data/world/statistics/tools/build_stats.py --cache <cache>
python data/world/statistics/tools/validate_stats.py
python -m unittest discover -s data/world/statistics/tools -p "test_*.py"
```

`fetch_stats.py --list-urls` prints every URL without downloading.
Python 3.9+ standard library only.

Licenses, citations, and what each series is and is not are in `SOURCES.md`.
