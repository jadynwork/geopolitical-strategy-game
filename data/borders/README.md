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
- `neighbors.txt` — ADM0/ADM1 land-neighbor graph (see `NEIGHBORS.md`)
- `labels.txt` — interior label points for ADM0/ADM1 (see `LABELS.md`)
- `lod1/`, `lod2/` — coarser GSGB packs (~1/4 and ~1/16 vertices; see `LOD.md`)
- `ring_caps.gsbc` (+ under `lod1/` / `lod2/`) — per-ring unit-sphere bounding
  caps for far-side culling (see `CAPS.md`); packs themselves are unchanged
- `border_segments.gsbsm` + `segment_packs/` (+ under `lod1/` / `lod2/`) —
  deduplicated country / region stroke polylines (see `SEGMENTS.md`)
- `segment_sides.gsbd` (+ under `lod1/` / `lod2/`) — left/right countries,
  regions, or ocean for each unique segment (see `SIDES.md`); geometry packs
  unchanged
- `country_segments.gsbci` (+ under `lod1/` / `lod2/`) — per-country index of
  unique ADM0 segments (see `COUNTRY_SEGMENTS.md`)
- `region_segments.gsbri` (+ under `lod1/` / `lod2/`) — per-region index of
  unique ADM1 segments (see `REGION_SEGMENTS.md`)
- `fill_meshes.gsbfm` + `fill_packs/` (+ under `lod1/` / `lod2/`) —
  triangulated country/region fill meshes (see `FILL.md`)
- `ATTRIBUTION.md` — per-source ISO, level, source name, license, download URL
- `ENTITIES.md` — territories / extras beyond UN member states
- `FORMAT.md` — binary layout
- `tools/download_and_convert.py` — reproducible download + convert pipeline
- `tools/build_neighbors.py` — wrapper to rebuild `neighbors.txt`

### Compact form details (kept)

- **Topology:** full-resolution packs keep every ring/vertex from the source
  GeoJSON. Separate `lod1/` / `lod2/` packs apply Visvalingam–Whyatt for
  fewer draw points (see `LOD.md`); they do not replace the full packs.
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
