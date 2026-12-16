# Border LOD packs

Full-resolution packs under `packs/` are unchanged. Two coarser levels sit
beside them for zoomed-out drawing:

| Level | Path | Keep target | Points (ADM0 / ADM1 / total) | Typical use |
| --- | --- | --- | --- | --- |
| 0 | `manifest.gsgbm` | 100% (full) | 19,537,089 / 63,598,718 / **83,135,807** | Close-up / authoritative geometry |
| 1 | `lod1/manifest.gsgbm` | ~1/4 vertices | 4,998,353 / 16,086,956 / **21,085,309** | Mid zoom |
| 2 | `lod2/manifest.gsgbm` | ~1/16 vertices | 1,460,232 / 4,543,181 / **6,003,413** | Far zoom |

Ring count is unchanged at every level (**326,487**): small islands and regions are never dropped.

## Method

Deterministic **Visvalingam–Whyatt** per ring:

1. Detect closed rings (`first ≈ last`); work on the open chain, then re-close.
2. Target vertex count = `max(3, n / keep_divisor)` with `keep_divisor` 4 or 16.
3. Remove lowest-effective-area vertices (tie-break: lower original index).
4. Never delete a ring, country, or region. Tiny rings stay at least a triangle
   (+ closing vertex), so small islands and small ADM1 units remain.

Same GSGB v1 encoding as full-resolution packs (`FORMAT.md`). Same snapshot id
and entity counts (233 ADM0 / 3243 ADM1).

## Rebuild

```bash
cmake -S src/borders -B build/borders -DCMAKE_BUILD_TYPE=Release
cmake --build build/borders --target gsg_borders_build_lod
./build/borders/gsg_borders_build_lod data/borders data/borders
```

## Loader

```cpp
#include "gsg/borders/lod.hpp"

auto full = gsg::borders::load_lod("data/borders", 0);
auto mid  = gsg::borders::load_lod("data/borders", 1);
auto far  = gsg::borders::load_lod("data/borders", 2);
```

`load_manifest` / `load_pack` / `Dataset` are unchanged.
