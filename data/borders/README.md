# Border dataset (`data/borders`)

Compact full-resolution political boundaries for early game use, derived from
**geoBoundaries gbOpen** single-country GeoJSON (not CGAZ composites, not
Natural Earth, not GADM).

## Release used

| Field | Value |
| --- | --- |
| Product | geoBoundaries **gbOpen** |
| Catalog | `https://www.geoboundaries.org/api/current/gbOpen/ALL/ADM0/` and `.../ADM1/` |
| Snapshot id | `1c423398df24ddf6e730b116567d2181c9782778d0459c3f3b76ca2f9f12b6bc` |
| Source files | Full-resolution `gjDownloadURL` only (never `simplifiedGeometryGeoJSON`) |

## What is stored in the repo

Raw GeoJSON is **not** committed (several GB). The repo keeps:

- `manifest.gsgbm` / `manifest.json` — pack index and conversion metadata
- `packs/borders_XXX.gsgb` — compact binary geometry packs (split for GitHub file limits)
- `ATTRIBUTION.md` — per-source ISO, level, source name, license, download URL
- `ENTITIES.md` — territories / extras beyond UN member states
- `FORMAT.md` — binary layout
- `tools/download_and_convert.py` — reproducible download + convert pipeline

### Compact form details (kept)

- **Topology:** every ring/vertex from the full-resolution GeoJSON (no
  Douglas–Peucker or other simplification).
- **Coordinates:** WGS84 lon/lat stored as `int32` degrees × `1e7`
  (~1.1 cm), delta + zigzag + varint encoded per ring. Source GeoJSON values
  are typically float64 serialization noise around ~1e-15; quantizing to 1e-7
  preserves mapping-grade precision.
- **Attributes:** ISO-3166-1 alpha-3, country name, ADM0 rings, ADM1 region id
  (`shapeID`), region name (`shapeName`), region rings.
- **Coverage:** all valid ADM0 catalog entities; ADM1 where the catalog
  provides a layer. Invalid/empty geometries would be skipped (none in this
  build).

## Counts (this build)

See `manifest.json` for authoritative numbers. At conversion time:

- ADM0 entities: **233**
- ADM1 regions kept: **3243** (198 countries have an ADM1 layer in the catalog;
  feature counts can be slightly below catalog `admUnitCount` when a feature
  has no usable ring)
- Pack files: **9** under `packs/`
- Total stored pack size: about **322 MiB** (under GitHub’s 100 MiB/file limit)

## ADM1 overrides

`packs/adm1_overrides.gsgb` (3.6 MB) replaces the ADM1 layer of nine countries.

Italy, Greece, Azerbaijan, Palestine, and São Tomé and Príncipe use gbOpen
**ADM2**, because their gbOpen ADM1 is a statistical grouping and ADM2 is the
real first-level division: Italy's 20 regions (not 5 NUTS-1 areas), Greece's 13
regions and Mount Athos (not 8 pre-2011 groupings), Azerbaijan's 79 districts and
cities (not 2 parts), Palestine's 16 governorates, and São Tomé and Príncipe's 6
districts and Príncipe.

Ethiopia, North Macedonia, Myanmar, and Nicaragua use gbOpen ADM1. In the snapshot above those countries'
first-level units came through merged under one label (Ethiopia's "Oromia"
covered Afar, SNNPR, Gambela, and more; North Macedonia had 2 of 8 regions;
Myanmar was missing Chin and Kayah; Nicaragua had 12 of 17). The current gbOpen
release of the same build (buildDate Dec 12, 2023) has one feature per unit.
`tools/build_adm1_overrides.py` converts those files with the same encoder and
registers the pack with an `override` line, so the large packs are not
rewritten. Sources and licenses are under `adm1_overrides` in `manifest.json`
and in `ATTRIBUTION.md`.

Natural Earth 10m admin-1 (public domain) replaces the ADM1 layer of Hungary, Kyrgyzstan,
Niger, and Oman in `packs/ne_adm1_overrides.gsgb`. These four had gbOpen layers that
were missing real first-level units (Budapest, Bishkek, Niamey) or used an older level
(Oman's governorates). Built by `tools/build_ne_adm1_overrides.py`. Sources and
licenses are under `ne_adm1_overrides` in `manifest.json` and in `ATTRIBUTION.md`.

ADM1 regions after both overrides: **3409**.

## Rebuild

```bash
# Requires network. Optional: pip install orjson  (faster JSON)
python3 data/borders/tools/download_and_convert.py \
  --raw-dir /tmp/gb_raw \
  --meta-dir /tmp/gb_meta \
  --out-dir data/borders \
  --download-workers 12 \
  --convert-workers 8
```

Use `--only-convert` if GeoJSON is already under `--raw-dir`.

## Loader

C++20 stdlib loader: `src/borders/` (`gsg::borders::load_manifest`).
A country may span multiple pack records; the loader merges by ISO.
