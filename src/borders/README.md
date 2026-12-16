# Borders (`gsg::borders`)

C++20 loader and lat/lon containment lookup for compact geoBoundaries gbOpen
country/region packs under `data/borders/`. Standard library only.

## Standalone build and test (Linux)

```bash
cmake -S src/borders -B build/borders \
  -DCMAKE_BUILD_TYPE=Release \
  -DGSG_BORDERS_DATA_DIR=$PWD/data/borders
cmake --build build/borders --parallel
ctest --test-dir build/borders --output-on-failure
```

## Lookup API

```cpp
#include "gsg/borders/lookup.hpp"

auto dataset = gsg::borders::load_manifest("data/borders/manifest.gsgbm");
gsg::borders::BorderIndex index(dataset);
auto hit = index.query(/*lat=*/47.6062, /*lon=*/-122.3321);
// hit.found, hit.iso, hit.country_name, hit.has_region, hit.region_id, hit.region_name
```

Open ocean (and any point outside every ADM0 polygon) returns `found == false`.

### How it works

- Rings are regrouped into polygon parts using GeoJSON winding (CCW exterior,
  CW holes). A point is inside a part if it is inside the exterior and outside
  every hole.
- Each part stores a lon/lat bounding box (longitudes unwrapped so antimeridian
  crossings become a continuous span). Polar rings such as Antarctica that walk
  the antimeridian and polar latitudes are handled by that unwrap + planar PIP.
- ADM0 parts are inserted into a **2° × 2°** grid (180×90 cells). A query only
  PIP-tests candidates from the cell that contains the point, then checks that
  country’s ADM1 parts (bbox + PIP). Among overlaps, the smallest-area match wins.

### Measured cost (Linux Release, this machine)

From `gsg_borders_tests` on the full 233-country / 3243-region dataset:

| Step | Cost |
| --- | --- |
| `load_manifest` | ~1.1 s |
| `BorderIndex` build | ~0.5–0.8 s (`~70k` ADM0 parts, `~236k` ADM1 parts) |
| Mean `query` (2k mixed land/ocean samples) | ~0.4–0.6 ms |
| Peak RSS (load + index + tests) | ~1.3–1.4 GiB |

Most resident memory is the expanded `Dataset` (float64 lon/lat for every
vertex). The index keeps per-part bboxes and a sparse grid of ADM0 part ids;
unwrapped longitudes are computed on demand during PIP (not cached) to limit
index overhead.

## Neighbor graph

`gsg::borders::NeighborGraph::load("data/borders/neighbors.txt")` returns
sorted land neighbors for an ADM0 ISO or an ADM1 `(iso, region_id)`.

See `data/borders/NEIGHBORS.md` for the touch rule (0.001° cells, ≥2 shared)
and file format. Rebuild with `gsg_borders_build_neighbors`.

## Label points

`gsg::borders::LabelIndex::load("data/borders/labels.txt")` returns an interior
lat/lon for each ADM0 ISO and ADM1 `(iso, region_id)` (largest-polygon
scanline midpoint; see `data/borders/LABELS.md`). Rebuild with
`gsg_borders_build_labels`.

## LOD packs

```cpp
#include "gsg/borders/lod.hpp"

auto mid = gsg::borders::load_lod("data/borders", /*level=*/1);  // ~1/4 verts
auto far = gsg::borders::load_lod("data/borders", /*level=*/2);  // ~1/16 verts
```

Level 0 is the full-resolution manifest. Rebuild with `gsg_borders_build_lod`
(see `data/borders/LOD.md`). Existing `load_manifest` / `Dataset` API is
unchanged.

## Ring bounding caps (visibility)

```cpp
#include "gsg/borders/caps.hpp"

auto caps = gsg::borders::RingCapIndex::load_lod("data/borders", /*level=*/0);
auto view = gsg::borders::lat_lon_to_unit(40.0, -98.0);  // toward CONUS
auto visible = caps.query_visible(view, std::acos(1.0 / 3.0));
```

Sidecar `ring_caps.gsbc` per LOD; GSGB packs unchanged. See `data/borders/CAPS.md`.
Rebuild with `gsg_borders_build_caps`.

## Deduplicated border segments

```cpp
#include "gsg/borders/segments.hpp"

auto segs = gsg::borders::BorderSegmentIndex::load_lod("data/borders", 0);
// country_indices() → strong outlines; region_internal_indices() → internals
```

Shared ADM0 edges (e.g. USA–Canada) appear once; coastlines once; ADM1 internals
once. See `data/borders/SEGMENTS.md`. Rebuild with `gsg_borders_build_segments`.

## Segment sides

```cpp
#include "gsg/borders/segment_sides.hpp"

auto sides = gsg::borders::SegmentSideIndex::load_lod("data/borders", 0);
// sides.at(i).left / .right — iso, region_id, or is_ocean
```

Parallel to the unique segment list; does not rewrite segment geometry. See
`data/borders/SIDES.md`. Rebuild with `gsg_borders_build_segment_sides`.

## Per-country ADM0 segment index

```cpp
#include "gsg/borders/country_segments.hpp"

auto by_iso = gsg::borders::CountrySegmentIndex::load_lod("data/borders", 0);
for (std::uint32_t i : by_iso.segments_for("CAN")) { /* … */ }
```

Indexes unique country land + coastline segments per ISO. See
`data/borders/COUNTRY_SEGMENTS.md`. Rebuild with
`gsg_borders_build_country_segments`.

## Per-region ADM1 segment index

```cpp
#include "gsg/borders/region_segments.hpp"

auto by_reg = gsg::borders::RegionSegmentIndex::load_lod("data/borders", 0);
for (std::uint32_t i : by_reg.segments_for("USA", region_id)) { /* … */ }
```

Indexes unique ADM1 internal segments per `(ISO, region id)`. See
`data/borders/REGION_SEGMENTS.md`. Rebuild with
`gsg_borders_build_region_segments`.

## Fill meshes

```cpp
#include "gsg/borders/fill_mesh.hpp"

auto fills = gsg::borders::FillMeshIndex::load_lod("data/borders", 0);
const auto& mesh = fills.triangles_for("ISL");
// mesh.vertices / mesh.indices — CCW triangles in unwrapped lon/lat
```

Pretriangulated ADM0/ADM1 polygons (holes + antimeridian). See
`data/borders/FILL.md`. Rebuild with `gsg_borders_build_fill_meshes`.

## Data

See `data/borders/README.md` and `data/borders/ATTRIBUTION.md`.
Rebuild packs with `data/borders/tools/download_and_convert.py`.
