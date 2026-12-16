# Per-region ADM1 segment index

Sidecar mapping each ADM1 region `(parent ISO, region id)` to the unique
**ADM1** (`RegionInternal`) border segments where that region is on either
side — shared neighbor borders and coast-like unmatched edges.

Identity matches `SegmentSideIndex` (ISO + region id).

**Does not modify** GSGB packs, LOD packs, caps, neighbors, labels, segment
geometry, `segment_sides.gsbd`, or `country_segments.gsbci`.

| Level | File |
| --- | --- |
| 0 (full) | `region_segments.gsbri` |
| 1 | `lod1/region_segments.gsbri` |
| 2 | `lod2/region_segments.gsbri` |

Indices refer into `BorderSegmentIndex` for the same LOD. Shared segments
appear in **both** regions’ lists. Country outline strokes live in the ADM0
index, not here.

## Loader

```cpp
#include "gsg/borders/region_segments.hpp"

auto segs = gsg::borders::BorderSegmentIndex::load_lod("data/borders", 2);
auto by_reg = gsg::borders::RegionSegmentIndex::load_lod("data/borders", 2);
for (std::uint32_t i : by_reg.segments_for("USA", kansas_id)) {
  const auto& seg = segs.at(i);  // RegionInternal
}
```

## Rebuild

```bash
cmake -S src/borders -B build/borders -DCMAKE_BUILD_TYPE=Release
cmake --build build/borders --target gsg_borders_build_region_segments
./build/borders/gsg_borders_build_region_segments data/borders
```

## File format (`GSBR` v1)

Little-endian. Magic `GSBR`. Level, snapshot, ISO table, region-id string
table, then sorted `(iso, region)` entries: iso index, region index, count,
ascending unique `uint32` segment indices.
