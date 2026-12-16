# Deduplicated border segments

Sidecar polylines so a renderer can stroke each shared border **once**.
**Existing GSGB packs, LOD packs, ring caps, neighbors, and labels are not
modified.**

| Level | Manifest | Packs |
| --- | --- | --- |
| 0 (full) | `border_segments.gsbsm` | `segment_packs/segments_*.gsbs` |
| 1 | `lod1/border_segments.gsbsm` | `lod1/segment_packs/` |
| 2 | `lod2/border_segments.gsbsm` | `lod2/segment_packs/` |

Packs are delta+zigzag encoded and split under ~40 MiB (GitHub file limits).

ADM0 land borders from separately authored country files are matched at
**0.001°** (same tolerance family as the neighbor graph) so shared borders such
as USA–Canada appear once; geometry is taken from the lexicographically first
ISO. Coastlines and ADM1 internals use full e7 precision.

### Counts (this build)

| Level | ADM0 raw → unique | ADM1 raw → unique | Sidecar size |
| --- | ---: | ---: | ---: |
| 0 | 19,447,568 → 19,175,984 | 63,360,877 → 57,677,175 | ~343 MiB (`segment_packs/`) |
| 1 | 4,909,110 → 4,856,965 | 15,849,676 → 14,753,484 | ~115 MiB |
| 2 | 1,370,989 → 1,360,063 | 4,305,900 → 4,037,204 | ~37 MiB |

## Contents

- **Country segments** from ADM0 rings:
  - `CountryLand` — edge owned by two countries (e.g. USA–Canada), stored once
  - `CountryCoast` — edge owned by one country (coastline), once
- **Region segments** from ADM1 rings:
  - `RegionInternal` — edge not coincident with any ADM0 edge, once
  - ADM1 edges on the country outline are omitted (already in country segments)

## Loader

```cpp
#include "gsg/borders/segments.hpp"

auto segs = gsg::borders::BorderSegmentIndex::load_lod("data/borders", 2);
for (std::size_t i : segs.country_indices()) { /* strong stroke */ }
for (std::size_t i : segs.region_internal_indices()) { /* internal */ }
```

## Rebuild

```bash
cmake -S src/borders -B build/borders -DCMAKE_BUILD_TYPE=Release
cmake --build build/borders --target gsg_borders_build_segments
./build/borders/gsg_borders_build_segments data/borders
```
